//! The local audit trail for outgoing AI requests.
//!
//! The trail records one line per outgoing request, not one line per reader action: a plan with
//! several parts, a layered-summary batch and a retried row each append their own record. The
//! record is metadata only. It has no field for document text, prompts, questions, answers, file
//! paths, document names, image bytes or credentials, so a caller cannot add content to it
//! without changing this type (a visible, reviewed act).
//!
//! # On-disk format
//!
//! The format is the one the macOS shell has written since the trail was introduced, and it must
//! stay byte-compatible so a reader keeps the history they already have:
//!
//! * one compact JSON object per line, UTF-8, terminated by `\n`;
//! * keys in alphabetical order (Swift `JSONEncoder`'s `.sortedKeys`);
//! * `at` is an ISO-8601 UTC instant with second precision and a `Z` suffix
//!   (`2026-01-02T03:04:05Z`), never an epoch number;
//! * optional members (`code`, `image`) are omitted when absent;
//! * unknown members are ignored on read and retained verbatim on rotation.
//!
//! Rotation is the one non-append operation. It rewrites the file with the newest records that
//! fit the count and byte bounds, but it keeps each retained record's **original bytes**: an old
//! line is never decoded and re-encoded, so a newer writer's unknown fields survive. A single
//! record is always kept even when it is larger than the byte bound, and no partial line is left
//! behind.
//!
//! # Storage boundary
//!
//! The core owns the schema, validation, attempt accounting, append/rotation and corrupt-line
//! policy. It takes a file path; choosing the directory (the application cache) stays with the
//! platform shell. Nothing here reads the document, the prompt or the provider response.

use std::collections::BTreeSet;
use std::fmt;
use std::fs::{self, OpenOptions};
use std::io::{Read, Seek, SeekFrom, Write};
use std::path::{Path, PathBuf};
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant, SystemTime, UNIX_EPOCH};

use serde::{Deserialize, Serialize};

/// The audit file name. The directory is chosen by the platform shell.
pub const FILE_NAME: &str = "ai-requests.jsonl";
/// Newest records kept. The count bound and the byte bound are applied together.
pub const MAX_RECORDS: usize = 500;
/// Byte bound for the JSONL file (256 KiB).
pub const MAX_BYTES: usize = 256 * 1024;

/// The action kinds the audit distinguishes. These are the six reader-facing categories, not the
/// internal Rust action names: three summary actions share `summarise`, and the separately
/// previewed consolidation is `summary_layer`.
#[derive(Clone, Copy, Debug, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum AuditAction {
    Summarise,
    SelectionQuestion,
    Translation,
    DocumentChat,
    RegionQuestion,
    SummaryLayer,
}

/// How one attempt ended. `sent` means the transport accepted and completed the request.
#[derive(Clone, Copy, Debug, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum AuditOutcome {
    Sent,
    Refused,
    Failed,
    Cancelled,
}

/// Stable, non-text failure and refusal categories.
///
/// The trail never stores an error message: provider messages can quote document text, and a
/// message field would be a content leak by construction. The shell maps its typed errors onto
/// this fixed vocabulary.
#[derive(Clone, Copy, Debug, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum AuditCode {
    NoEndpoint,
    NoApiKey,
    SignedOut,
    ConnectionChanged,
    KeychainUnavailable,
    VisionUnsupported,
    EmptyContext,
    NothingRelevant,
    InvalidSettings,
    NotConfigured,
    Unauthorized,
    RateLimited,
    HttpError,
    Unreachable,
    Offline,
    LocalServer,
    Timeout,
    ProtocolError,
    UnsupportedCapability,
    ProviderError,
    Other,
}

/// Pixel size of the picture the request carried. The image bytes themselves are never kept.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct AuditImage {
    pub width_px: i64,
    pub height_px: i64,
}

/// One append-only audit record.
///
/// The shape is the content guard: there is no field for document text, prompt text, question or
/// answer text, a file path, a document title, a provider message, or image bytes.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct AuditRecord {
    /// When the request attempt started.
    pub at: SystemTime,
    pub action: AuditAction,
    /// Host only: never the full URL (a URL can contain a path the reader typed).
    pub host: String,
    pub model: String,
    /// Characters in the request body's system and user messages. Counts only.
    pub characters: i64,
    /// 1-based page numbers whose text the request carried, sorted and de-duplicated.
    pub pages: Vec<i64>,
    pub image: Option<AuditImage>,
    pub outcome: AuditOutcome,
    /// A fixed category, never free text. `None` for `sent` and `cancelled`.
    pub code: Option<AuditCode>,
    pub duration_ms: i64,
}

/// Why an audit file operation failed. Callers show the message; the request itself is never
/// failed because the best-effort trail could not be written.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum AuditErrorKind {
    Read,
    Write,
    Clear,
    Rotate,
    /// An earlier panic poisoned the in-memory state; the file is still the source of truth.
    Locked,
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct AuditError {
    pub kind: AuditErrorKind,
    pub detail: String,
}

