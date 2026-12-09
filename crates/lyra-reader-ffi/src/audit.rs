//! UniFFI control plane for the shared AI audit trail.
//!
//! The record schema, validation, attempt accounting, append/rotation and corrupt-line policy
//! live in [`lyra_reader_ai::audit`]. This module only translates the typed values across the
//! boundary and lets the shell choose the directory: the macOS app passes its application-cache
//! audit directory, and the file name is the fixed `ai-requests.jsonl`.
//!
//! Nothing here accepts document text, a prompt, a question, an answer, a file path, image
//! bytes or a credential. [`AiAuditPlanRecord`] is the narrow projection of a previewed plan the
//! attempt needs: endpoint, host, model, and per-part character/page/pixel counts.

use std::fmt;
use std::path::Path;
use std::sync::Arc;
use std::time::SystemTime;

use lyra_reader_ai::audit as core;

/// The six reader-facing audit action kinds.
#[derive(Clone, Copy, Debug, PartialEq, Eq, uniffi::Enum)]
pub enum AiAuditActionRecord {
    Summarise,
    SelectionQuestion,
    Translation,
    DocumentChat,
    RegionQuestion,
    SummaryLayer,
}

impl From<AiAuditActionRecord> for core::AuditAction {
    fn from(action: AiAuditActionRecord) -> Self {
        match action {
            AiAuditActionRecord::Summarise => Self::Summarise,
            AiAuditActionRecord::SelectionQuestion => Self::SelectionQuestion,
            AiAuditActionRecord::Translation => Self::Translation,
            AiAuditActionRecord::DocumentChat => Self::DocumentChat,
            AiAuditActionRecord::RegionQuestion => Self::RegionQuestion,
            AiAuditActionRecord::SummaryLayer => Self::SummaryLayer,
        }
    }
}

impl From<core::AuditAction> for AiAuditActionRecord {
    fn from(action: core::AuditAction) -> Self {
        match action {
            core::AuditAction::Summarise => Self::Summarise,
            core::AuditAction::SelectionQuestion => Self::SelectionQuestion,
            core::AuditAction::Translation => Self::Translation,
            core::AuditAction::DocumentChat => Self::DocumentChat,
            core::AuditAction::RegionQuestion => Self::RegionQuestion,
            core::AuditAction::SummaryLayer => Self::SummaryLayer,
        }
    }
}

/// How one attempt ended.
#[derive(Clone, Copy, Debug, PartialEq, Eq, uniffi::Enum)]
pub enum AiAuditOutcomeRecord {
    Sent,
    Refused,
    Failed,
    Cancelled,
}

impl From<AiAuditOutcomeRecord> for core::AuditOutcome {
    fn from(outcome: AiAuditOutcomeRecord) -> Self {
        match outcome {
            AiAuditOutcomeRecord::Sent => Self::Sent,
            AiAuditOutcomeRecord::Refused => Self::Refused,
            AiAuditOutcomeRecord::Failed => Self::Failed,
            AiAuditOutcomeRecord::Cancelled => Self::Cancelled,
        }
    }
}

impl From<core::AuditOutcome> for AiAuditOutcomeRecord {
    fn from(outcome: core::AuditOutcome) -> Self {
        match outcome {
            core::AuditOutcome::Sent => Self::Sent,
            core::AuditOutcome::Refused => Self::Refused,
            core::AuditOutcome::Failed => Self::Failed,
            core::AuditOutcome::Cancelled => Self::Cancelled,
        }
    }
}

