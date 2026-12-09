//! Qt C ABI adapter for the shared AI audit trail.
//!
//! The schema, validation, attempt accounting, append/rotation and bounds live in
//! [`lyra_reader_ai::audit`] and are reached through the typed [`LyraReaderAuditTrail`] object
//! the macOS shell also uses. This module only:
//!
//! * chooses the Qt cache path (`<cache>/Audit/ai-requests.jsonl`, the historical location);
//! * feeds the typed trail a plan projection that contains counts, pages and pixel sizes, never
//!   document text, prompts, questions, answers, file paths or credentials;
//! * presents the trail as the Qt C ABI's historical snapshot shape (`at_unix_ms`, `id`, `local`,
//!   `http_status`) so the existing QML continues to work;
//! * migrates records written by the retired Qt writer into the shared schema exactly once,
//!   keeping every line's unknown members and the Qt-only display fields as an ignored `qt`
//!   extension object.
//!
//! The retired implementation's writer, rotation and schema are deliberately gone. A legacy line
//! is only rewritten when the first new record is about to be appended; snapshots remain
//! read-only. An unreadable line blocks snapshot and write, preserving the old shell's promise
//! that a damaged trail is never silently replaced by an empty one.
use std::collections::HashSet;
use std::fs;
use std::path::{Path, PathBuf};
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant, SystemTime, UNIX_EPOCH};

use fs2::FileExt;
use lyra_reader_ai::{
    AiError, audit as core,
    openai::{RequestAudit, RequestFailure, RequestOutcome},
};
use lyra_reader_ffi::api::{AiActionRecord, AiPlanRecord};
use lyra_reader_ffi::audit::{
    AiAuditActionRecord, AiAuditAttemptUpdateRecord, AiAuditCodeRecord, AiAuditOutcomeRecord,
    AiAuditPlanPartRecord, AiAuditPlanRecord, LyraReaderAuditAttempt, LyraReaderAuditTrail,
};
use serde::{Deserialize, Serialize};
use serde_json::{Map, Value, json};
use sha2::{Digest, Sha256};

/// The historical Qt lock file beside the trail. It only serialises this shell's writers; the
/// shared core owns the trail file itself.
const LOCK_NAME: &str = "audit.lock";
const LOCK_WAIT: Duration = Duration::from_millis(50);
const LOCK_POLL: Duration = Duration::from_millis(5);

fn failure_message() -> String {
    "The local AI audit trail is unavailable or unreadable. Existing records were preserved; \
     check the application cache before sending again."
        .to_string()
}

fn failure() -> AiError {
    AiError::Other(failure_message())
}

fn digest(bytes: &[u8]) -> String {
    Sha256::digest(bytes)
        .iter()
        .map(|byte| format!("{byte:02x}"))
        .collect()
}

fn valid_digest(value: &str) -> bool {
    value.len() == 64 && value.bytes().all(|byte| byte.is_ascii_hexdigit())
}

fn valid_legacy_id(id: &str) -> bool {
    id.len() == 36
        && id.bytes().enumerate().all(|(index, byte)| {
            if [8, 13, 18, 23].contains(&index) {
                byte == b'-'
            } else {
                byte.is_ascii_hexdigit()
            }
        })
}

fn trail_for(directory: &Path) -> Arc<LyraReaderAuditTrail> {
    LyraReaderAuditTrail::new(
        directory.to_string_lossy().into_owned(),
        core::MAX_RECORDS as u32,
        core::MAX_BYTES as u64,
    )
}

/// The retired Qt schema. `deny_unknown_fields` is intentional: it is what made an unknown member
/// an error before, and it keeps a line that carries document content from being accepted as an
/// audit record during migration.
#[derive(Clone, Copy, Debug, Deserialize, Serialize)]
#[serde(rename_all = "snake_case")]
enum LegacyAction {
    ConnectionTest,
    Summarise,
    SelectionQuestion,
    Translation,
    DocumentChat,
    RegionQuestion,
    SummaryLayer,
}

#[derive(Clone, Copy, Debug, Deserialize, Serialize)]
#[serde(rename_all = "snake_case")]
enum LegacyOutcome {
    InProgress,
    Sent,
    Failed,
    Cancelled,
}

#[derive(Clone, Copy, Debug, Deserialize, Serialize)]
#[serde(rename_all = "snake_case")]
enum LegacyCode {
    HttpError,
    Unauthorized,
    RateLimited,
    Offline,
    LocalServer,
    Unreachable,
    Timeout,
    Protocol,
    Settings,
    Other,
}

#[derive(Debug, Deserialize)]
#[serde(deny_unknown_fields)]
struct LegacyRecord {
    version: u32,
    id: String,
    at_unix_ms: i64,
    action: LegacyAction,
    local: bool,
    outcome: LegacyOutcome,
    code: Option<LegacyCode>,
    http_status: Option<u16>,
    duration_ms: u64,
}

enum ParsedRecord {
    Current(core::AuditRecord),
    Legacy(LegacyRecord),
}

struct ParsedLine {
    raw: Vec<u8>,
    record: ParsedRecord,
}

impl ParsedLine {
    fn is_legacy(&self) -> bool {
        matches!(self.record, ParsedRecord::Legacy(_))
    }
}

/// Parse every non-empty line, preserving its exact bytes. A line must be either a valid shared
/// record or a valid record from the retired Qt schema; anything else is a corrupt trail.
fn parse_records(bytes: &[u8]) -> Result<Vec<ParsedLine>, String> {
    if bytes.len() > core::MAX_BYTES {
        return Err(failure_message());
    }
    let mut lines = Vec::new();
    let mut legacy_ids = HashSet::new();
    for raw in bytes.split_inclusive(|byte| *byte == b'\n') {
        let content = raw.strip_suffix(b"\n").unwrap_or(raw);
        if content.iter().all(u8::is_ascii_whitespace) {
            continue;
        }
        if let Some(line) = core::parse_lines(content).into_iter().next() {
            lines.push(ParsedLine {
                raw: raw.to_vec(),
                record: ParsedRecord::Current(line.record().clone()),
            });
        } else {
            let legacy: LegacyRecord =
                serde_json::from_slice(content).map_err(|_| failure_message())?;
            if legacy.version != 1
                || !valid_legacy_id(&legacy.id)
                || !legacy_ids.insert(legacy.id.to_ascii_lowercase())
            {
                return Err(failure_message());
            }
            lines.push(ParsedLine {
                raw: raw.to_vec(),
                record: ParsedRecord::Legacy(legacy),
            });
        }
        if lines.len() > core::MAX_RECORDS {
            return Err(failure_message());
        }
    }
    Ok(lines)
}

fn guard_paths(directory: &Path) -> Result<(), String> {
    if directory.is_symlink()
        || directory.join(core::FILE_NAME).is_symlink()
        || directory.join(LOCK_NAME).is_symlink()
    {
        return Err(failure_message());
    }
    Ok(())
}