impl AuditError {
    fn new(kind: AuditErrorKind, detail: impl Into<String>) -> Self {
        Self {
            kind,
            detail: detail.into(),
        }
    }

    fn io(kind: AuditErrorKind, action: &str, error: std::io::Error) -> Self {
        Self::new(kind, format!("{action}: {error}"))
    }

    /// The message shown after the shell's existing sentence ("The local audit record could not
    /// be written: …").
    pub fn detail(&self) -> &str {
        &self.detail
    }
}

impl fmt::Display for AuditError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.write_str(&self.detail)
    }
}

impl std::error::Error for AuditError {}

/// One parsed line: the typed record plus the exact bytes it came from.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct AuditLine {
    record: AuditRecord,
    raw: Vec<u8>,
}

impl AuditLine {
    pub fn record(&self) -> &AuditRecord {
        &self.record
    }

    /// The original bytes, including their `\n` when the file had one.
    pub fn raw(&self) -> &[u8] {
        &self.raw
    }
}

/// Parse every valid record from `bytes`, preserving each line's exact bytes.
///
/// Blank lines, corrupt lines and unknown schema values are skipped, exactly as the shell's
/// previous decoder did: one unreadable line must not hide the readable records before and after
/// it. Skipped lines are not retained, so the next rotation removes them.
pub fn parse_lines(bytes: &[u8]) -> Vec<AuditLine> {
    let mut lines = Vec::new();
    for raw in bytes.split_inclusive(|byte| *byte == b'\n') {
        let content = raw.strip_suffix(b"\n").unwrap_or(raw);
        if let Some(record) = decode_record(content) {
            lines.push(AuditLine {
                record,
                raw: raw.to_vec(),
            });
        }
    }
    lines
}

/// Serialize one record to its JSONL line (including the terminating newline).
///
/// Keys are inserted in alphabetical order and `serde_json::Map` either sorts them itself or
/// preserves this insertion order, so the bytes match Swift's `.sortedKeys` encoder in both
/// feature configurations.
pub fn encode_line(record: &AuditRecord) -> Result<Vec<u8>, AuditError> {
    let mut object = serde_json::Map::new();
    object.insert("action".to_string(), enum_value(&record.action)?);
    object.insert(
        "at".to_string(),
        serde_json::Value::String(format_timestamp(record.at)),
    );
    object.insert(
        "characters".to_string(),
        serde_json::Value::from(record.characters),
    );
    if let Some(code) = record.code {
        object.insert("code".to_string(), enum_value(&code)?);
    }
    object.insert(
        "duration_ms".to_string(),
        serde_json::Value::from(record.duration_ms),
    );
    object.insert(
        "host".to_string(),
        serde_json::Value::String(record.host.clone()),
    );
    if let Some(image) = record.image {
        let mut image_object = serde_json::Map::new();
        image_object.insert(
            "height_px".to_string(),
            serde_json::Value::from(image.height_px),
        );
        image_object.insert(
            "width_px".to_string(),
            serde_json::Value::from(image.width_px),
        );
        object.insert("image".to_string(), serde_json::Value::Object(image_object));
    }
    object.insert(
        "model".to_string(),
        serde_json::Value::String(record.model.clone()),
    );
    object.insert("outcome".to_string(), enum_value(&record.outcome)?);
    object.insert(
        "pages".to_string(),
        serde_json::Value::Array(
            record
                .pages
                .iter()
                .copied()
                .map(serde_json::Value::from)
                .collect(),
        ),
    );
    let mut line = serde_json::to_vec(&serde_json::Value::Object(object)).map_err(|error| {
        AuditError::new(
            AuditErrorKind::Write,
            format!("could not encode the audit record: {error}"),
        )
    })?;
    line.push(b'\n');
    Ok(line)
}

fn enum_value<T: Serialize>(value: &T) -> Result<serde_json::Value, AuditError> {
    serde_json::to_value(value).map_err(|error| {
        AuditError::new(
            AuditErrorKind::Write,
            format!("could not encode an audit field: {error}"),
        )
    })
}

/// The JSON wire shape. Unknown members are deliberately not denied: a newer writer's extra
/// fields must survive a rotation, and only the known members are interpreted here.
#[derive(Deserialize)]
struct WireRecord {
    at: String,
    action: AuditAction,
    host: String,
    model: String,
    characters: i64,
    pages: Vec<i64>,
    image: Option<WireImage>,
    outcome: AuditOutcome,
    code: Option<AuditCode>,
    #[serde(rename = "duration_ms")]
    duration_ms: i64,
}

#[derive(Deserialize)]
struct WireImage {
    width_px: i64,
    height_px: i64,
}

