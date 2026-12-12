//! Typed immutable adapter for the shared summary codec. The host commits a candidate only
//! after safe publication, so failed I/O cannot advance the cache's in-memory revision.
use crate::api::{ErrorSeverity, LyraReaderFfiError};
use lyra_reader_ai::summary_cache::{Cache, Entry};
use std::sync::Arc;

#[derive(Clone, uniffi::Record)]
pub struct AiSummaryCacheRecord {
    pub layer: String,
    pub unit: String,
    pub model: String,
    pub language: String,
    pub text_hash: String,
    pub title: String,
    pub page_start: u32,
    pub page_end: u32,
    pub summary: String,
    pub saved_at: f64,
    pub source_pages: Option<Vec<u32>>,
    pub source_sha256: Option<String>,
}

#[derive(Clone, uniffi::Record)]
pub struct AiSummaryCacheMatch {
    pub record: AiSummaryCacheRecord,
    pub exact: bool,
}

impl From<Entry> for AiSummaryCacheRecord {
    fn from(e: Entry) -> Self {
        Self {
            layer: e.layer,
            unit: e.unit,
            model: e.model,
            language: e.language,
            text_hash: e.text_hash,
            title: e.title,
            page_start: e.page_start,
            page_end: e.page_end,
            summary: e.summary,
            saved_at: e.saved_at,
            source_pages: e.source_pages,
            source_sha256: e.source_sha256,
        }
    }
}
impl From<AiSummaryCacheRecord> for Entry {
    fn from(e: AiSummaryCacheRecord) -> Self {
        Self {
            layer: e.layer,
            unit: e.unit,
            model: e.model,
            language: e.language,
            text_hash: e.text_hash,
            title: e.title,
            page_start: e.page_start,
            page_end: e.page_end,
            summary: e.summary,
            saved_at: e.saved_at,
            source_pages: e.source_pages,
            source_sha256: e.source_sha256,
        }
    }
}

#[derive(uniffi::Object)]
pub struct LyraSummaryCacheCodec {
    cache: Cache,
}

#[uniffi::export]
impl LyraSummaryCacheCodec {
    #[uniffi::constructor]
    pub fn new(bytes: Option<Vec<u8>>) -> Result<Arc<Self>, LyraReaderFfiError> {
        Ok(Arc::new(Self {
            cache: match bytes {
                Some(bytes) => Cache::decode(&bytes).map_err(error)?,
                None => Cache::default(),
            },
        }))
    }
    pub fn records(&self) -> Vec<AiSummaryCacheRecord> {
        self.cache.entries().cloned().map(Into::into).collect()
    }
    pub fn warning(&self) -> Option<String> {
        self.cache.warning.clone()
    }
    pub fn encoded(&self) -> Vec<u8> {
        self.cache.encode().to_vec()
    }
    pub fn find(
        &self,
        layer: String,
        unit: String,
        model: String,
        language: String,
        text_hash: String,
    ) -> Option<AiSummaryCacheMatch> {
        self.cache
            .find(&layer, &unit, &model, &language, &text_hash)
            .map(|(entry, exact)| AiSummaryCacheMatch {
                record: entry.clone().into(),
                exact,
            })
    }
    pub fn storing(&self, record: AiSummaryCacheRecord) -> Result<Arc<Self>, LyraReaderFfiError> {
        let mut cache = self.cache.clone();
        cache.put(record.into()).map_err(error)?;
        Ok(Arc::new(Self { cache }))
    }
}

#[uniffi::export]
pub fn ai_summary_cache_byte_limit() -> u64 {
    lyra_reader_ai::summary_cache::MAX_BYTES as u64
}

fn error(message: String) -> LyraReaderFfiError {
    LyraReaderFfiError::InvalidArgument {
        message,
        severity: ErrorSeverity::Recoverable,
    }
}