/// The stable, non-text failure and refusal categories.
#[derive(Clone, Copy, Debug, PartialEq, Eq, uniffi::Enum)]
pub enum AiAuditCodeRecord {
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

impl From<AiAuditCodeRecord> for core::AuditCode {
    fn from(code: AiAuditCodeRecord) -> Self {
        match code {
            AiAuditCodeRecord::NoEndpoint => Self::NoEndpoint,
            AiAuditCodeRecord::NoApiKey => Self::NoApiKey,
            AiAuditCodeRecord::SignedOut => Self::SignedOut,
            AiAuditCodeRecord::ConnectionChanged => Self::ConnectionChanged,
            AiAuditCodeRecord::KeychainUnavailable => Self::KeychainUnavailable,
            AiAuditCodeRecord::VisionUnsupported => Self::VisionUnsupported,
            AiAuditCodeRecord::EmptyContext => Self::EmptyContext,
            AiAuditCodeRecord::NothingRelevant => Self::NothingRelevant,
            AiAuditCodeRecord::InvalidSettings => Self::InvalidSettings,
            AiAuditCodeRecord::NotConfigured => Self::NotConfigured,
            AiAuditCodeRecord::Unauthorized => Self::Unauthorized,
            AiAuditCodeRecord::RateLimited => Self::RateLimited,
            AiAuditCodeRecord::HttpError => Self::HttpError,
            AiAuditCodeRecord::Unreachable => Self::Unreachable,
            AiAuditCodeRecord::Offline => Self::Offline,
            AiAuditCodeRecord::LocalServer => Self::LocalServer,
            AiAuditCodeRecord::Timeout => Self::Timeout,
            AiAuditCodeRecord::ProtocolError => Self::ProtocolError,
            AiAuditCodeRecord::UnsupportedCapability => Self::UnsupportedCapability,
            AiAuditCodeRecord::ProviderError => Self::ProviderError,
            AiAuditCodeRecord::Other => Self::Other,
        }
    }
}

impl From<core::AuditCode> for AiAuditCodeRecord {
    fn from(code: core::AuditCode) -> Self {
        match code {
            core::AuditCode::NoEndpoint => Self::NoEndpoint,
            core::AuditCode::NoApiKey => Self::NoApiKey,
            core::AuditCode::SignedOut => Self::SignedOut,
            core::AuditCode::ConnectionChanged => Self::ConnectionChanged,
            core::AuditCode::KeychainUnavailable => Self::KeychainUnavailable,
            core::AuditCode::VisionUnsupported => Self::VisionUnsupported,
            core::AuditCode::EmptyContext => Self::EmptyContext,
            core::AuditCode::NothingRelevant => Self::NothingRelevant,
            core::AuditCode::InvalidSettings => Self::InvalidSettings,
            core::AuditCode::NotConfigured => Self::NotConfigured,
            core::AuditCode::Unauthorized => Self::Unauthorized,
            core::AuditCode::RateLimited => Self::RateLimited,
            core::AuditCode::HttpError => Self::HttpError,
            core::AuditCode::Unreachable => Self::Unreachable,
            core::AuditCode::Offline => Self::Offline,
            core::AuditCode::LocalServer => Self::LocalServer,
            core::AuditCode::Timeout => Self::Timeout,
            core::AuditCode::ProtocolError => Self::ProtocolError,
            core::AuditCode::UnsupportedCapability => Self::UnsupportedCapability,
            core::AuditCode::ProviderError => Self::ProviderError,
            core::AuditCode::Other => Self::Other,
        }
    }
}

/// Pixel size of the picture the request carried. The bytes are never part of the record.
#[derive(Clone, Copy, Debug, PartialEq, Eq, uniffi::Record)]
pub struct AiAuditImageRecord {
    pub width_px: i64,
    pub height_px: i64,
}

/// One audit record, as the panel reads it. The shape has no field for document text, prompt
/// text, question or answer text, a file path, a document title, a provider message, image bytes
/// or a credential.
#[derive(Clone, Debug, PartialEq, Eq, uniffi::Record)]
pub struct AiAuditEntryRecord {
    pub at: SystemTime,
    pub action: AiAuditActionRecord,
    pub host: String,
    pub model: String,
    pub characters: i64,
    pub pages: Vec<i64>,
    pub image: Option<AiAuditImageRecord>,
    pub outcome: AiAuditOutcomeRecord,
    pub code: Option<AiAuditCodeRecord>,
    pub duration_ms: i64,
}

/// One part of a previewed plan, reduced to counts and page numbers. No prompt text and no image
/// bytes cross this record.
#[derive(Clone, Debug, PartialEq, Eq, uniffi::Record)]
pub struct AiAuditPlanPartRecord {
    pub index: u32,
    pub characters: i64,
    pub pages: Vec<i64>,
    pub image_width_px: Option<i64>,
    pub image_height_px: Option<i64>,
}

/// The narrow projection of a previewed plan that an audited attempt needs.
#[derive(Clone, Debug, uniffi::Record)]
pub struct AiAuditPlanRecord {
    /// The endpoint the transport will actually contact, used for the host.
    pub endpoint: String,
    /// The plan's own host, used only when the endpoint cannot be parsed.
    pub host: String,
    pub model: String,
    pub parts: Vec<AiAuditPlanPartRecord>,
}

/// The trail after an append. `rotation_error` means the record was written but a later rotation
/// failed; the shell keeps the records and shows the existing rotation sentence.
#[derive(Clone, Debug, uniffi::Record)]
pub struct AiAuditAppendRecord {
    pub records: Vec<AiAuditEntryRecord>,
    pub rotation_error: Option<String>,
}

/// What one attempt event did. `records` is `None` when the event appended nothing; a write
/// error leaves the previous records in place.
#[derive(Clone, Debug, uniffi::Record)]
pub struct AiAuditAttemptUpdateRecord {
    pub records: Option<Vec<AiAuditEntryRecord>>,
    pub write_error: Option<String>,
    pub rotation_error: Option<String>,
}

/// An audit-file failure the shell shows as `lastError`. The request itself is never failed
/// because this best-effort trail could not be written.
#[derive(Debug, uniffi::Error)]
pub enum AiAuditError {
    /// The record could not be written (or the in-memory state is unavailable).
    Write { message: String },
    /// The file could not be cleared.
    Clear { message: String },
}

impl AiAuditError {
    fn from_core(error: core::AuditError) -> Self {
        if error.kind == core::AuditErrorKind::Clear {
            Self::Clear {
                message: error.detail,
            }
        } else {
            Self::Write {
                message: error.detail,
            }
        }
    }
}

impl fmt::Display for AiAuditError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Self::Write { message } | Self::Clear { message } => f.write_str(message),
        }
    }
}