fn decode_record(line: &[u8]) -> Option<AuditRecord> {
    let text = std::str::from_utf8(line).ok()?;
    if text.trim().is_empty() {
        return None;
    }
    let wire: WireRecord = serde_json::from_str(text).ok()?;
    Some(AuditRecord {
        at: parse_timestamp(&wire.at)?,
        action: wire.action,
        host: wire.host,
        model: wire.model,
        characters: wire.characters,
        pages: wire.pages,
        image: wire.image.map(|image| AuditImage {
            width_px: image.width_px,
            height_px: image.height_px,
        }),
        outcome: wire.outcome,
        code: wire.code,
        duration_ms: wire.duration_ms,
    })
}

/// Format a `SystemTime` exactly as Swift's `JSONEncoder.iso8601` did: whole seconds, UTC, `Z`.
fn format_timestamp(at: SystemTime) -> String {
    let at: chrono::DateTime<chrono::Utc> = at.into();
    at.format("%Y-%m-%dT%H:%M:%SZ").to_string()
}

/// Parse the timestamp shapes the shell's decoder accepted.
///
/// `ISO8601DateFormatter` with `.withInternetDateTime` accepted `Z`, a lowercase `z`, `+HH:MM`
/// and `+HHMM`, but rejected fractional seconds. This parser keeps the same surface so a line
/// that was corrupt to the old reader is still corrupt to this one.
fn parse_timestamp(raw: &str) -> Option<SystemTime> {
    let bytes = raw.as_bytes();
    if bytes.len() < 20
        || bytes.get(4) != Some(&b'-')
        || bytes.get(7) != Some(&b'-')
        || bytes.get(10) != Some(&b'T')
        || bytes.get(13) != Some(&b':')
        || bytes.get(16) != Some(&b':')
    {
        return None;
    }
    let offset = &raw[19..];
    let normalized_offset = match offset {
        "Z" | "z" => "Z".to_string(),
        _ if offset.len() == 6
            && (offset.starts_with('+') || offset.starts_with('-'))
            && offset.as_bytes().get(3) == Some(&b':') =>
        {
            offset.to_string()
        }
        _ if offset.len() == 5
            && (offset.starts_with('+') || offset.starts_with('-'))
            && offset.as_bytes().get(3).is_some_and(u8::is_ascii_digit) =>
        {
            format!("{}:{}", &offset[..3], &offset[3..])
        }
        _ => return None,
    };
    let normalized = format!("{}{}", &raw[..19], normalized_offset);
    let parsed = chrono::DateTime::parse_from_rfc3339(&normalized).ok()?;
    Some(parsed.into())
}

/// Host of the exact endpoint the transport will contact, without its port.
///
/// Equivalent to the shell's `URL(string: plan.endpoint)?.host ?? plan.host`: the plan may have
/// been converted to the fixed ChatGPT endpoint after its `host` field was filled, so the
/// endpoint is the authority on what is actually contacted.
fn endpoint_host(endpoint: &str) -> Option<&str> {
    let (_, rest) = endpoint.split_once("://")?;
    let authority_end = rest.find(['/', '?', '#']).unwrap_or(rest.len());
    let mut authority = &rest[..authority_end];
    if let Some((_, host)) = authority.rsplit_once('@') {
        authority = host;
    }
    if authority.is_empty() {
        return None;
    }
    if let Some(bracketed) = authority.strip_prefix('[') {
        let (host, _) = bracketed.split_once(']')?;
        return (!host.is_empty()).then_some(host);
    }
    let host = authority.split(':').next().unwrap_or(authority);
    (!host.is_empty()).then_some(host)
}

fn line_byte_len(line: &AuditLine) -> usize {
    line.raw.len() + usize::from(!line.raw.ends_with(b"\n"))
}

fn joined_lines<'a>(lines: impl IntoIterator<Item = &'a AuditLine>) -> Vec<u8> {
    let mut bytes = Vec::new();
    for line in lines {
        bytes.extend_from_slice(&line.raw);
        if !line.raw.ends_with(b"\n") {
            bytes.push(b'\n');
        }
    }
    bytes
}

/// The bounded, file-backed trail. The platform shell chooses the path.
pub struct AuditTrail {
    path: PathBuf,
    max_records: usize,
    max_bytes: usize,
    state: Mutex<TrailState>,
}

#[derive(Default)]
struct TrailState {
    /// Valid lines in file order (append order once a legacy rotation is migrated).
    lines: Vec<AuditLine>,
    /// A file rotated by the pre-refactor shell was written newest-first. Such a file is held in
    /// its original order (so the current display order is unchanged) and rewritten in append
    /// order on the next write.
    legacy_reversed: bool,
}

impl AuditTrail {
    /// Open (or prepare to create) the trail at `path`. No I/O happens until [`Self::load`].
    pub fn new(path: PathBuf, max_records: usize, max_bytes: usize) -> Self {
        Self {
            path,
            max_records: max_records.max(1),
            max_bytes: max_bytes.max(1),
            state: Mutex::new(TrailState::default()),
        }
    }

