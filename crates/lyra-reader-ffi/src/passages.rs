//! Immutable annotation context maps; platform tokenizers may supply their own sentence spans.
//!
//! The map, span and cluster rules are `lyra-reader-text`'s shared text-domain implementation
//! (master). This module only keeps the Linux desktop FFI's object/record surface, its
//! transport bounds and the conversion into typed records.
use crate::api::{
    AiSourceRectRecord, ErrorSeverity, LyraReaderDocument, LyraReaderFfiError, TextChar,
};
use lyra_reader_core::{Point, Rect};
use lyra_reader_text::{
    AnnotationTextMap, Utf16Range, annotation_clusters, annotation_sentence_containing,
    annotation_span_indices, annotation_span_overlapping, annotation_text_map,
    annotation_text_slice,
};
use std::sync::Arc;

/// Largest page text accepted by the Linux desktop bridge; the shared domain itself has no cap.
const MAX_CONTEXT_GLYPHS: usize = 65_536;
const MAX_REGIONS: usize = 512;
const MAX_SENTENCES: usize = 8192;
const MAX_CLUSTER_RANGES: usize = 4096;

/// Half-open UTF-16 offsets in readable passage text. PDF character ranges use separate APIs.
#[derive(Clone, Copy, Debug, PartialEq, Eq, uniffi::Record)]
#[cfg_attr(feature = "desktop-json", derive(serde::Serialize, serde::Deserialize))]
pub struct AnnotationContextSpanRecord {
    pub start: u32,
    pub end: u32,
}
impl From<Utf16Range> for AnnotationContextSpanRecord {
    fn from(r: Utf16Range) -> Self {
        Self {
            start: r.start,
            end: r.end,
        }
    }
}
impl From<AnnotationContextSpanRecord> for Utf16Range {
    fn from(r: AnnotationContextSpanRecord) -> Self {
        Utf16Range::new(r.start, r.end)
    }
}
fn invalid(message: String) -> LyraReaderFfiError {
    LyraReaderFfiError::InvalidArgument {
        message,
        severity: ErrorSeverity::Recoverable,
    }
}

fn text_map(chars: &[TextChar]) -> Result<AnnotationTextMap, LyraReaderFfiError> {
    if chars.len() > MAX_CONTEXT_GLYPHS {
        return Err(invalid(
            "This page has too much text for annotation context.".into(),
        ));
    }
    let chars = chars
        .iter()
        .map(|c| lyra_reader_text::CharBox {
            unicode: c.unicode,
            rect: Rect::new(c.x_pt, c.y_pt, c.width_pt, c.height_pt),
            origin: Point::new(c.x_pt, c.y_pt),
            font_size: c.height_pt,
            logical_order: 0,
        })
        .collect::<Vec<_>>();
    Ok(annotation_text_map(&chars))
}

#[derive(uniffi::Object)]
pub struct LyraReaderAnnotationTextMap {
    map: AnnotationTextMap,
    source_count: u32,
}

impl LyraReaderAnnotationTextMap {
    fn new(chars: &[TextChar]) -> Result<Self, LyraReaderFfiError> {
        let source_count = u32::try_from(chars.len())
            .map_err(|_| invalid("This page has too many characters.".into()))?;
        Ok(Self {
            map: text_map(chars)?,
            source_count,
        })
    }

    fn new_from_boxes(chars: &[lyra_reader_text::CharBox]) -> Result<Self, LyraReaderFfiError> {
        if chars.len() > MAX_CONTEXT_GLYPHS {
            return Err(invalid(
                "This page has too much text for annotation context.".into(),
            ));
        }
        let source_count = u32::try_from(chars.len())
            .map_err(|_| invalid("This page has too many characters.".into()))?;
        Ok(Self {
            map: annotation_text_map(chars),
            source_count,
        })
    }
}