/// Read the trail without creating the directory, rotating it, or interpreting its lines.
fn read_bytes(directory: &Path) -> Result<Vec<u8>, String> {
    let path = directory.join(core::FILE_NAME);
    match fs::metadata(&path) {
        Ok(metadata) => {
            if metadata.len() > core::MAX_BYTES as u64 {
                return Err(failure_message());
            }
            let bytes = fs::read(&path).map_err(|_| failure_message())?;
            if bytes.len() > core::MAX_BYTES {
                return Err(failure_message());
            }
            Ok(bytes)
        }
        Err(error) if error.kind() == std::io::ErrorKind::NotFound => Ok(Vec::new()),
        Err(_) => Err(failure_message()),
    }
}

fn create_private_file(path: &Path) -> Result<(), String> {
    let mut options = fs::OpenOptions::new();
    options.write(true).create(true).truncate(false);
    #[cfg(unix)]
    {
        use std::os::unix::fs::OpenOptionsExt;
        options.mode(0o600);
    }
    options
        .open(path)
        .map(|_| ())
        .map_err(|error| format!("The local AI audit trail could not be created: {error}"))
}

struct AuditLock {
    _file: fs::File,
}

impl AuditLock {
    fn acquire(directory: &Path, wait: bool) -> Result<Self, String> {
        crate::document_cache::private_directory(directory)?;
        let path = directory.join(LOCK_NAME);
        if path.is_symlink() {
            return Err(failure_message());
        }
        let mut options = fs::OpenOptions::new();
        options.read(true).write(true).create(true).truncate(false);
        #[cfg(unix)]
        {
            use std::os::unix::fs::OpenOptionsExt;
            options.mode(0o600);
        }
        let file = options.open(&path).map_err(|_| failure_message())?;
        if wait {
            FileExt::lock_exclusive(&file).map_err(|_| failure_message())?;
        } else {
            // A writer may be finishing a rename. Wait briefly on the worker, then refuse instead
            // of hanging a UI command behind another process.
            let started = Instant::now();
            loop {
                match FileExt::try_lock_exclusive(&file) {
                    Ok(()) => break,
                    Err(error)
                        if matches!(
                            error.kind(),
                            std::io::ErrorKind::WouldBlock | std::io::ErrorKind::Interrupted
                        ) =>
                    {
                        if started.elapsed() >= LOCK_WAIT {
                            return Err(
                                "Another process is updating the audit trail. Refresh and try again."
                                    .to_string(),
                            );
                        }
                        std::thread::sleep(LOCK_POLL);
                    }
                    Err(_) => return Err(failure_message()),
                }
            }
        }
        // Closing the file releases the cross-process lock on every error path.
        Ok(Self { _file: file })
    }
}

fn legacy_time(milliseconds: i64) -> Result<SystemTime, String> {
    let duration = Duration::from_millis(milliseconds.unsigned_abs());
    if milliseconds >= 0 {
        UNIX_EPOCH.checked_add(duration)
    } else {
        UNIX_EPOCH.checked_sub(duration)
    }
    .ok_or_else(failure_message)
}

fn legacy_action(action: LegacyAction) -> core::AuditAction {
    match action {
        // The retired Qt shell had a dedicated connection-test category. The shared schema has
        // six reader-facing actions and macOS does not audit this probe; keep it under the
        // document-chat category it is built from and retain the old label in `qt.action`.
        LegacyAction::ConnectionTest | LegacyAction::DocumentChat => {
            core::AuditAction::DocumentChat
        }
        LegacyAction::Summarise => core::AuditAction::Summarise,
        LegacyAction::SelectionQuestion => core::AuditAction::SelectionQuestion,
        LegacyAction::Translation => core::AuditAction::Translation,
        LegacyAction::RegionQuestion => core::AuditAction::RegionQuestion,
        LegacyAction::SummaryLayer => core::AuditAction::SummaryLayer,
    }
}

fn legacy_outcome(outcome: LegacyOutcome) -> core::AuditOutcome {
    match outcome {
        // An in-progress line was left by an interrupted process. The shared schema has no
        // in-progress state; a cancelled attempt is the closest fact and the original label stays
        // in `qt.outcome` for display.
        LegacyOutcome::InProgress | LegacyOutcome::Cancelled => core::AuditOutcome::Cancelled,
        LegacyOutcome::Sent => core::AuditOutcome::Sent,
        LegacyOutcome::Failed => core::AuditOutcome::Failed,
    }
}

fn legacy_code(code: LegacyCode) -> core::AuditCode {
    match code {
        LegacyCode::HttpError => core::AuditCode::HttpError,
        LegacyCode::Unauthorized => core::AuditCode::Unauthorized,
        LegacyCode::RateLimited => core::AuditCode::RateLimited,
        LegacyCode::Offline => core::AuditCode::Offline,
        LegacyCode::LocalServer => core::AuditCode::LocalServer,
        LegacyCode::Unreachable => core::AuditCode::Unreachable,
        LegacyCode::Timeout => core::AuditCode::Timeout,
        LegacyCode::Protocol => core::AuditCode::ProtocolError,
        LegacyCode::Settings => core::AuditCode::InvalidSettings,
        LegacyCode::Other => core::AuditCode::Other,
    }
}

fn enum_string<T: Serialize>(value: &T) -> Result<String, String> {
    let value = serde_json::to_value(value).map_err(|_| failure_message())?;
    value
        .as_str()
        .map(str::to_owned)
        .ok_or_else(failure_message)
}

fn legacy_line(legacy: &LegacyRecord) -> Result<Vec<u8>, String> {
    let duration_ms = i64::try_from(legacy.duration_ms).unwrap_or(i64::MAX);
    let record = core::AuditRecord {
        at: legacy_time(legacy.at_unix_ms)?,
        action: legacy_action(legacy.action),
        // The old record never stored the endpoint or model. Empty strings keep the shared
        // schema valid without inventing values; the Qt display keeps its original `local` bit.
        host: String::new(),
        model: String::new(),
        characters: 0,
        pages: Vec::new(),
        image: None,
        outcome: legacy_outcome(legacy.outcome),
        code: legacy.code.map(legacy_code),
        duration_ms,
    };
    let encoded = core::encode_line(&record).map_err(|_| failure_message())?;
    let mut value: Value =
        serde_json::from_slice(encoded.strip_suffix(b"\n").ok_or_else(failure_message)?)
            .map_err(|_| failure_message())?;
    let qt = json!({
        "version": legacy.version,
        "id": legacy.id,
        "at_unix_ms": legacy.at_unix_ms,
        "action": serde_json::to_value(legacy.action).map_err(|_| failure_message())?,
        "local": legacy.local,
        "outcome": serde_json::to_value(legacy.outcome).map_err(|_| failure_message())?,
        "code": match legacy.code {
            Some(code) => serde_json::to_value(code).map_err(|_| failure_message())?,
            None => Value::Null,
        },
        "http_status": legacy.http_status,
        "duration_ms": legacy.duration_ms,
    });
    value
        .as_object_mut()
        .ok_or_else(failure_message)?
        .insert("qt".to_string(), qt);
    let mut line = serde_json::to_vec(&value).map_err(|_| failure_message())?;
    line.push(b'\n');
    Ok(line)
}