    pub fn path(&self) -> &Path {
        &self.path
    }

    /// Re-read the file and apply the bounds. A read failure leaves the trail empty, matching
    /// the previous best-effort loader; only a rotation failure is reported.
    pub fn load(&self) -> Option<AuditError> {
        let Ok(mut state) = lock_state(&self.state) else {
            return Some(AuditError::new(
                AuditErrorKind::Locked,
                "the local audit trail is unavailable until LyraReader restarts".to_string(),
            ));
        };
        let bytes = match fs::read(&self.path) {
            Ok(bytes) => bytes,
            Err(error) if error.kind() == std::io::ErrorKind::NotFound => Vec::new(),
            Err(_) => {
                state.lines.clear();
                state.legacy_reversed = false;
                return None;
            }
        };
        state.lines = parse_lines(&bytes);
        state.legacy_reversed = looks_reversed(&state.lines);
        if state.lines.len() > self.max_records || bytes.len() > self.max_bytes {
            return self.rotate_locked(&mut state).err();
        }
        None
    }

    /// Records newest first, which is how the panel lists recent requests.
    pub fn records(&self) -> Result<Vec<AuditRecord>, AuditError> {
        let state = lock_state(&self.state).map_err(|_| {
            AuditError::new(
                AuditErrorKind::Locked,
                "the local audit trail is unavailable until LyraReader restarts".to_string(),
            )
        })?;
        Ok(state
            .lines
            .iter()
            .rev()
            .map(|line| line.record.clone())
            .collect())
    }

    /// Append one finished record, rotating when the new record crosses either bound.
    pub fn append(&self, record: AuditRecord) -> Result<AppendOutcome, AuditError> {
        let line = encode_line(&record)?;
        let mut state = lock_state(&self.state).map_err(|_| {
            AuditError::new(
                AuditErrorKind::Locked,
                "the local audit trail is unavailable until LyraReader restarts".to_string(),
            )
        })?;
        let file_bytes = if state.legacy_reversed {
            // One-time migration: a file written by the old rotation is newest-first on disk.
            // Rewrite it in append order while keeping every line's exact bytes.
            let ordered: Vec<AuditLine> = state.lines.iter().rev().cloned().collect();
            let mut bytes = joined_lines(ordered.iter());
            bytes.extend_from_slice(&line);
            let written_bytes = bytes.len() as u64;
            write_atomic(&self.path, &bytes).map_err(|error| {
                AuditError::io(
                    AuditErrorKind::Write,
                    "could not write the audit file",
                    error,
                )
            })?;
            let mut entries = ordered;
            entries.push(AuditLine {
                record: record.clone(),
                raw: line,
            });
            state.lines = entries;
            state.legacy_reversed = false;
            written_bytes
        } else {
            let written_bytes = append_line(&self.path, &line).map_err(|error| {
                AuditError::io(
                    AuditErrorKind::Write,
                    "could not write the audit file",
                    error,
                )
            })?;
            state.lines.push(AuditLine {
                record: record.clone(),
                raw: line,
            });
            written_bytes
        };
        let rotation_error =
            if state.lines.len() > self.max_records || file_bytes > self.max_bytes as u64 {
                self.rotate_locked(&mut state).err()
            } else {
                None
            };
        Ok(AppendOutcome {
            records: state
                .lines
                .iter()
                .rev()
                .map(|line| line.record.clone())
                .collect(),
            rotation_error,
        })
    }

    /// Delete every record and truncate the file. The file stays in place (empty), so a reader
    /// can verify that clearing removed the bytes rather than moving them.
    pub fn clear(&self) -> Result<(), AuditError> {
        let mut state = lock_state(&self.state).map_err(|_| {
            AuditError::new(
                AuditErrorKind::Locked,
                "the local audit trail is unavailable until LyraReader restarts".to_string(),
            )
        })?;
        // Match the previous implementation: the in-memory list is cleared first, even if the
        // truncated file cannot be written.
        state.lines.clear();
        state.legacy_reversed = false;
        create_parent(&self.path).map_err(|error| {
            AuditError::io(
                AuditErrorKind::Clear,
                "could not create the audit directory",
                error,
            )
        })?;
        let mut options = OpenOptions::new();
        options.write(true).create(true).truncate(true);
        #[cfg(unix)]
        {
            use std::os::unix::fs::OpenOptionsExt;
            options.mode(0o600);
        }
        options.open(&self.path).map_err(|error| {
            AuditError::io(
                AuditErrorKind::Clear,
                "could not truncate the audit file",
                error,
            )
        })?;
        Ok(())
    }

