//! Native cache adapter. Validation, migration and lossless reconciliation stay shared.
use crate::api::{ErrorSeverity, LyraReaderFfiError};
use lyra_reader_ai::region_history::{History, MAX_HISTORY_BYTES};
use std::sync::Arc;

#[derive(Clone, Debug, uniffi::Record)]
pub struct AiRegionHistorySnapshot {
    pub entries: Vec<Vec<u8>>,
    pub warnings: Vec<String>,
    pub foreign_count: u64,
    pub writes_blocked: bool,
}

/// Immutable revision. The host replaces it only after durable publication succeeds.
#[derive(uniffi::Object)]
pub struct LyraRegionHistory {
    history: History,
}

#[uniffi::export]
impl LyraRegionHistory {
    #[uniffi::constructor]
    pub fn new(bytes: Option<Vec<u8>>) -> Result<Arc<Self>, LyraReaderFfiError> {
        Ok(Arc::new(Self {
            history: match bytes {
                Some(bytes) => History::decode_recovering(&bytes).map_err(error)?,
                None => History::default(),
            },
        }))
    }
    /// New revisions must pass the strict reader even though loading old files can recover
    /// a read-only prefix. The host calls this before publishing a prepared candidate.
    #[uniffi::constructor]
    pub fn validated(bytes: Vec<u8>) -> Result<Arc<Self>, LyraReaderFfiError> {
        let history = History::decode(&bytes).map_err(error)?;
        if history.writes_blocked {
            return Err(error(
                "The prepared reading notes are damaged; original records were kept".into(),
            ));
        }
        Ok(Arc::new(Self { history }))
    }
    pub fn snapshot(
        &self,
        document_key: String,
    ) -> Result<AiRegionHistorySnapshot, LyraReaderFfiError> {
        let entries = self
            .history
            .migrated_entries(&document_key)
            .map_err(error)?;
        Ok(AiRegionHistorySnapshot {
            entries: entries
                .iter()
                .map(serde_json::to_vec)
                .collect::<Result<_, _>>()
                .map_err(|e| error(e.to_string()))?,
            warnings: self.history.warnings.clone(),
            foreign_count: self.history.foreign_count() as u64,
            writes_blocked: self.history.writes_blocked,
        })
    }
    /// Foundation's production Codable snapshot is a batch codec boundary, not an
    /// alternate schema. None means no edit: retain the entire original file verbatim.
    pub fn reconcile(
        &self,
        entries: Vec<u8>,
        document_key: String,
    ) -> Result<Option<Vec<u8>>, LyraReaderFfiError> {
        if entries.len() > MAX_HISTORY_BYTES {
            return Err(error(
                "Region history exceeds 64 MiB; original data was kept".into(),
            ));
        }
        let mut history = self.history.clone();
        if !history
            .reconcile_snapshot(&entries, &document_key)
            .map_err(error)?
        {
            return Ok(None);
        }
        Ok(Some(history.encode().map_err(error)?))
    }
    pub fn merge_recovery(
        &self,
        entries: Vec<u8>,
        document_key: String,
    ) -> Result<Vec<u8>, LyraReaderFfiError> {
        let mut history = self.history.clone();
        history
            .merge_recovery_snapshot(&entries, &document_key)
            .map_err(error)?;
        history.encode().map_err(error)
    }
}

#[uniffi::export]
pub fn ai_region_history_cache_limit() -> u64 {
    MAX_HISTORY_BYTES as u64
}

fn error(message: String) -> LyraReaderFfiError {
    LyraReaderFfiError::InvalidArgument {
        message,
        severity: ErrorSeverity::Recoverable,
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn recovered_loads_are_read_only_and_never_valid_publications() {
        let fixture =
            include_bytes!("../../../tests/fixtures/region-history/legacy-synthetic.json");
        let fixture = std::str::from_utf8(fixture).unwrap().trim();
        let bytes = format!("{},{{\"id\":", &fixture[..fixture.len() - 1]).into_bytes();
        let loaded = LyraRegionHistory::new(Some(bytes.clone())).unwrap();
        let snapshot = loaded.snapshot("host-key".into()).unwrap();
        assert_eq!(snapshot.entries.len(), 1);
        assert!(snapshot.writes_blocked);
        assert!(loaded.reconcile(b"[]".to_vec(), "host-key".into()).is_err());
        assert!(LyraRegionHistory::validated(bytes).is_err());
    }
}