fn migrated_bytes(lines: &[ParsedLine]) -> Result<Vec<u8>, String> {
    let mut bytes = Vec::new();
    for line in lines {
        match &line.record {
            ParsedRecord::Current(_) => {
                bytes.extend_from_slice(&line.raw);
                if !line.raw.ends_with(b"\n") {
                    bytes.push(b'\n');
                }
            }
            ParsedRecord::Legacy(legacy) => bytes.extend_from_slice(&legacy_line(legacy)?),
        }
    }
    Ok(bytes)
}

/// Prepare the trail for one audited request: strict validation, then the one-time migration away
/// from the retired Qt schema. The caller holds the lock for the whole read/rewrite.
fn prepare(directory: &Path, trail: &LyraReaderAuditTrail) -> Result<(), String> {
    let _lock = AuditLock::acquire(directory, true)?;
    guard_paths(directory)?;
    let bytes = read_bytes(directory)?;
    let lines = parse_records(&bytes)?;
    let path = directory.join(core::FILE_NAME);
    if lines.iter().any(ParsedLine::is_legacy) {
        let migrated = migrated_bytes(&lines)?;
        crate::document_cache::atomic_write(&path, &migrated)
            .map_err(|error| format!("The local AI audit trail could not be migrated: {error}"))?;
    } else if !path.exists() {
        create_private_file(&path)?;
    }
    if let Some(warning) = trail.reload() {
        return Err(format!(
            "The local AI audit trail could not be rotated: {warning}"
        ));
    }
    Ok(())
}

fn unix_millis(at: SystemTime) -> i64 {
    match at.duration_since(UNIX_EPOCH) {
        Ok(duration) => i64::try_from(duration.as_millis()).unwrap_or(i64::MAX),
        Err(error) => i64::try_from(error.duration().as_millis())
            .map(|value| -value)
            .unwrap_or(i64::MIN),
    }
}

fn is_loopback_host(host: &str) -> bool {
    let host = host.trim_matches(['[', ']']).to_ascii_lowercase();
    if host == "localhost" || host.ends_with(".localhost") || host == "::1" {
        return true;
    }
    host.parse::<std::net::Ipv4Addr>()
        .map(|address| address.is_loopback())
        .unwrap_or(false)
}

fn synthetic_id(raw: &[u8]) -> String {
    let digest = Sha256::digest(raw);
    let hex: String = digest[..16]
        .iter()
        .map(|byte| format!("{byte:02x}"))
        .collect();
    format!(
        "{}-{}-{}-{}-{}",
        &hex[0..8],
        &hex[8..12],
        &hex[12..16],
        &hex[16..20],
        &hex[20..32]
    )
}

fn qt_object(raw: &[u8]) -> Option<Map<String, Value>> {
    let value: Value = serde_json::from_slice(raw.strip_suffix(b"\n").unwrap_or(raw)).ok()?;
    value.get("qt")?.as_object().cloned()
}

fn qt_string(qt: Option<&Map<String, Value>>, key: &str) -> Option<String> {
    qt?.get(key)?.as_str().map(str::to_owned)
}

fn qt_bool(qt: Option<&Map<String, Value>>, key: &str) -> Option<bool> {
    qt?.get(key)?.as_bool()
}

fn qt_i64(qt: Option<&Map<String, Value>>, key: &str) -> Option<i64> {
    qt?.get(key)?.as_i64()
}

fn qt_u64(qt: Option<&Map<String, Value>>, key: &str) -> Option<u64> {
    qt?.get(key)?.as_u64()
}

fn image_value(image: Option<core::AuditImage>) -> Value {
    match image {
        Some(image) => json!({
            "width_px": image.width_px,
            "height_px": image.height_px,
        }),
        None => Value::Null,
    }
}

fn legacy_row(legacy: &LegacyRecord) -> Result<Value, String> {
    Ok(json!({
        "version": 1,
        "id": legacy.id,
        "at_unix_ms": legacy.at_unix_ms,
        "action": enum_string(&legacy.action)?,
        "local": legacy.local,
        "outcome": enum_string(&legacy.outcome)?,
        "code": match legacy.code {
            Some(code) => Value::String(enum_string(&code)?),
            None => Value::Null,
        },
        "http_status": legacy.http_status,
        "duration_ms": legacy.duration_ms,
    }))
}

fn current_row(record: &core::AuditRecord, raw: &[u8]) -> Result<Value, String> {
    let qt = qt_object(raw);
    let qt = qt.as_ref();
    let id = qt_string(qt, "id").unwrap_or_else(|| synthetic_id(raw));
    let at_unix_ms = qt_i64(qt, "at_unix_ms").unwrap_or_else(|| unix_millis(record.at));
    let action = qt_string(qt, "action").unwrap_or(enum_string(&record.action)?);
    let local = qt_bool(qt, "local").unwrap_or_else(|| is_loopback_host(&record.host));
    let outcome = qt_string(qt, "outcome").unwrap_or(enum_string(&record.outcome)?);
    let code = match qt.and_then(|object| object.get("code")) {
        Some(value @ (Value::Null | Value::String(_))) => value.clone(),
        Some(_) => Value::Null,
        None => match record.code {
            Some(code) => Value::String(enum_string(&code)?),
            None => Value::Null,
        },
    };
    let http_status = match qt.and_then(|object| object.get("http_status")) {
        Some(value @ Value::Number(_)) => value.clone(),
        _ => Value::Null,
    };
    let duration_ms = match qt_u64(qt, "duration_ms") {
        Some(duration) => json!(duration),
        None => json!(record.duration_ms),
    };
    Ok(json!({
        "version": 1,
        "id": id,
        "at_unix_ms": at_unix_ms,
        "action": action,
        "local": local,
        "outcome": outcome,
        "code": code,
        "http_status": http_status,
        "duration_ms": duration_ms,
        // Additional shared fields are carried for diagnosis. The existing QML ignores them.
        "host": record.host.clone(),
        "model": record.model.clone(),
        "characters": record.characters,
        "pages": record.pages.clone(),
        "image": image_value(record.image),
    }))
}

fn row(line: &ParsedLine) -> Result<Value, String> {
    match &line.record {
        ParsedRecord::Current(record) => current_row(record, &line.raw),
        ParsedRecord::Legacy(legacy) => legacy_row(legacy),
    }
}

fn snapshot(root: &Path) -> Result<Value, String> {
    let directory = root.join("Audit");
    guard_paths(&directory)?;
    let bytes = read_bytes(&directory)?;
    let lines = parse_records(&bytes)?;
    let mut records = Vec::with_capacity(lines.len());
    for line in &lines {
        records.push(row(line)?);
    }
    records.reverse();
    Ok(json!({
        "version": 1,
        "records": records,
        "fingerprint": digest(&bytes),
        "max_records": core::MAX_RECORDS,
        "max_bytes": core::MAX_BYTES,
    }))
}