    /// Start one timed attempt. Nothing is written until a part starts or the attempt finishes.
    pub fn begin(self: &Arc<Self>, plan: AttemptPlan, action: AuditAction) -> Attempt {
        let host = endpoint_host(&plan.endpoint)
            .unwrap_or(&plan.host)
            .to_string();
        Attempt {
            trail: Arc::clone(self),
            action,
            host,
            model: plan.model,
            parts: plan.parts,
            started_at: SystemTime::now(),
            started: Instant::now(),
            state: Mutex::new(AttemptState::default()),
        }
    }

    /// Record an attempt refused before a plan could be built. A refusal always has zero
    /// characters and no pages: nothing left this Mac.
    pub fn refuse(
        &self,
        action: AuditAction,
        host: String,
        model: String,
        code: AuditCode,
        started_at: SystemTime,
    ) -> AttemptUpdate {
        let duration_ms = elapsed_since(started_at);
        let record = AuditRecord {
            at: started_at,
            action,
            host,
            model,
            characters: 0,
            pages: Vec::new(),
            image: None,
            outcome: AuditOutcome::Refused,
            code: Some(code),
            duration_ms,
        };
        self.append_for_attempt(record)
    }

    fn append_for_attempt(&self, record: AuditRecord) -> AttemptUpdate {
        match self.append(record) {
            Ok(outcome) => AttemptUpdate {
                records: Some(outcome.records),
                write_error: None,
                rotation_error: outcome.rotation_error,
            },
            Err(error) => AttemptUpdate {
                records: None,
                write_error: Some(error),
                rotation_error: None,
            },
        }
    }

    /// Keep the newest records that fit both bounds and replace the file atomically.
    ///
    /// The newest record is always kept even if it alone is larger than the byte bound. Retained
    /// lines are copied byte for byte and written in append order; only records outside the
    /// bounds are dropped, oldest first.
    fn rotate_locked(&self, state: &mut TrailState) -> Result<(), AuditError> {
        let ordered: Vec<&AuditLine> = if state.legacy_reversed {
            state.lines.iter().rev().collect()
        } else {
            state.lines.iter().collect()
        };
        let mut kept_reversed: Vec<&AuditLine> = Vec::new();
        let mut kept_bytes = 0usize;
        for line in ordered.iter().rev() {
            let length = line_byte_len(line);
            if !kept_reversed.is_empty()
                && (kept_reversed.len() >= self.max_records
                    || kept_bytes.saturating_add(length) > self.max_bytes)
            {
                break;
            }
            kept_bytes = kept_bytes.saturating_add(length);
            kept_reversed.push(line);
        }
        let kept: Vec<AuditLine> = kept_reversed
            .iter()
            .rev()
            .map(|line| (*line).clone())
            .collect();
        let bytes = joined_lines(kept.iter());
        write_atomic(&self.path, &bytes).map_err(|error| {
            AuditError::io(
                AuditErrorKind::Rotate,
                "could not rotate the audit file",
                error,
            )
        })?;
        state.lines = kept;
        state.legacy_reversed = false;
        Ok(())
    }
}

/// One record appended by an attempt event, plus the errors the shell should surface.
#[derive(Clone, Debug, Default)]
pub struct AttemptUpdate {
    /// The trail's records (newest first) when a record was appended; `None` when the event made
    /// no record.
    pub records: Option<Vec<AuditRecord>>,
    pub write_error: Option<AuditError>,
    pub rotation_error: Option<AuditError>,
}

/// The outcome of one append.
#[derive(Clone, Debug)]
pub struct AppendOutcome {
    pub records: Vec<AuditRecord>,
    pub rotation_error: Option<AuditError>,
}

/// One part of a previewed plan, reduced to counts and page numbers at attempt start.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct AttemptPart {
    pub index: u32,
    pub characters: i64,
    pub pages: Vec<i64>,
    pub image: Option<AuditImage>,
}

/// The metadata an attempt needs from a previewed plan. It deliberately carries no prompt text,
/// no image bytes and no document identity. `endpoint` is only used to derive the host; it is
/// never written to a record.
#[derive(Clone, Debug)]
pub struct AttemptPlan {
    pub endpoint: String,
    pub host: String,
    pub model: String,
    pub parts: Vec<AttemptPart>,
}

/// The in-flight half of one attempt.
///
/// One record is written per part that actually starts: a plan with several parts is several
/// outgoing requests, and the audit must not turn them into one line. [`Self::part_started`]
/// closes the previous part as sent (the transport only moves on after it succeeded); the
/// terminal event closes the current part with its real outcome.
///
/// **The duration anchor is the attempt's start, not the part's.** The attempt is created when
/// the reader's action is approved and the request is about to leave; the first `part_started`
/// can arrive much later on a loaded machine. Every record for one attempt therefore carries the
/// whole interval from approval to its terminal event.
pub struct Attempt {
    trail: Arc<AuditTrail>,
    action: AuditAction,
    host: String,
    model: String,
    parts: Vec<AttemptPart>,
    started_at: SystemTime,
    started: Instant,
    state: Mutex<AttemptState>,
}