impl std::error::Error for AiAuditError {}

fn entry_record(record: core::AuditRecord) -> AiAuditEntryRecord {
    AiAuditEntryRecord {
        at: record.at,
        action: record.action.into(),
        host: record.host,
        model: record.model,
        characters: record.characters,
        pages: record.pages,
        image: record.image.map(|image| AiAuditImageRecord {
            width_px: image.width_px,
            height_px: image.height_px,
        }),
        outcome: record.outcome.into(),
        code: record.code.map(Into::into),
        duration_ms: record.duration_ms,
    }
}

fn core_record(record: AiAuditEntryRecord) -> core::AuditRecord {
    core::AuditRecord {
        at: record.at,
        action: record.action.into(),
        host: record.host,
        model: record.model,
        characters: record.characters,
        pages: record.pages,
        image: record.image.map(|image| core::AuditImage {
            width_px: image.width_px,
            height_px: image.height_px,
        }),
        outcome: record.outcome.into(),
        code: record.code.map(Into::into),
        duration_ms: record.duration_ms,
    }
}

fn attempt_update(update: core::AttemptUpdate) -> AiAuditAttemptUpdateRecord {
    AiAuditAttemptUpdateRecord {
        records: update
            .records
            .map(|records| records.into_iter().map(entry_record).collect()),
        write_error: update.write_error.map(|error| error.detail),
        rotation_error: update.rotation_error.map(|error| error.detail),
    }
}

/// The bounded, file-backed audit trail. The shell chooses the directory; the file name and the
/// schema are fixed here.
#[derive(uniffi::Object)]
pub struct LyraReaderAuditTrail {
    inner: Arc<core::AuditTrail>,
}

#[uniffi::export]
impl LyraReaderAuditTrail {
    /// Open the trail under `directory`. Reading happens immediately; a read failure behaves like
    /// an empty trail, exactly as the previous loader did.
    #[uniffi::constructor]
    pub fn new(directory: String, max_records: u32, max_bytes: u64) -> Arc<Self> {
        // The target is 64-bit macOS; the clamp is only a 32-bit safety bound.
        let max_bytes = usize::try_from(max_bytes).unwrap_or(usize::MAX);
        let path = core::path_in(Path::new(&directory));
        Arc::new(Self {
            inner: Arc::new(core::AuditTrail::new(path, max_records as usize, max_bytes)),
        })
    }