fn clear(root: &Path, request: &Value) -> Result<Value, String> {
    let expected = request["fingerprint"]
        .as_str()
        .filter(|value| valid_digest(value))
        .ok_or("Review the current audit snapshot before clearing it")?;
    let directory = root.join("Audit");
    guard_paths(&directory)?;
    let _lock = AuditLock::acquire(&directory, false)?;
    guard_paths(&directory)?;
    let bytes = read_bytes(&directory)?;
    // Never truncate a trail whose records cannot all be read back first.
    parse_records(&bytes)?;
    if digest(&bytes) != expected {
        return Err(
            "The audit trail changed. Refresh and review it before clearing; no entries \
                    were removed."
                .to_string(),
        );
    }
    trail_for(&directory)
        .clear()
        .map_err(|error| format!("The local audit trail could not be cleared: {error}"))?;
    snapshot(root)
}

/// Additive global control-plane operations; no document, PDFium call or provider is involved.
pub(super) fn query(root: &Path, request: &Value) -> Result<Value, String> {
    let operation = request["op"].as_str().ok_or("Invalid audit operation")?;
    match operation {
        "audit_records" => snapshot(root),
        "audit_clear" => clear(root, request),
        _ => Err("Unknown audit operation".to_string()),
    }
}

fn audit_action(action: AiActionRecord) -> AiAuditActionRecord {
    match action {
        AiActionRecord::SummarizePage
        | AiActionRecord::SummarizeDocument
        | AiActionRecord::SummarizeSelection => AiAuditActionRecord::Summarise,
        AiActionRecord::AskSelection => AiAuditActionRecord::SelectionQuestion,
        AiActionRecord::TranslateSelection => AiAuditActionRecord::Translation,
        AiActionRecord::DocumentChat => AiAuditActionRecord::DocumentChat,
        AiActionRecord::RegionQuestion => AiAuditActionRecord::RegionQuestion,
        AiActionRecord::SummarizeAbstract
        | AiActionRecord::SummarizeSection
        | AiActionRecord::SummarizePageLine => AiAuditActionRecord::SummaryLayer,
    }
}

fn plan_record(plan: &AiPlanRecord) -> AiAuditPlanRecord {
    AiAuditPlanRecord {
        endpoint: plan.endpoint.clone(),
        host: plan.host.clone(),
        model: plan.model.clone(),
        parts: plan
            .parts
            .iter()
            .map(|part| AiAuditPlanPartRecord {
                index: part.index,
                // Counts come from the previewed body and are bounded by its size; the clamp is
                // only the ffi record's signed-width guard.
                characters: i64::try_from(part.request_characters).unwrap_or(i64::MAX),
                pages: part.pages.iter().map(|page| i64::from(*page)).collect(),
                image_width_px: part.image.as_ref().map(|image| i64::from(image.width_px)),
                image_height_px: part.image.as_ref().map(|image| i64::from(image.height_px)),
            })
            .collect(),
    }
}

fn attempt_outcome(outcome: RequestOutcome) -> (AiAuditOutcomeRecord, Option<AiAuditCodeRecord>) {
    match outcome {
        RequestOutcome::Sent => (AiAuditOutcomeRecord::Sent, None),
        RequestOutcome::Cancelled => (AiAuditOutcomeRecord::Cancelled, None),
        RequestOutcome::HttpError(_) => (
            AiAuditOutcomeRecord::Failed,
            Some(AiAuditCodeRecord::HttpError),
        ),
        RequestOutcome::Failed(failure) => (
            AiAuditOutcomeRecord::Failed,
            Some(match failure {
                RequestFailure::Unauthorized => AiAuditCodeRecord::Unauthorized,
                RequestFailure::RateLimited => AiAuditCodeRecord::RateLimited,
                RequestFailure::Offline => AiAuditCodeRecord::Offline,
                RequestFailure::LocalServer => AiAuditCodeRecord::LocalServer,
                RequestFailure::Unreachable => AiAuditCodeRecord::Unreachable,
                RequestFailure::Timeout => AiAuditCodeRecord::Timeout,
                RequestFailure::Protocol => AiAuditCodeRecord::ProtocolError,
                RequestFailure::Settings => AiAuditCodeRecord::InvalidSettings,
                RequestFailure::Other => AiAuditCodeRecord::Other,
            }),
        ),
    }
}

#[derive(Default)]
struct AuditState {
    admitted: bool,
    failed: bool,
    finished: bool,
}

struct Audit {
    directory: PathBuf,
    trail: Arc<LyraReaderAuditTrail>,
    attempt: Arc<LyraReaderAuditAttempt>,
    state: Mutex<AuditState>,
}

fn apply_update(state: &mut AuditState, update: AiAuditAttemptUpdateRecord) -> Result<(), AiError> {
    if let Some(error) = update.write_error {
        state.failed = true;
        return Err(AiError::Other(format!(
            "The local audit record could not be written: {error}"
        )));
    }
    if let Some(error) = update.rotation_error {
        state.failed = true;
        return Err(AiError::Other(format!(
            "The local audit trail could not be rotated: {error}"
        )));
    }
    Ok(())
}

impl RequestAudit for Audit {
    fn started(&self) -> Result<(), AiError> {
        let mut state = lyra_reader_core::sync::lock(&self.state).map_err(|_| failure())?;
        if state.finished || state.failed {
            return Err(failure());
        }
        match prepare(&self.directory, &self.trail) {
            Ok(()) => {
                state.admitted = true;
                Ok(())
            }
            Err(message) => {
                state.failed = true;
                Err(AiError::Other(message))
            }
        }
    }

    fn part_started(&self, index: u32) -> Result<(), AiError> {
        let mut state = lyra_reader_core::sync::lock(&self.state).map_err(|_| failure())?;
        if state.failed || state.finished {
            return Ok(());
        }
        let _lock = match AuditLock::acquire(&self.directory, true) {
            Ok(lock) => lock,
            Err(message) => {
                state.failed = true;
                return Err(AiError::Other(message));
            }
        };
        if let Some(warning) = self.trail.reload() {
            state.failed = true;
            return Err(AiError::Other(format!(
                "The local AI audit trail could not be rotated: {warning}"
            )));
        }
        let update = self.attempt.part_started(index);
        apply_update(&mut state, update)
    }

    fn finished(&self, outcome: RequestOutcome) -> Result<(), AiError> {
        let mut state = lyra_reader_core::sync::lock(&self.state).map_err(|_| failure())?;
        if state.failed || state.finished {
            return Ok(());
        }
        if !state.admitted {
            match prepare(&self.directory, &self.trail) {
                Ok(()) => state.admitted = true,
                Err(message) => {
                    state.failed = true;
                    return Err(AiError::Other(message));
                }
            }
        }
        state.finished = true;
        let (outcome, code) = attempt_outcome(outcome);
        let _lock = match AuditLock::acquire(&self.directory, true) {
            Ok(lock) => lock,
            Err(message) => {
                state.failed = true;
                return Err(AiError::Other(message));
            }
        };
        if let Some(warning) = self.trail.reload() {
            state.failed = true;
            return Err(AiError::Other(format!(
                "The local AI audit trail could not be rotated: {warning}"
            )));
        }
        let update = self.attempt.finish(outcome, code);
        apply_update(&mut state, update)
    }
}

/// An audited request observer for one previewed plan. The plan only contributes the endpoint,
/// host, model and per-part counts; prompts, image bytes and document text never enter this
/// projection.
pub(super) fn observer(root: PathBuf, plan: &AiPlanRecord) -> Arc<dyn RequestAudit> {
    projected_observer(root, plan_record(plan), audit_action(plan.action))
}