#[uniffi::export]
impl LyraReaderAnnotationTextMap {
    pub fn source_character_count(&self) -> u32 {
        self.source_count
    }
    pub fn text(&self) -> String {
        self.map.text.clone()
    }
    /// Resolve a half-open source character range; `end` is exclusive, like the PDF cache.
    pub fn source_span(
        &self,
        start: u32,
        end: u32,
    ) -> Result<Option<AnnotationContextSpanRecord>, LyraReaderFfiError> {
        if start > end || end > self.source_count {
            return Err(invalid("The annotation source range is invalid.".into()));
        }
        if start == end {
            return Ok(None);
        }
        Ok(annotation_span_indices(&self.map, (start, end - 1)).map(Into::into))
    }
    /// Resolve a set of individual source character indices (not necessarily contiguous).
    pub fn indices_span(
        &self,
        indices: Vec<u32>,
    ) -> Result<Option<AnnotationContextSpanRecord>, LyraReaderFfiError> {
        if indices.len() > MAX_CONTEXT_GLYPHS {
            return Err(invalid(
                "The annotation has too many source character indices.".into(),
            ));
        }
        let mut first: Option<u32> = None;
        let mut last: Option<u32> = None;
        for index in indices {
            if let Some(character) = self
                .map
                .chars
                .binary_search_by_key(&index, |character| character.char_index)
                .ok()
                .map(|position| &self.map.chars[position])
            {
                first.get_or_insert(character.start);
                last = Some(character.end);
            }
        }
        Ok(match (first, last) {
            (Some(start), Some(end)) => Some(AnnotationContextSpanRecord { start, end }),
            _ => None,
        })
    }
    pub fn regions_span(
        &self,
        regions: Vec<AiSourceRectRecord>,
    ) -> Result<Option<AnnotationContextSpanRecord>, LyraReaderFfiError> {
        if regions.len() > MAX_REGIONS
            || self
                .map
                .chars
                .len()
                .checked_mul(regions.len())
                .is_none_or(|n| n > 4 << 20)
        {
            return Err(invalid(
                "Annotation regions exceed the context work budget.".into(),
            ));
        }
        let rects = regions
            .into_iter()
            .map(|r| Rect::new(r.x_pt, r.y_pt, r.width_pt, r.height_pt))
            .collect::<Vec<_>>();
        if rects.iter().any(|r| {
            ![
                r.min_x(),
                r.min_y(),
                r.max_x(),
                r.max_y(),
                r.size.width,
                r.size.height,
            ]
            .iter()
            .all(|v| v.is_finite())
                || r.size.width <= 0.0
                || r.size.height <= 0.0
        }) {
            return Err(invalid(
                "Annotation context contains an invalid region.".into(),
            ));
        }
        Ok(annotation_span_overlapping(&self.map, &rects).map(Into::into))
    }
    pub fn context_span(
        &self,
        mark: AnnotationContextSpanRecord,
        sentences: Option<Vec<AnnotationContextSpanRecord>>,
    ) -> Result<AnnotationContextSpanRecord, LyraReaderFfiError> {
        if sentences.as_ref().is_some_and(|s| s.len() > MAX_SENTENCES) {
            return Err(invalid(
                "The annotation has too many sentence boundaries.".into(),
            ));
        }
        let sentences = sentences.map(|s| s.into_iter().map(Utf16Range::from).collect::<Vec<_>>());
        if let Some(sentences) = &sentences {
            let mut previous = 0;
            for sentence in sentences {
                if sentence.start < previous || sentence.start >= sentence.end {
                    return Err(invalid(
                        "The annotation sentence boundaries are not ordered.".into(),
                    ));
                }
                previous = sentence.end;
            }
        }
        let mark = Utf16Range::from(mark);
        validate_span(&self.map.text, mark)?;
        Ok(annotation_sentence_containing(sentences.as_deref().unwrap_or(&[]), mark).into())
    }
    pub fn text_in_span(
        &self,
        span: AnnotationContextSpanRecord,
    ) -> Result<String, LyraReaderFfiError> {
        let span = Utf16Range::from(span);
        validate_span(&self.map.text, span)?;
        Ok(annotation_text_slice(&self.map.text, span))
    }
}

/// The shared slicing helper clamps; the Linux desktop bridge historically refused a range
/// that splits a surrogate pair or exceeds the text. Keep that typed refusal at this boundary.
fn validate_span(text: &str, range: Utf16Range) -> Result<(), LyraReaderFfiError> {
    let mut position = 0u32;
    for character in text.chars() {
        let next = position + character.len_utf16() as u32;
        if (range.start > position && range.start < next)
            || (range.end > position && range.end < next)
        {
            return Err(invalid(
                "The annotation context range splits a Unicode scalar or exceeds the text.".into(),
            ));
        }
        position = next;
    }
    if range.start > position || range.end > position || range.start > range.end {
        return Err(invalid(
            "The annotation context range splits a Unicode scalar or exceeds the text.".into(),
        ));
    }
    Ok(())
}