    /// `.../ai-requests.jsonl`. Read-only diagnostic/check surface.
    pub fn file_path(&self) -> String {
        self.inner.path().to_string_lossy().into_owned()
    }

    /// Re-read the file and apply the bounds. Returns the rotation error, when one occurred.
    pub fn reload(&self) -> Option<String> {
        self.inner.load().map(|error| error.detail)
    }

    /// Records newest first, which is how the panel lists recent requests.
    pub fn records(&self) -> Result<Vec<AiAuditEntryRecord>, AiAuditError> {
        self.inner
            .records()
            .map(|records| records.into_iter().map(entry_record).collect())
            .map_err(AiAuditError::from_core)
    }

    /// Append one finished record.
    pub fn append(&self, entry: AiAuditEntryRecord) -> Result<AiAuditAppendRecord, AiAuditError> {
        let outcome = self
            .inner
            .append(core_record(entry))
            .map_err(AiAuditError::from_core)?;
        Ok(AiAuditAppendRecord {
            records: outcome.records.into_iter().map(entry_record).collect(),
            rotation_error: outcome.rotation_error.map(|error| error.detail),
        })
    }

    /// Delete every record and truncate the file. The file stays in place.
    pub fn clear(&self) -> Result<(), AiAuditError> {
        self.inner.clear().map_err(AiAuditError::from_core)
    }

    /// Start timing one request attempt. The attempt is only written when a part starts or it
    /// finishes, so an abandoned preview never leaves a record.
    pub fn begin(
        &self,
        plan: AiAuditPlanRecord,
        action: AiAuditActionRecord,
    ) -> Arc<LyraReaderAuditAttempt> {
        let parts = plan
            .parts
            .into_iter()
            .map(|part| core::AttemptPart {
                index: part.index,
                characters: part.characters,
                pages: part.pages,
                image: match (part.image_width_px, part.image_height_px) {
                    (Some(width_px), Some(height_px)) => Some(core::AuditImage {
                        width_px,
                        height_px,
                    }),
                    _ => None,
                },
            })
            .collect();
        let attempt = self.inner.begin(
            core::AttemptPlan {
                endpoint: plan.endpoint,
                host: plan.host,
                model: plan.model,
                parts,
            },
            action.into(),
        );
        Arc::new(LyraReaderAuditAttempt {
            inner: Arc::new(attempt),
        })
    }

    /// Record an attempt refused before a plan could be built. A refusal always has zero
    /// characters and no pages: nothing left this Mac.
    pub fn refuse(
        &self,
        action: AiAuditActionRecord,
        host: String,
        model: String,
        code: AiAuditCodeRecord,
        started_at: SystemTime,
    ) -> AiAuditAttemptUpdateRecord {
        attempt_update(
            self.inner
                .refuse(action.into(), host, model, code.into(), started_at),
        )
    }
}

/// The in-flight half of one audited attempt. One record is written per part that starts; the
/// terminal event closes the current part with its real outcome.
#[derive(uniffi::Object)]
pub struct LyraReaderAuditAttempt {
    inner: Arc<core::Attempt>,
}

#[uniffi::export]
impl LyraReaderAuditAttempt {
    /// Observe that `index` started. A previous part is closed as sent.
    pub fn part_started(&self, index: u32) -> AiAuditAttemptUpdateRecord {
        attempt_update(self.inner.part_started(index))
    }