/// Each reading or consolidation plan is a distinct transport attempt. Project only metadata
/// from the actual plan being sent; do not reuse the original multipart attempt after finish.
pub(super) fn reading_observer(
    root: PathBuf,
    plan: &lyra_reader_ai::chat::ChatPlan,
) -> Arc<dyn RequestAudit> {
    let projection = AiAuditPlanRecord {
        endpoint: plan.endpoint.clone(),
        host: plan.host.clone(),
        model: plan.model.clone(),
        parts: plan
            .parts
            .iter()
            .map(|part| AiAuditPlanPartRecord {
                index: part.index,
                characters: i64::try_from(part.request_characters).unwrap_or(i64::MAX),
                pages: part.pages.iter().map(|page| i64::from(*page)).collect(),
                image_width_px: part.image.as_ref().map(|image| i64::from(image.width_px)),
                image_height_px: part.image.as_ref().map(|image| i64::from(image.height_px)),
            })
            .collect(),
    };
    projected_observer(root, projection, AiAuditActionRecord::Summarise)
}

fn projected_observer(
    root: PathBuf,
    projection: AiAuditPlanRecord,
    action: AiAuditActionRecord,
) -> Arc<dyn RequestAudit> {
    let directory = root.join("Audit");
    let trail = trail_for(&directory);
    let attempt = trail.begin(projection, action);
    Arc::new(Audit {
        directory,
        trail,
        attempt,
        state: Mutex::new(AuditState::default()),
    })
}

#[cfg(test)]
fn plan_part(index: u32, characters: u64, pages: &[u32]) -> lyra_reader_ffi::api::AiPlanPartRecord {
    lyra_reader_ffi::api::AiPlanPartRecord {
        index,
        total: 2,
        label: "synthetic part".to_string(),
        primary_page: pages.first().copied().unwrap_or(0),
        pages: pages.to_vec(),
        page_characters: characters,
        request_characters: characters,
        system_prompt: "SYSTEM_PROMPT_MUST_NOT_BE_STORED".to_string(),
        user_prompt: "USER_PROMPT_MUST_NOT_BE_STORED".to_string(),
        wire_body: "WIRE_BODY_MUST_NOT_BE_STORED".to_string(),
        note: None,
        image: None,
    }
}

#[cfg(test)]
fn test_plan(parts: Vec<lyra_reader_ffi::api::AiPlanPartRecord>) -> AiPlanRecord {
    AiPlanRecord {
        action: AiActionRecord::SummarizePage,
        action_label: "Summary".to_string(),
        document_title: "DOCUMENT_TITLE_MUST_NOT_BE_STORED".to_string(),
        page_count: 10,
        base_url: "https://api.openai.com/v1".to_string(),
        endpoint: "https://api.openai.com/v1/chat/completions".to_string(),
        host: "stale-plan-host".to_string(),
        is_local: false,
        model: "mock-model".to_string(),
        temperature: None,
        max_tokens: None,
        stream: true,
        include_stream_options: true,
        reasoning_field: None,
        reasoning_value: None,
        parts,
        source_pages: vec![],
        note: None,
        sources: vec![],
        history_turns: 0,
        preview_headers: vec![],
        estimated_tokens: 0,
    }
}

#[cfg(test)]
pub(super) fn test_observer(root: PathBuf) -> Arc<dyn RequestAudit> {
    observer(root, &test_plan(Vec::new()))
}

#[cfg(test)]
mod tests {
    use super::*;
    use lyra_reader_ffi::api::AiPlanImageRecord;

    fn scratch(label: &str) -> PathBuf {
        let root = std::env::temp_dir().join(format!(
            "lyra-reader-desktop-audit-{label}-{}",
            crate::marks::uuid().unwrap()
        ));
        fs::create_dir_all(&root).unwrap();
        root
    }

    // A test fixture builder mirrors the old record's fields one-for-one.
    #[allow(clippy::too_many_arguments)]
    fn legacy_line(
        id: &str,
        at_unix_ms: i64,
        action: &str,
        local: bool,
        outcome: &str,
        code: Option<&str>,
        http_status: Option<u16>,
        duration_ms: u64,
    ) -> Vec<u8> {
        let mut line = serde_json::to_vec(&json!({
            "version": 1,
            "id": id,
            "at_unix_ms": at_unix_ms,
            "action": action,
            "local": local,
            "outcome": outcome,
            "code": code,
            "http_status": http_status,
            "duration_ms": duration_ms,
        }))
        .unwrap();
        line.push(b'\n');
        line
    }

    fn install_legacy(root: &Path, bytes: &[u8]) {
        fs::create_dir_all(root.join("Audit")).unwrap();
        fs::write(root.join("Audit").join(core::FILE_NAME), bytes).unwrap();
    }

    fn file_lines(root: &Path) -> Vec<Vec<u8>> {
        fs::read(root.join("Audit").join(core::FILE_NAME))
            .unwrap()
            .split(|byte| *byte == b'\n')
            .filter(|line| !line.is_empty())
            .map(<[u8]>::to_vec)
            .collect()
    }

    #[test]
    fn the_frozen_qt_read_golden_replays_byte_for_byte_through_the_shared_reader() {
        let empty_root = scratch("golden-empty");
        let empty = query(&empty_root, &json!({"op": "audit_records"})).unwrap();
        let expected_empty: Value = serde_json::from_slice(include_bytes!(
            "../tests/fixtures/audit/empty.snapshot.json"
        ))
        .unwrap();
        assert_eq!(empty, expected_empty);
        fs::remove_dir_all(empty_root).unwrap();

        let root = scratch("golden");
        install_legacy(
            &root,
            include_bytes!("../tests/fixtures/audit/legacy-two-records.jsonl"),
        );
        let actual = query(&root, &json!({"op": "audit_records"})).unwrap();
        let expected: Value = serde_json::from_slice(include_bytes!(
            "../tests/fixtures/audit/legacy-two-records.snapshot.json"
        ))
        .unwrap();
        assert_eq!(actual, expected);
        assert_eq!(
            fs::read(root.join("Audit").join(core::FILE_NAME)).unwrap(),
            include_bytes!("../tests/fixtures/audit/legacy-two-records.jsonl"),
            "a snapshot never rewrites the file"
        );
        fs::remove_dir_all(root).unwrap();
    }

    #[test]
    fn the_frozen_unicode_path_golden_replays() {
        let root = scratch("café");
        let input = legacy_line(
            "00000005-1111-4222-8333-000000000005",
            1_793_800_003_000,
            "summary_layer",
            true,
            "cancelled",
            None,
            None,
            12,
        );
        install_legacy(&root, &input);
        let actual = query(&root, &json!({"op": "audit_records"})).unwrap();
        let expected: Value = serde_json::from_slice(include_bytes!(
            "../tests/fixtures/audit/legacy-unicode.snapshot.json"
        ))
        .unwrap();
        assert_eq!(actual, expected);
        fs::remove_dir_all(root).unwrap();
    }