#[uniffi::export]
pub fn annotation_text_map_for_text(
    chars: Vec<TextChar>,
) -> Result<Arc<LyraReaderAnnotationTextMap>, LyraReaderFfiError> {
    Ok(Arc::new(LyraReaderAnnotationTextMap::new(&chars)?))
}

#[uniffi::export]
impl LyraReaderDocument {
    /// Explicit sidebar work, called on the host's worker queue. The selection cache
    /// intentionally retains no raw glyph geometry, so this does not inflate that cache.
    pub fn annotation_text_map(
        &self,
        page: u32,
    ) -> Result<Arc<LyraReaderAnnotationTextMap>, LyraReaderFfiError> {
        let page = self.extract_text_page(page)?;
        Ok(Arc::new(LyraReaderAnnotationTextMap::new_from_boxes(
            &page.chars,
        )?))
    }
}

#[derive(Clone, Debug, uniffi::Record)]
#[cfg_attr(feature = "desktop-json", derive(serde::Serialize, serde::Deserialize))]
pub struct AnnotationContextClusterRecord {
    pub span: AnnotationContextSpanRecord,
    pub indices: Vec<u32>,
}
#[uniffi::export]
pub fn annotation_context_clusters(
    ranges: Vec<AnnotationContextSpanRecord>,
) -> Result<Vec<AnnotationContextClusterRecord>, LyraReaderFfiError> {
    if ranges.len() > MAX_CLUSTER_RANGES || ranges.iter().any(|r| r.start >= r.end) {
        return Err(invalid(
            "The annotation context ranges are invalid or too numerous.".into(),
        ));
    }
    let marks = ranges.into_iter().map(Utf16Range::from).collect::<Vec<_>>();
    annotation_clusters(&marks, &[])
        .into_iter()
        .map(|cluster| {
            Ok(AnnotationContextClusterRecord {
                span: cluster.range.into(),
                indices: cluster
                    .marks
                    .into_iter()
                    .map(|index| {
                        u32::try_from(index)
                            .map_err(|_| invalid("The annotation cluster index is invalid.".into()))
                    })
                    .collect::<Result<Vec<_>, _>>()?,
            })
        })
        .collect()
}

#[cfg(test)]
mod tests {
    use super::*;

    fn character(unicode: u32, x: f64, y: f64, width: f64, height: f64) -> TextChar {
        TextChar {
            unicode,
            x_pt: x,
            y_pt: y,
            width_pt: width,
            height_pt: height,
        }
    }

    fn line(text: &str, y: f64) -> Vec<TextChar> {
        let mut chars = text
            .chars()
            .enumerate()
            .map(|(index, c)| character(c as u32, 10.0 + index as f64 * 6.0, y, 6.0, 10.0))
            .collect::<Vec<_>>();
        // PDF extraction reports the line break as a whitespace glyph; the shared map
        // joins wrapped lines from that character, not from geometry alone.
        chars.push(character(
            '\n' as u32,
            10.0 + text.len() as f64 * 6.0,
            y,
            6.0,
            10.0,
        ));
        chars
    }

    #[test]
    fn maps_join_wrapped_lines_and_resolve_source_ranges() {
        let mut chars = line("First line", 10.0);
        chars.extend(line("continues here.", 22.0));
        let map = LyraReaderAnnotationTextMap::new(&chars).unwrap();
        assert_eq!(map.text(), "First line continues here. ");
        assert_eq!(map.source_character_count(), 27);
        let span = map.source_span(0, 5).unwrap().unwrap();
        assert_eq!(span.start, 0);
        assert_eq!(map.text_in_span(span).unwrap(), "First");
        assert_eq!(map.source_span(5, 5).unwrap(), None);
    }

    #[test]
    fn clusters_merge_overlapping_ranges_and_keep_input_order() {
        let records = vec![
            AnnotationContextSpanRecord { start: 10, end: 20 },
            AnnotationContextSpanRecord { start: 0, end: 5 },
            AnnotationContextSpanRecord { start: 15, end: 25 },
        ];
        let clusters = annotation_context_clusters(records).unwrap();
        assert_eq!(clusters.len(), 2);
        assert_eq!(clusters[0].span.start, 0);
        assert_eq!(clusters[1].span.start, 10);
        assert_eq!(clusters[1].indices, vec![0, 2]);
    }
}