    /// Close the attempt with its terminal outcome. Idempotent.
    pub fn finish(
        &self,
        outcome: AiAuditOutcomeRecord,
        code: Option<AiAuditCodeRecord>,
    ) -> AiAuditAttemptUpdateRecord {
        attempt_update(self.inner.finish(outcome.into(), code.map(Into::into)))
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn scratch() -> tempfile::TempDir {
        tempfile::Builder::new()
            .prefix("lyra-reader-ffi-audit-")
            .tempdir()
            .expect("temporary audit directory")
    }

    fn record(characters: i64) -> AiAuditEntryRecord {
        AiAuditEntryRecord {
            at: SystemTime::UNIX_EPOCH + std::time::Duration::from_secs(1_767_323_045),
            action: AiAuditActionRecord::Summarise,
            host: "api.openai.com".to_string(),
            model: "mock-model".to_string(),
            characters,
            pages: vec![1],
            image: None,
            outcome: AiAuditOutcomeRecord::Sent,
            code: None,
            duration_ms: 3,
        }
    }

    #[test]
    fn ffi_round_trip_reads_back_the_same_typed_record() {
        let directory = scratch();
        let trail = LyraReaderAuditTrail::new(
            directory.path().to_string_lossy().into_owned(),
            500,
            256 * 1024,
        );
        let appended = trail.append(record(42)).expect("append");
        assert_eq!(appended.records.len(), 1);
        assert_eq!(appended.records[0].characters, 42);
        assert!(trail.file_path().ends_with("ai-requests.jsonl"));
        assert_eq!(trail.reload(), None, "the written file loads cleanly");
        let records = trail.records().expect("records");
        assert_eq!(records, vec![record(42)]);
        trail.clear().expect("clear");
        assert!(trail.records().expect("records").is_empty());
        assert!(std::fs::read(trail.file_path()).expect("file").is_empty());
    }

    #[test]
    fn the_ffi_attempt_reports_the_same_part_accounting_as_the_core() {
        let directory = scratch();
        let trail = LyraReaderAuditTrail::new(
            directory.path().to_string_lossy().into_owned(),
            500,
            256 * 1024,
        );
        let attempt = trail.begin(
            AiAuditPlanRecord {
                endpoint: "https://api.openai.com/v1/chat/completions".to_string(),
                host: "stale-plan-host".to_string(),
                model: "mock-model".to_string(),
                parts: vec![
                    AiAuditPlanPartRecord {
                        index: 0,
                        characters: 200,
                        pages: vec![2, 1],
                        image_width_px: Some(1),
                        image_height_px: Some(1),
                    },
                    AiAuditPlanPartRecord {
                        index: 1,
                        characters: 50,
                        pages: vec![3],
                        image_width_px: None,
                        image_height_px: None,
                    },
                ],
            },
            AiAuditActionRecord::SummaryLayer,
        );
        assert!(attempt.part_started(0).records.is_none());
        let first = attempt.part_started(1).records.expect("first part");
        assert_eq!(first.len(), 1);
        assert_eq!(first[0].characters, 200);
        assert_eq!(
            first[0].pages,
            vec![1, 2],
            "pages are de-duplicated and sorted"
        );
        assert_eq!(
            first[0].image,
            Some(AiAuditImageRecord {
                width_px: 1,
                height_px: 1
            })
        );
        assert_eq!(first[0].host, "api.openai.com", "the endpoint host wins");
        let finished = attempt
            .finish(AiAuditOutcomeRecord::Sent, None)
            .records
            .expect("second part");
        assert_eq!(finished.len(), 2);
        assert_eq!(finished[0].pages, vec![3]);
    }

    #[test]
    fn the_ffi_refusal_is_a_zero_count_record_with_the_fixed_code() {
        let directory = scratch();
        let trail = LyraReaderAuditTrail::new(
            directory.path().to_string_lossy().into_owned(),
            500,
            256 * 1024,
        );
        let update = trail.refuse(
            AiAuditActionRecord::DocumentChat,
            "api.openai.com".to_string(),
            "mock-model".to_string(),
            AiAuditCodeRecord::NoApiKey,
            SystemTime::now(),
        );
        let records = update.records.expect("refusal record");
        assert_eq!(records[0].characters, 0);
        assert_eq!(records[0].pages, Vec::<i64>::new());
        assert_eq!(records[0].outcome, AiAuditOutcomeRecord::Refused);
        assert_eq!(records[0].code, Some(AiAuditCodeRecord::NoApiKey));
    }
}