    #[test]
    fn corrupt_and_unknown_legacy_lines_block_and_remain_byte_identical() {
        let corrupt_root = scratch("corrupt");
        install_legacy(
            &corrupt_root,
            b"{\"version\":1,\"id\":\"00000003-1111-4222-8333-000000000003\"",
        );
        let before = fs::read(corrupt_root.join("Audit").join(core::FILE_NAME)).unwrap();
        let corrupt_error = query(&corrupt_root, &json!({"op": "audit_records"})).unwrap_err();
        let expected_corrupt: Value = serde_json::from_slice(include_bytes!(
            "../tests/fixtures/audit/legacy-corrupt.snapshot.json"
        ))
        .unwrap();
        assert_eq!(Value::String(corrupt_error), expected_corrupt["error"]);
        assert!(
            query(
                &corrupt_root,
                &json!({"op": "audit_clear", "fingerprint": digest(&before)})
            )
            .is_err()
        );
        assert_eq!(
            fs::read(corrupt_root.join("Audit").join(core::FILE_NAME)).unwrap(),
            before
        );
        fs::remove_dir_all(corrupt_root).unwrap();

        let unknown_root = scratch("unknown");
        let mut unknown = legacy_line(
            "00000004-1111-4222-8333-000000000004",
            1_793_800_002_000,
            "translation",
            false,
            "sent",
            None,
            None,
            9,
        );
        unknown.pop();
        unknown.extend_from_slice(b",\"question\":\"SYNTHETIC_LEAK\"}\n");
        install_legacy(&unknown_root, &unknown);
        let error = query(&unknown_root, &json!({"op": "audit_records"})).unwrap_err();
        let expected_unknown: Value = serde_json::from_slice(include_bytes!(
            "../tests/fixtures/audit/legacy-unknown-field.snapshot.json"
        ))
        .unwrap();
        assert_eq!(Value::String(error.clone()), expected_unknown["error"]);
        assert!(!error.contains("SYNTHETIC_LEAK"));
        assert_eq!(
            fs::read(unknown_root.join("Audit").join(core::FILE_NAME)).unwrap(),
            unknown
        );
        fs::remove_dir_all(unknown_root).unwrap();
    }

    #[test]
    fn a_corrupt_tail_after_valid_records_still_blocks_the_whole_trail() {
        let root = scratch("corrupt-tail");
        let mut bytes = include_bytes!("../tests/fixtures/audit/legacy-two-records.jsonl").to_vec();
        bytes.extend_from_slice(b"{\"action\":\"translation\",\"at\":\"truncated");
        install_legacy(&root, &bytes);
        let error = query(&root, &json!({"op": "audit_records"})).unwrap_err();
        assert!(error.contains("unavailable or unreadable"));
        assert_eq!(
            fs::read(root.join("Audit").join(core::FILE_NAME)).unwrap(),
            bytes
        );
        let audit = observer(root.clone(), &test_plan(vec![plan_part(0, 1, &[1])]));
        assert!(audit.started().is_err());
        assert_eq!(
            fs::read(root.join("Audit").join(core::FILE_NAME)).unwrap(),
            bytes,
            "a blocked request must not rewrite the damaged tail"
        );
        fs::remove_dir_all(root).unwrap();
    }

    #[test]
    fn the_old_over_count_trail_is_still_refused_without_being_rewritten() {
        let root = scratch("too-many");
        let bytes: Vec<u8> = (0..501)
            .flat_map(|index| {
                legacy_line(
                    &format!("{index:08x}-1111-4222-8333-000000000000"),
                    1_793_800_000_000 + index,
                    "summarise",
                    false,
                    "sent",
                    None,
                    None,
                    1,
                )
            })
            .collect();
        install_legacy(&root, &bytes);
        let error = query(&root, &json!({"op": "audit_records"})).unwrap_err();
        let expected: Value = serde_json::from_slice(include_bytes!(
            "../tests/fixtures/audit/legacy-too-many.snapshot.json"
        ))
        .unwrap();
        assert_eq!(Value::String(error), expected["error"]);
        assert_eq!(
            fs::read(root.join("Audit").join(core::FILE_NAME)).unwrap(),
            bytes
        );
        fs::remove_dir_all(root).unwrap();
    }

    #[test]
    fn legacy_records_migrate_once_then_writes_stay_append_only() {
        let root = scratch("migrate");
        install_legacy(
            &root,
            include_bytes!("../tests/fixtures/audit/legacy-two-records.jsonl"),
        );
        let audit = observer(root.clone(), &test_plan(vec![plan_part(0, 40, &[1, 2])]));
        audit.started().unwrap();
        audit.part_started(0).unwrap();
        audit.finished(RequestOutcome::Sent).unwrap();

        let lines = file_lines(&root);
        assert_eq!(lines.len(), 3, "two legacy rows plus the new one");
        let parsed =
            core::parse_lines(&fs::read(root.join("Audit").join(core::FILE_NAME)).unwrap());
        assert_eq!(
            parsed.len(),
            3,
            "every legacy line was rewritten in the shared schema"
        );
        let second: Value = serde_json::from_slice(&lines[1]).unwrap();
        assert_eq!(second["qt"]["id"], "00000002-1111-4222-8333-000000000002");
        assert_eq!(second["qt"]["local"], false);
        assert_eq!(second["qt"]["http_status"], 400);
        assert_eq!(second["qt"]["duration_ms"], 1_844_674_407_370_955_559u64);
        assert_eq!(second["duration_ms"], 1_844_674_407_370_955_559i64);
        assert_eq!(second["outcome"], "failed");
        assert_eq!(second["code"], "http_error");

        let first: Value = serde_json::from_slice(&lines[0]).unwrap();
        assert_eq!(first["action"], "region_question");
        assert_eq!(first["outcome"], "sent");
        assert_eq!(first["at"], "2026-11-04T13:46:40Z");
        assert_eq!(first["qt"]["at_unix_ms"], 1_793_800_000_000i64);

        let before_second = fs::read(root.join("Audit").join(core::FILE_NAME)).unwrap();
        let audit = observer(root.clone(), &test_plan(vec![plan_part(0, 7, &[3])]));
        audit.started().unwrap();
        audit.part_started(0).unwrap();
        audit.finished(RequestOutcome::Sent).unwrap();
        let after = fs::read(root.join("Audit").join(core::FILE_NAME)).unwrap();
        assert!(
            after.starts_with(&before_second),
            "the second write appends without another migration rewrite"
        );
        assert_eq!(file_lines(&root).len(), 4);
        fs::remove_dir_all(root).unwrap();
    }

    #[test]
    fn migrated_snapshots_keep_the_qt_visible_fields() {
        let root = scratch("migrated-view");
        install_legacy(
            &root,
            include_bytes!("../tests/fixtures/audit/legacy-two-records.jsonl"),
        );
        let audit = observer(root.clone(), &test_plan(vec![plan_part(0, 10, &[1])]));
        audit.started().unwrap();
        audit.part_started(0).unwrap();
        audit.finished(RequestOutcome::Sent).unwrap();
        let view = query(&root, &json!({"op": "audit_records"})).unwrap();
        let rows = view["records"].as_array().unwrap();
        assert_eq!(rows.len(), 3);
        assert_eq!(rows[0]["action"], "summarise");
        assert_eq!(rows[1]["id"], "00000002-1111-4222-8333-000000000002");
        assert_eq!(rows[1]["http_status"], 400);
        assert_eq!(rows[1]["at_unix_ms"], 1_793_800_001_000i64);
        assert_eq!(rows[1]["duration_ms"], 1_844_674_407_370_955_559u64);
        assert_eq!(rows[2]["id"], "00000001-1111-4222-8333-000000000001");
        assert_eq!(rows[2]["local"], true);
        fs::remove_dir_all(root).unwrap();
    }