#[derive(Default)]
struct AttemptState {
    current_part: Option<u32>,
    recorded_parts: BTreeSet<u32>,
    started_any_part: bool,
    refusal_recorded: bool,
    finished: bool,
}

impl Attempt {
    /// Observe that `index` started. The previous part, if any, is closed as sent.
    pub fn part_started(&self, index: u32) -> AttemptUpdate {
        let Ok(mut state) = lock_state(&self.state) else {
            return AttemptUpdate {
                records: None,
                write_error: Some(AuditError::new(
                    AuditErrorKind::Locked,
                    "the local audit attempt is unavailable".to_string(),
                )),
                rotation_error: None,
            };
        };
        if state.finished || state.current_part == Some(index) {
            return AttemptUpdate::default();
        }
        let mut update = AttemptUpdate::default();
        if let Some(previous) = state.current_part {
            update = self.record_locked(&mut state, previous, AuditOutcome::Sent, None);
        }
        state.current_part = Some(index);
        state.started_any_part = true;
        update
    }

    /// Close the attempt with its terminal outcome. Idempotent: later events are ignored.
    pub fn finish(&self, outcome: AuditOutcome, code: Option<AuditCode>) -> AttemptUpdate {
        let Ok(mut state) = lock_state(&self.state) else {
            return AttemptUpdate {
                records: None,
                write_error: Some(AuditError::new(
                    AuditErrorKind::Locked,
                    "the local audit attempt is unavailable".to_string(),
                )),
                rotation_error: None,
            };
        };
        if state.finished {
            return AttemptUpdate::default();
        }
        state.finished = true;
        if let Some(current) = state.current_part.take() {
            return self.record_locked(&mut state, current, outcome, code);
        }
        // No part started: this is a refusal before sending (or a transport that stopped before
        // its first part). One zero-count record documents the attempt without inventing pages.
        if state.started_any_part || state.refusal_recorded {
            return AttemptUpdate::default();
        }
        state.refusal_recorded = true;
        let record = AuditRecord {
            at: self.started_at,
            action: self.action,
            host: self.host.clone(),
            model: self.model.clone(),
            characters: 0,
            pages: Vec::new(),
            image: None,
            outcome,
            code,
            duration_ms: self.elapsed_ms(),
        };
        self.trail.append_for_attempt(record)
    }

    fn record_locked(
        &self,
        state: &mut AttemptState,
        index: u32,
        outcome: AuditOutcome,
        code: Option<AuditCode>,
    ) -> AttemptUpdate {
        if state.recorded_parts.contains(&index) {
            return AttemptUpdate::default();
        }
        let Some(part) = self.parts.iter().find(|part| part.index == index) else {
            return AttemptUpdate::default();
        };
        state.recorded_parts.insert(index);
        let pages: Vec<i64> = part
            .pages
            .iter()
            .copied()
            .collect::<BTreeSet<i64>>()
            .into_iter()
            .collect();
        let record = AuditRecord {
            at: self.started_at,
            action: self.action,
            host: self.host.clone(),
            model: self.model.clone(),
            characters: part.characters,
            pages,
            image: part.image,
            outcome,
            code,
            duration_ms: self.elapsed_ms(),
        };
        self.trail.append_for_attempt(record)
    }

    /// The whole interval this attempt has been open, in milliseconds.
    fn elapsed_ms(&self) -> i64 {
        let elapsed = self.started.elapsed().as_secs_f64() * 1000.0;
        if !elapsed.is_finite() || elapsed <= 0.0 {
            return 0;
        }
        if elapsed >= i64::MAX as f64 {
            return i64::MAX;
        }
        elapsed.round() as i64
    }
}

fn elapsed_since(started_at: SystemTime) -> i64 {
    // A wall clock that moved backwards before the attempt started is a zero interval, exactly
    // like the previous `max(0, …)` duration.
    let elapsed = SystemTime::now()
        .duration_since(started_at)
        .unwrap_or(Duration::ZERO)
        .as_secs_f64()
        * 1000.0;
    if !elapsed.is_finite() || elapsed <= 0.0 {
        return 0;
    }
    if elapsed >= i64::MAX as f64 {
        return i64::MAX;
    }
    elapsed.round() as i64
}

/// A pre-refactor rotation wrote the retained records newest-first. The reader reversed the file
/// on load, so such a file is detectable by comparing the first and last record's attempt start.
/// A canonical append-only file has its oldest record first (a long-running request that started
/// earlier but finished last is the rare exception; it does not lose a record, it only changes
/// the order of the one-time rewrite).
fn looks_reversed(lines: &[AuditLine]) -> bool {
    match (lines.first(), lines.last()) {
        (Some(first), Some(last)) if lines.len() > 1 => first.record.at > last.record.at,
        _ => false,
    }
}

