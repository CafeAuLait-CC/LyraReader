//! Typed translation geometry over the shared `lyra-reader-text` block/target rules.
//!
//! The Linux desktop FFI keeps its cache-only document methods and value adapters; the
//! paragraph and target rules themselves come from `lyra_reader_text` (master), not from a
//! second implementation in this crate. Rectangles cross the boundary as the shared
//! [`TextRectRecord`] the rest of master's text domain uses.
pub use crate::api::TranslationTargetRecord;
use crate::api::{
    AiSourceRectRecord, ErrorSeverity, LyraReaderDocument, LyraReaderFfiError, TextChar,
    TextRectRecord,
};
use lyra_reader_core::{PageIndex, Point, Rect};
use lyra_reader_text::{CharBox, TextPage, TranslationBlock, TranslationTarget};

fn rect(r: Rect) -> TextRectRecord {
    TextRectRecord {
        x_pt: r.min_x(),
        y_pt: r.min_y(),
        width_pt: r.size.width,
        height_pt: r.size.height,
    }
}

fn record(target: TranslationTarget) -> TranslationTargetRecord {
    TranslationTargetRecord {
        page: target.page,
        start: target.range.0,
        end: target.range.1,
        rect: rect(target.rect),
        line_rects: target.line_rects.into_iter().map(rect).collect(),
        source_text: target.source_text,
        source_font_pt: target.source_font_pt,
        is_block: target.is_block,
    }
}

fn block_record(block: TranslationBlock) -> TranslationTargetRecord {
    TranslationTargetRecord {
        page: block.page,
        start: block.range.0,
        end: block.range.1,
        rect: rect(block.rect),
        line_rects: block.line_rects.into_iter().map(rect).collect(),
        source_text: block.source_text,
        source_font_pt: block.source_font_pt,
        is_block: true,
    }
}

fn invalid(message: String) -> LyraReaderFfiError {
    LyraReaderFfiError::InvalidArgument {
        message,
        severity: ErrorSeverity::Recoverable,
    }
}

#[uniffi::export]
impl LyraReaderDocument {
    /// Cache-only paragraph inspection, also used to validate restored overlay geometry.
    ///
    /// The shared block rule runs on the prepared page's text layer; the page is only
    /// extracted if the selection cache says it is already loaded, preserving the
    /// "not prepared" answer for callers.
    pub fn text_translation_blocks(
        &self,
        page: u32,
    ) -> Result<Option<Vec<TranslationTargetRecord>>, LyraReaderFfiError> {
        if self.prepared_selection_text_page(page)?.is_none() {
            return Ok(None);
        }
        let text = self.extract_text_page(page)?;
        Ok(Some(
            lyra_reader_text::translation_blocks(page, &text)
                .into_iter()
                .map(block_record)
                .collect(),
        ))
    }

    /// Cache-only target resolution; callers prepare text asynchronously on an explicit action.
    pub fn text_translation_targets(
        &self,
        page: u32,
        start: u32,
        end: u32,
    ) -> Result<Option<Vec<TranslationTargetRecord>>, LyraReaderFfiError> {
        if self.prepared_selection_text_page(page)?.is_none() {
            return Ok(None);
        }
        let text = self.extract_text_page(page)?;
        Ok(Some(
            lyra_reader_text::translation_targets(page, (start, end), &text)
                .into_iter()
                .map(record)
                .collect(),
        ))
    }
}

fn selection_page(page: u32, chars: Vec<TextChar>) -> Result<TextPage, LyraReaderFfiError> {
    if chars.len() > 1 << 20 {
        return Err(invalid(
            "This page has too many translation characters.".into(),
        ));
    }
    let chars = chars
        .into_iter()
        .map(|c| CharBox {
            rect: Rect::new(c.x_pt, c.y_pt, c.width_pt, c.height_pt),
            origin: Point::new(c.x_pt, c.y_pt),
            unicode: c.unicode,
            font_size: c.height_pt,
            logical_order: 0,
        })
        .collect();
    Ok(TextPage {
        page: PageIndex(page),
        chars,
        blocks: Vec::new(),
        text: String::new(),
        is_generated: false,
        has_unicode_map_error: false,
    })
}

#[uniffi::export]
pub fn translation_blocks_for_text(
    page: u32,
    chars: Vec<TextChar>,
) -> Result<Vec<TranslationTargetRecord>, LyraReaderFfiError> {
    let text = selection_page(page, chars)?;
    Ok(lyra_reader_text::translation_blocks(page, &text)
        .into_iter()
        .map(block_record)
        .collect())
}

/// Value-only adapter for synthetic text pages and platform-independent reference checks.
/// Production document callers use the cached method to avoid copying a page over the bridge.
#[uniffi::export]
pub fn translation_targets_for_text(
    page: u32,
    chars: Vec<TextChar>,
    start: u32,
    end: u32,
) -> Result<Vec<TranslationTargetRecord>, LyraReaderFfiError> {
    let text = selection_page(page, chars)?;
    Ok(
        lyra_reader_text::translation_targets(page, (start, end), &text)
            .into_iter()
            .map(record)
            .collect(),
    )
}

/// Stable legacy identity shared by native hosts. No file access or network activity.
#[uniffi::export]
pub fn inplace_translation_cache_key(
    source: String,
    page: u32,
    rect: AiSourceRectRecord,
    language: String,
    model: String,
    version: String,
) -> Result<String, LyraReaderFfiError> {
    lyra_reader_ai::translation::cache_key(
        &source,
        page,
        Rect::new(rect.x_pt, rect.y_pt, rect.width_pt, rect.height_pt),
        &language,
        &model,
        &version,
    )
    .map_err(invalid)
}
#[uniffi::export]
pub fn inplace_translation_prompt_version() -> String {
    lyra_reader_ai::translation::PROMPT_VERSION.into()
}