    #[test]
    fn legacy_only_labels_survive_migration_after_mapping_to_shared_values() {
        let root = scratch("legacy-labels");
        install_legacy(
            &root,
            &legacy_line(
                "00000008-1111-4222-8333-000000000008",
                1_793_800_006_000,
                "connection_test",
                true,
                "in_progress",
                Some("protocol"),
                None,
                8,
            ),
        );
        let before = query(&root, &json!({"op": "audit_records"})).unwrap();
        assert_eq!(before["records"][0]["action"], "connection_test");
        assert_eq!(before["records"][0]["outcome"], "in_progress");
        assert_eq!(before["records"][0]["code"], "protocol");

        let audit = observer(root.clone(), &test_plan(vec![plan_part(0, 3, &[1])]));
        audit.started().unwrap();
        audit.part_started(0).unwrap();
        audit.finished(RequestOutcome::Sent).unwrap();
        let line: Value = serde_json::from_slice(&file_lines(&root)[0]).unwrap();
        assert_eq!(line["action"], "document_chat");
        assert_eq!(line["outcome"], "cancelled");
        assert_eq!(line["code"], "protocol_error");
        assert_eq!(line["qt"]["action"], "connection_test");
        assert_eq!(line["qt"]["outcome"], "in_progress");
        assert_eq!(line["qt"]["code"], "protocol");

        let after = query(&root, &json!({"op": "audit_records"})).unwrap();
        assert_eq!(after["records"][1]["action"], "connection_test");
        assert_eq!(after["records"][1]["outcome"], "in_progress");
        assert_eq!(after["records"][1]["code"], "protocol");
        fs::remove_dir_all(root).unwrap();
    }

    #[test]
    fn the_frozen_old_write_cycle_matches_except_fields_the_shared_schema_lacks() {
        let root = scratch("write-cycle");
        let mut plan = test_plan(vec![plan_part(0, 4, &[1])]);
        plan.action = AiActionRecord::RegionQuestion;
        plan.endpoint = "http://127.0.0.1:11434/v1/chat/completions".to_string();
        plan.host = "127.0.0.1".to_string();
        plan.is_local = true;
        for outcome in [
            RequestOutcome::Sent,
            RequestOutcome::Cancelled,
            RequestOutcome::HttpError(429),
            RequestOutcome::Failed(RequestFailure::Timeout),
        ] {
            let audit = observer(root.clone(), &plan);
            audit.started().unwrap();
            audit.part_started(0).unwrap();
            audit.finished(outcome).unwrap();
        }
        let golden: Value = serde_json::from_slice(include_bytes!(
            "../tests/fixtures/audit/qt-write-cycle.snapshot.json"
        ))
        .unwrap();
        let frozen_keys: Value = serde_json::from_slice(include_bytes!(
            "../tests/fixtures/audit/qt-write-cycle.keys.json"
        ))
        .unwrap();
        let actual = query(&root, &json!({"op": "audit_records"})).unwrap();
        let actual_rows = actual["records"].as_array().unwrap();
        let golden_rows = golden["records"].as_array().unwrap();
        assert_eq!(actual_rows.len(), golden_rows.len());
        for (row, expected) in actual_rows.iter().zip(golden_rows) {
            for key in frozen_keys["row_keys"].as_array().unwrap() {
                assert!(
                    row.get(key.as_str().unwrap()).is_some(),
                    "the frozen Qt column {key} is still present"
                );
            }
            assert_eq!(row["action"], expected["action"]);
            assert_eq!(row["outcome"], expected["outcome"]);
            assert_eq!(row["code"], expected["code"]);
            assert_eq!(row["local"], expected["local"]);
            assert_eq!(row["version"], expected["version"]);
        }
        // The retired writer stored the numeric HTTP status; the shared schema has one
        // `http_error` code and no status field. This is the one frozen column that changes.
        assert_eq!(golden_rows[1]["http_status"], 429);
        assert_eq!(actual_rows[1]["http_status"], Value::Null);
        fs::remove_dir_all(root).unwrap();
    }

    #[test]
    fn multi_part_cancel_and_pre_part_accounting_match_the_shared_attempt() {
        let root = scratch("accounting");
        let plan = test_plan(vec![plan_part(0, 200, &[2, 1]), plan_part(1, 50, &[3])]);
        let audit = observer(root.clone(), &plan);
        audit.started().unwrap();
        audit.part_started(0).unwrap();
        audit.part_started(1).unwrap();
        audit.finished(RequestOutcome::Cancelled).unwrap();
        let view = query(&root, &json!({"op": "audit_records"})).unwrap();
        let rows = view["records"].as_array().unwrap();
        assert_eq!(rows.len(), 2, "one record per started part");
        assert_eq!(rows[0]["outcome"], "cancelled");
        assert_eq!(rows[0]["characters"], 50);
        assert_eq!(rows[0]["pages"], json!([3]));
        assert_eq!(rows[1]["outcome"], "sent");
        assert_eq!(rows[1]["characters"], 200);
        assert_eq!(rows[1]["pages"], json!([1, 2]), "pages are sorted");

        let audit = observer(root.clone(), &plan);
        audit.started().unwrap();
        audit.finished(RequestOutcome::Cancelled).unwrap();
        let view = query(&root, &json!({"op": "audit_records"})).unwrap();
        let rows = view["records"].as_array().unwrap();
        assert_eq!(rows.len(), 3);
        assert_eq!(rows[0]["outcome"], "cancelled");
        assert_eq!(rows[0]["characters"], 0);
        assert_eq!(rows[0]["pages"], json!([]));
        fs::remove_dir_all(root).unwrap();
    }

    #[test]
    fn a_shared_pre_send_refusal_is_visible_in_the_qt_snapshot() {
        let root = scratch("refusal");
        let directory = root.join("Audit");
        let update = trail_for(&directory).refuse(
            AiAuditActionRecord::RegionQuestion,
            "api.openai.com".to_string(),
            "mock-model".to_string(),
            AiAuditCodeRecord::NoApiKey,
            SystemTime::now(),
        );
        assert_eq!(
            update.records.as_ref().map(Vec::len),
            Some(1),
            "the shared refusal wrote one record"
        );
        assert_eq!(update.write_error, None);
        let view = query(&root, &json!({"op": "audit_records"})).unwrap();
        let row = &view["records"][0];
        assert_eq!(row["action"], "region_question");
        assert_eq!(row["outcome"], "refused");
        assert_eq!(row["code"], "no_api_key");
        assert_eq!(row["characters"], 0);
        assert_eq!(row["pages"], json!([]));
        assert_eq!(row["host"], "api.openai.com");
        assert_eq!(row["local"], false);
        fs::remove_dir_all(root).unwrap();
    }