fn create_parent(path: &Path) -> std::io::Result<()> {
    match path.parent() {
        Some(parent) if !parent.as_os_str().is_empty() => {
            // The trail is per-user metadata. On Unix the shell may place it below a cache
            // directory another local user can traverse, so create the directory private.
            #[cfg(unix)]
            {
                use std::os::unix::fs::DirBuilderExt;
                let mut builder = fs::DirBuilder::new();
                builder.recursive(true).mode(0o700).create(parent)
            }
            #[cfg(not(unix))]
            {
                fs::create_dir_all(parent)
            }
        }
        _ => Ok(()),
    }
}

/// Acquire the trail's state lock, mapping a poisoned lock to the caller's failure path. The
/// shared helper owns the "poisoning is an error" policy; the audit only needs to know that it
/// cannot trust the in-memory mirror.
fn lock_state<T>(mutex: &Mutex<T>) -> Result<std::sync::MutexGuard<'_, T>, ()> {
    lyra_reader_core::sync::lock(mutex).map_err(|_| ())
}

/// Append one line and return the file's new byte length.
///
/// A file that does not end in a newline (an interrupted earlier write) gets a separator first
/// so the new record is never glued to the partial line.
fn append_line(path: &Path, line: &[u8]) -> std::io::Result<u64> {
    create_parent(path)?;
    let mut options = OpenOptions::new();
    options.read(true).append(true).create(true);
    #[cfg(unix)]
    {
        use std::os::unix::fs::OpenOptionsExt;
        // A file created here is readable only by its owner, like the macOS application cache.
        options.mode(0o600);
    }
    let mut file = options.open(path)?;
    let length = file.metadata()?.len();
    let mut written = length;
    if length > 0 {
        file.seek(SeekFrom::Start(length - 1))?;
        let mut last = [0u8; 1];
        file.read_exact(&mut last)?;
        if last[0] != b'\n' {
            file.write_all(b"\n")?;
            written += 1;
        }
    }
    file.write_all(line)?;
    Ok(written + line.len() as u64)
}

fn write_atomic(path: &Path, bytes: &[u8]) -> std::io::Result<()> {
    create_parent(path)?;
    let parent = path.parent().unwrap_or_else(|| Path::new("."));
    let file_name = path
        .file_name()
        .map(|name| name.to_string_lossy().into_owned())
        .unwrap_or_else(|| FILE_NAME.to_string());
    let nanos = SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .unwrap_or(Duration::ZERO)
        .as_nanos();
    let temporary = parent.join(format!(".{file_name}.{}.{nanos}.tmp", std::process::id()));
    let result = (|| {
        let mut options = OpenOptions::new();
        options.write(true).create_new(true);
        #[cfg(unix)]
        {
            use std::os::unix::fs::OpenOptionsExt;
            options.mode(0o600);
        }
        let mut file = options.open(&temporary)?;
        file.write_all(bytes)?;
        file.sync_all()?;
        fs::rename(&temporary, path)
    })();
    if result.is_err() {
        // The write/rename error is the one returned; a scratch file left behind is harmless
        // and must not replace the real failure.
        let _ = fs::remove_file(&temporary);
    }
    result
}