    #[test]
    fn http_failures_and_privacy_match_the_shared_record() {
        let root = scratch("privacy");
        let plan = test_plan(vec![{
            let mut part = plan_part(0, 12, &[4]);
            part.image = Some(AiPlanImageRecord {
                png: b"PNG_BYTES_MUST_NOT_BE_STORED".to_vec(),
                width_px: 3,
                height_px: 2,
            });
            part
        }]);
        let audit = observer(root.clone(), &plan);
        audit.started().unwrap();
        audit.part_started(0).unwrap();
        audit.finished(RequestOutcome::HttpError(429)).unwrap();
        let bytes = fs::read(root.join("Audit").join(core::FILE_NAME)).unwrap();
        let written = core::parse_lines(&bytes);
        assert_eq!(written.len(), 1);
        assert_eq!(
            bytes,
            core::encode_line(written[0].record()).unwrap(),
            "a Qt record is exactly the shared encoder's line, with no desktop-only member"
        );
        for forbidden in [
            "DOCUMENT_TITLE_MUST_NOT_BE_STORED",
            "SYSTEM_PROMPT_MUST_NOT_BE_STORED",
            "USER_PROMPT_MUST_NOT_BE_STORED",
            "WIRE_BODY_MUST_NOT_BE_STORED",
            "PNG_BYTES_MUST_NOT_BE_STORED",
            "/Users/",
            "sk-live",
        ] {
            assert!(
                !bytes
                    .windows(forbidden.len())
                    .any(|window| window == forbidden.as_bytes()),
                "{forbidden} entered the audit file"
            );
        }
        let view = query(&root, &json!({"op": "audit_records"})).unwrap();
        let row = &view["records"][0];
        assert_eq!(row["action"], "summarise");
        assert_eq!(row["outcome"], "failed");
        assert_eq!(row["code"], "http_error");
        assert_eq!(row["http_status"], Value::Null);
        assert_eq!(row["image"]["width_px"], 3);
        assert_eq!(row["image"]["height_px"], 2);
        assert_eq!(row["host"], "api.openai.com", "the endpoint host wins");
        assert_eq!(row["id"].as_str().unwrap().len(), 36);
        let text = view.to_string();
        assert!(!text.contains("PNG_BYTES"));
        assert!(!text.contains("MUST_NOT_BE_STORED"));
        fs::remove_dir_all(root).unwrap();
    }

    #[test]
    fn rotation_stays_inside_the_shared_bounds_and_keeps_unknown_members() {
        let root = scratch("rotation");
        fs::create_dir_all(root.join("Audit")).unwrap();
        let mut bytes = Vec::new();
        for index in 0..499u32 {
            let record = core::AuditRecord {
                at: UNIX_EPOCH + Duration::from_secs(1_767_323_045 + u64::from(index)),
                action: core::AuditAction::Translation,
                host: "audit.example".to_string(),
                model: "m".to_string(),
                characters: i64::from(index),
                pages: Vec::new(),
                image: None,
                outcome: core::AuditOutcome::Sent,
                code: None,
                duration_ms: 1,
            };
            bytes.extend_from_slice(&core::encode_line(&record).unwrap());
        }
        // The newest line before the append carries a member the shared schema does not know.
        // Rotation must copy it verbatim when the appended record pushes the file past the bound.
        bytes.extend_from_slice(
            br#"{"action":"translation","at":"2030-01-02T03:04:05Z","characters":999,"duration_ms":1,"future_member":"kept","host":"audit.example","model":"m","outcome":"sent","pages":[]}
"#,
        );
        fs::write(root.join("Audit").join(core::FILE_NAME), &bytes).unwrap();

        let audit = observer(root.clone(), &test_plan(vec![plan_part(0, 1, &[1])]));
        audit.started().unwrap();
        audit.part_started(0).unwrap();
        audit.finished(RequestOutcome::Sent).unwrap();
        let bytes = fs::read(root.join("Audit").join(core::FILE_NAME)).unwrap();
        assert!(bytes.len() <= core::MAX_BYTES, "the byte bound holds");
        let lines: Vec<&[u8]> = bytes
            .split_inclusive(|byte| *byte == b'\n')
            .filter(|line| !line.is_empty())
            .collect();
        assert_eq!(lines.len(), core::MAX_RECORDS, "the count bound holds");
        assert!(
            bytes
                .windows(b"\"future_member\":\"kept\"".len())
                .any(|window| window == b"\"future_member\":\"kept\""),
            "the unknown member of a retained line survives rotation"
        );
        fs::remove_dir_all(root).unwrap();
    }

    #[test]
    fn clearing_requires_the_exact_reviewed_snapshot_and_keeps_user_data() {
        let root = scratch("clear");
        let plan = test_plan(vec![plan_part(0, 3, &[1])]);
        for _ in 0..2 {
            let audit = observer(root.clone(), &plan);
            audit.started().unwrap();
            audit.part_started(0).unwrap();
            audit.finished(RequestOutcome::Sent).unwrap();
        }
        let view = query(&root, &json!({"op": "audit_records"})).unwrap();
        let first = view["fingerprint"].as_str().unwrap().to_string();
        let audit = observer(root.clone(), &plan);
        audit.started().unwrap();
        audit.part_started(0).unwrap();
        audit.finished(RequestOutcome::Sent).unwrap();
        let before = fs::read(root.join("Audit").join(core::FILE_NAME)).unwrap();
        let error = query(&root, &json!({"op": "audit_clear", "fingerprint": first})).unwrap_err();
        assert!(error.contains("changed"));
        assert_eq!(
            fs::read(root.join("Audit").join(core::FILE_NAME)).unwrap(),
            before
        );
        let current = query(&root, &json!({"op": "audit_records"})).unwrap();
        let cleared = query(
            &root,
            &json!({
                "op": "audit_clear",
                "fingerprint": current["fingerprint"].clone(),
            }),
        )
        .unwrap();
        assert!(cleared["records"].as_array().unwrap().is_empty());
        assert!(
            fs::read(root.join("Audit").join(core::FILE_NAME))
                .unwrap()
                .is_empty()
        );
        fs::remove_dir_all(root).unwrap();
    }

    #[cfg(unix)]
    #[test]
    fn the_trail_and_its_directory_are_owner_only() {
        use std::os::unix::fs::PermissionsExt;
        let root = scratch("permissions");
        let audit = observer(root.clone(), &test_plan(vec![plan_part(0, 1, &[1])]));
        audit.started().unwrap();
        audit.part_started(0).unwrap();
        audit.finished(RequestOutcome::Sent).unwrap();
        let directory = root.join("Audit");
        let file_mode = fs::metadata(directory.join(core::FILE_NAME))
            .unwrap()
            .permissions()
            .mode()
            & 0o777;
        let directory_mode = fs::metadata(&directory).unwrap().permissions().mode() & 0o777;
        assert_eq!(file_mode, 0o600);
        assert_eq!(directory_mode, 0o700);
        fs::remove_dir_all(root).unwrap();
    }
}