/// The audit path under a shell-chosen directory.
pub fn path_in(directory: &Path) -> PathBuf {
    directory.join(FILE_NAME)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn record() -> AuditRecord {
        AuditRecord {
            at: UNIX_EPOCH + Duration::from_secs(1_767_323_045),
            action: AuditAction::Summarise,
            host: "api.openai.com".to_string(),
            model: "gpt-4o-mini".to_string(),
            characters: 1234,
            pages: vec![1, 2],
            image: Some(AuditImage {
                width_px: 640,
                height_px: 480,
            }),
            outcome: AuditOutcome::Sent,
            code: None,
            duration_ms: 1200,
        }
    }

    #[test]
    fn the_encoder_writes_the_exact_pre_refactor_swift_line() {
        let expected = include_bytes!("../tests/fixtures/audit/swift-line.jsonl");
        assert_eq!(encode_line(&record()).unwrap(), expected);
    }

    #[test]
    fn unicode_and_slash_encoding_matches_the_pre_refactor_encoder() {
        let record = AuditRecord {
            at: UNIX_EPOCH + Duration::from_secs(1_767_323_045),
            action: AuditAction::SelectionQuestion,
            host: "café.example".to_string(),
            model: "mock/é".to_string(),
            characters: 3,
            pages: vec![1],
            image: None,
            outcome: AuditOutcome::Failed,
            code: Some(AuditCode::ProtocolError),
            duration_ms: 7,
        };
        let expected = include_bytes!("../tests/fixtures/audit/swift-line-unicode.jsonl");
        assert_eq!(encode_line(&record).unwrap(), expected);
    }

    #[test]
    fn every_enum_spelling_round_trips_through_serde() {
        for (value, spelling) in [
            (AuditAction::Summarise, "summarise"),
            (AuditAction::SelectionQuestion, "selection_question"),
            (AuditAction::Translation, "translation"),
            (AuditAction::DocumentChat, "document_chat"),
            (AuditAction::RegionQuestion, "region_question"),
            (AuditAction::SummaryLayer, "summary_layer"),
        ] {
            let json = serde_json::to_string(&value).unwrap();
            assert_eq!(json, format!("\"{spelling}\""));
            assert_eq!(serde_json::from_str::<AuditAction>(&json).unwrap(), value);
        }
        for (value, spelling) in [
            (AuditOutcome::Sent, "sent"),
            (AuditOutcome::Refused, "refused"),
            (AuditOutcome::Failed, "failed"),
            (AuditOutcome::Cancelled, "cancelled"),
        ] {
            let json = serde_json::to_string(&value).unwrap();
            assert_eq!(json, format!("\"{spelling}\""));
            assert_eq!(serde_json::from_str::<AuditOutcome>(&json).unwrap(), value);
        }
        for (value, spelling) in [
            (AuditCode::NoEndpoint, "no_endpoint"),
            (AuditCode::NoApiKey, "no_api_key"),
            (AuditCode::SignedOut, "signed_out"),
            (AuditCode::ConnectionChanged, "connection_changed"),
            (AuditCode::KeychainUnavailable, "keychain_unavailable"),
            (AuditCode::VisionUnsupported, "vision_unsupported"),
            (AuditCode::EmptyContext, "empty_context"),
            (AuditCode::NothingRelevant, "nothing_relevant"),
            (AuditCode::InvalidSettings, "invalid_settings"),
            (AuditCode::NotConfigured, "not_configured"),
            (AuditCode::Unauthorized, "unauthorized"),
            (AuditCode::RateLimited, "rate_limited"),
            (AuditCode::HttpError, "http_error"),
            (AuditCode::Unreachable, "unreachable"),
            (AuditCode::Offline, "offline"),
            (AuditCode::LocalServer, "local_server"),
            (AuditCode::Timeout, "timeout"),
            (AuditCode::ProtocolError, "protocol_error"),
            (AuditCode::UnsupportedCapability, "unsupported_capability"),
            (AuditCode::ProviderError, "provider_error"),
            (AuditCode::Other, "other"),
        ] {
            let json = serde_json::to_string(&value).unwrap();
            assert_eq!(json, format!("\"{spelling}\""));
            assert_eq!(serde_json::from_str::<AuditCode>(&json).unwrap(), value);
        }
    }

    #[test]
    fn timestamps_use_the_swift_iso8601_surface() {
        let at = UNIX_EPOCH + Duration::from_secs(1_767_323_045);
        assert_eq!(format_timestamp(at), "2026-01-02T03:04:05Z");
        for accepted in [
            "2026-01-02T03:04:05Z",
            "2026-01-02T03:04:05z",
            "2026-01-02T03:04:05+00:00",
            "2026-01-02T03:04:05+0000",
            "2026-01-02T03:04:05-08:00",
        ] {
            assert!(
                parse_timestamp(accepted).is_some(),
                "{accepted} must parse like Swift's ISO8601DateFormatter"
            );
        }
        for rejected in [
            "2026-01-02T03:04:05.500Z",
            "2026-01-02 03:04:05Z",
            "2026-01-02T03:04:05",
            "1767323045",
        ] {
            assert!(
                parse_timestamp(rejected).is_none(),
                "{rejected} was not an accepted Swift date"
            );
        }
    }

    #[test]
    fn the_endpoint_host_matches_the_url_host_rule() {
        assert_eq!(
            endpoint_host("https://api.openai.com/v1/responses"),
            Some("api.openai.com")
        );
        assert_eq!(
            endpoint_host("http://127.0.0.1:11434/v1/chat/completions"),
            Some("127.0.0.1")
        );
        assert_eq!(endpoint_host("http://[::1]:8080/v1"), Some("::1"));
        assert_eq!(endpoint_host("http://user:pass@host:9/v1"), Some("host"));
        assert_eq!(endpoint_host("not a url"), None);
    }

    #[test]
    fn corrupt_and_unknown_lines_are_skipped_without_hiding_neighbours() {
        let mut bytes = include_bytes!("../tests/fixtures/audit/swift-append.jsonl").to_vec();
        bytes
            .extend_from_slice(b"{\"action\":\"future_action\",\"at\":\"2026-01-02T03:04:05Z\"}\n");
        bytes.extend_from_slice(b"\n");
        bytes.extend_from_slice(b"{\"action\":\"translation\",\"at\":\"truncated");
        let lines = parse_lines(&bytes);
        assert_eq!(lines.len(), 3);
        assert_eq!(lines[0].record.action, AuditAction::Summarise);
        assert_eq!(lines[2].record.action, AuditAction::SummaryLayer);
    }
}
