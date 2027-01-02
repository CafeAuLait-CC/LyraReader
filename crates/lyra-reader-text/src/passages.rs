//! Annotation passage geometry: the text map, span resolution and sentence clustering.
//!
//! `NLTokenizer` deliberately stays in the Swift shell (and in the Linux shell's own tokenizer):
//! sentence boundaries are platform language data, not page geometry. Rust owns the page-relative
//! half, which needs the exact PDF character boxes:
//!
//! 1. **map text** — the page's characters with whitespace collapsed to one space between words
//!    and wrapped lines joined. A vertical gap wider than
//!    `max(3, min(previous line height, this box height) × 0.7)`, or a box that ends above the
//!    previous line, inserts `\n\n`; the shell tokenizes each paragraph separately.
//! 2. **offsets** — PDF character index → UTF-16 range in the map text. UTF-16 because both
//!    `NSString`/`NSRange` and `AttributedString` index that way.
//! 3. **spans** — an annotation's page quads (or its character range) → the UTF-16 span from the
//!    first to the last matching character. A glyph counts when at least 35% of its area is
//!    inside a quad. Degenerate quads intersect nothing and are ignored, like the Swift
//!    reference; they never fail the annotation or the page.
//! 4. **clusters** — each span expands to every sentence it touches, entries sort by the
//!    expanded start, and overlapping entries merge. The caller keeps mark metadata (kind,
//!    colour, note, author, date).
//!
//! There is no page-wide glyph cap and no all-or-nothing failure: a degenerate or off-page quad
//! yields no span for that annotation while the rest of the page still resolves.

use crate::CharBox;
use lyra_reader_core::Rect;

/// One character that contributed to the map text, with its UTF-16 offsets and glyph box.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct AnnotationMapChar {
    /// Index into the page's `chars` array.
    pub char_index: u32,
    /// UTF-16 start offset in [`AnnotationTextMap::text`].
    pub start: u32,
    /// UTF-16 end offset (exclusive).
    pub end: u32,
    pub rect: Rect,
}

/// The map text and the character offsets that produced it.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct AnnotationTextMap {
    pub text: String,
    pub chars: Vec<AnnotationMapChar>,
}

/// Build the annotation sentence map's text and offsets from a page's character boxes.
///
/// This is a direct port of `AnnotationSentenceMap.init(_:)`; the tokenizer half stays in the
/// shell. Invalid scalars (surrogates, values above `U+10FFFF`) and U+0000 are skipped, exactly
/// like `Unicode.Scalar(character.unicode)` returning `nil`. Repeated manuscript gutter counters
/// are skipped too; they are layout chrome, not part of the annotated sentence. Their raw
/// character indices remain the keys used by span resolution.
pub fn text_map(chars: &[CharBox]) -> AnnotationTextMap {
    let excluded = crate::line_numbers::manuscript_line_number_indices(chars);
    text_map_excluding(chars, &excluded)
}

fn text_map_excluding(chars: &[CharBox], excluded: &[u32]) -> AnnotationTextMap {
    let mut text = String::new();
    let mut map_chars = Vec::new();
    let mut position: u32 = 0;
    let mut previous_was_space = true;
    let mut line_bounds: Option<Rect> = None;
    let mut previous_line: Option<Rect> = None;

    for (index, character) in chars.iter().enumerate() {
        if u32::try_from(index).is_ok_and(|index| excluded.binary_search(&index).is_ok()) {
            continue;
        }
        let Some(scalar) = char::from_u32(character.unicode) else {
            continue;
        };
        if scalar == '\0' {
            continue;
        }
        if scalar.is_whitespace() {
            if (scalar == '\n' || scalar == '\r')
                && let Some(bounds) = line_bounds.take()
            {
                previous_line = Some(bounds);
            }
            if !previous_was_space {
                let start = position;
                text.push(' ');
                position += 1;
                map_chars.push(AnnotationMapChar {
                    char_index: index as u32,
                    start,
                    end: position,
                    rect: character.rect,
                });
            }
            previous_was_space = true;
            continue;
        }
        let box_rect = character.rect;
        if let Some(previous) = previous_line
            && box_rect.size.height > 0.0
        {
            let threshold = 3.0_f64.max(previous.size.height.min(box_rect.size.height) * 0.7);
            if box_rect.min_y() - previous.max_y() > threshold
                || box_rect.max_y() < previous.min_y() - threshold
            {
                if let Some(trimmed) = text.strip_suffix(' ') {
                    text.truncate(trimmed.len());
                    position -= 1;
                }
                text.push_str("\n\n");
                position += 2;
            } else if box_rect.min_y() < previous.max_y() {
                line_bounds = Some(previous);
            }
        }
        previous_line = None;
        if box_rect.size.height > 0.0 {
            line_bounds = Some(match line_bounds {
                Some(bounds) => bounds.union(box_rect),
                None => box_rect,
            });
        }
        let start = position;
        text.push(scalar);
        position += scalar.len_utf16() as u32;
        map_chars.push(AnnotationMapChar {
            char_index: index as u32,
            start,
            end: position,
            rect: box_rect,
        });
        previous_was_space = false;
    }

    AnnotationTextMap {
        text,
        chars: map_chars,
    }
}

/// UTF-16 range into the map text; `start`/`end` are half-open.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Utf16Range {
    pub start: u32,
    pub end: u32,
}

impl Utf16Range {
    pub fn new(start: u32, end: u32) -> Self {
        Self { start, end }
    }

    pub fn is_empty(self) -> bool {
        self.start >= self.end
    }

    /// `Range.overlaps` for half-open ranges.
    pub fn overlaps(self, other: Self) -> bool {
        self.start < other.end && other.start < self.end
    }

    pub fn contains(self, other: Self) -> bool {
        self.start <= other.start && other.end <= self.end
    }
}

/// One span resolution request, in the shell's annotation order.
#[derive(Clone, Debug, PartialEq)]
pub struct AnnotationSpanRequest {
    /// Shell identity (for example `pdf-nm:title`), returned unchanged.
    pub id: String,
    /// File-owned or adopted quads in view space. When non-empty these take precedence over
    /// `range`, exactly like the Swift build path.
    pub quads: Vec<Rect>,
    /// Character-index fallback (inclusive), used for marks this reader created.
    pub range: (u32, u32),
}

/// One resolved span, in request order.
#[derive(Clone, Debug, PartialEq)]
pub struct AnnotationSpan {
    pub id: String,
    pub range: Option<Utf16Range>,
}

/// Resolve annotation quads (or the fallback character range) to UTF-16 spans.
///
/// A quad maps a glyph when at least 35% of the glyph's own area is inside it. Character boxes
/// with a zero/negative width or height are ignored; a degenerate quad simply matches nothing.
pub fn spans(map: &AnnotationTextMap, requests: &[AnnotationSpanRequest]) -> Vec<AnnotationSpan> {
    requests
        .iter()
        .map(|request| {
            let range = if !request.quads.is_empty() {
                span_overlapping(map, &request.quads)
            } else {
                span_indices(map, request.range)
            };
            AnnotationSpan {
                id: request.id.clone(),
                range,
            }
        })
        .collect()
}

fn intersects_with_coverage(rect: Rect, region: Rect) -> bool {
    if !(region.size.width > 0.0 && region.size.height > 0.0) {
        return false;
    }
    if !(rect.size.width > 0.0 && rect.size.height > 0.0) {
        return false;
    }
    let Some(overlap) = rect.intersection(region) else {
        return false;
    };
    overlap.size.width * overlap.size.height > rect.size.width * rect.size.height * 0.35
}

/// Resolve page quads to the span from the first to the last matching character.
///
/// The span is the whole interval between the first and last match, not the set of matches: a
/// quad that covers two columns therefore includes everything between them, matching Swift's
/// `first...last` range. `page_chars` is used only for the overlap test; whitespace glyphs have
/// no offset and cannot extend the span, so the map's own character list is sufficient.
pub fn span_overlapping(map: &AnnotationTextMap, regions: &[Rect]) -> Option<Utf16Range> {
    let mut first: Option<u32> = None;
    let mut last: Option<u32> = None;
    for character in &map.chars {
        if !regions
            .iter()
            .any(|region| intersects_with_coverage(character.rect, *region))
        {
            continue;
        }
        first.get_or_insert(character.start);
        last = Some(character.end);
    }
    match (first, last) {
        (Some(start), Some(end)) if start <= end => Some(Utf16Range::new(start, end)),
        _ => None,
    }
}

/// Resolve a page character-index range (inclusive) through the map's offsets.
pub fn span_indices(map: &AnnotationTextMap, range: (u32, u32)) -> Option<Utf16Range> {
    if range.0 > range.1 {
        return None;
    }
    let mut first: Option<u32> = None;
    let mut last: Option<u32> = None;
    let low = map
        .chars
        .partition_point(|character| character.char_index < range.0);
    for character in &map.chars[low..] {
        if character.char_index > range.1 {
            break;
        }
        first.get_or_insert(character.start);
        last = Some(character.end);
    }
    match (first, last) {
        (Some(start), Some(end)) if start <= end => Some(Utf16Range::new(start, end)),
        _ => None,
    }
}

/// Expand `mark` to every sentence range it touches.
///
/// `sentences` must be sorted by start (the tokenizer yields them in order). An empty or
/// unmatched mark stays as it is; a mark spanning two paragraphs covers both.
pub fn sentence_containing(sentences: &[Utf16Range], mark: Utf16Range) -> Utf16Range {
    let mut start = mark.start;
    let mut end = mark.end;
    for sentence in sentences {
        if sentence.overlaps(mark) {
            start = start.min(sentence.start);
            end = end.max(sentence.end);
        }
    }
    Utf16Range::new(start, end)
}

/// One merged passage cluster.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct PassageCluster {
    pub range: Utf16Range,
    /// Indices into the input `marks` slice, in sorted order.
    pub marks: Vec<usize>,
}

/// Expand, sort and merge mark spans into passage clusters.
///
/// Input order is the shell's (document annotations first, then its own marks). Entries sort by
/// the expanded range's start with a stable sort; equal starts keep input order. Two entries
/// merge when their expanded ranges overlap (adjacency does not merge). Marks are returned as
/// indices into the input slice so the caller keeps metadata and the original identity.
pub fn clusters(marks: &[Utf16Range], sentences: &[Utf16Range]) -> Vec<PassageCluster> {
    let mut entries: Vec<(Utf16Range, usize)> = marks
        .iter()
        .enumerate()
        .map(|(index, mark)| (sentence_containing(sentences, *mark), index))
        .collect();
    entries.sort_by_key(|entry| entry.0.start);
    let mut clusters: Vec<PassageCluster> = Vec::new();
    for (range, index) in entries {
        if let Some(last) = clusters.last_mut()
            && last.range.overlaps(range)
        {
            last.range = Utf16Range::new(
                last.range.start.min(range.start),
                last.range.end.max(range.end),
            );
            last.marks.push(index);
        } else {
            clusters.push(PassageCluster {
                range,
                marks: vec![index],
            });
        }
    }
    clusters
}

/// Slice `text` by UTF-16 offsets, the way `NSString.substring(with:)` does.
pub fn utf16_slice(text: &str, range: Utf16Range) -> String {
    if range.is_empty() {
        return String::new();
    }
    let mut result = String::new();
    let mut position = 0_u32;
    for character in text.chars() {
        let next = position + character.len_utf16() as u32;
        if next > range.start && position < range.end {
            result.push(character);
        }
        position = next;
        if position >= range.end {
            break;
        }
    }
    result
}

#[cfg(test)]
mod tests {
    use super::*;
    use lyra_reader_core::{Point, Rect};

    fn character(unicode: u32, x: f64, y: f64, width: f64, height: f64) -> CharBox {
        CharBox {
            rect: Rect::new(x, y, width, height),
            origin: Point::new(x, y),
            unicode,
            font_size: height,
            logical_order: 0,
        }
    }

    fn line(text: &str, x: f64, y: f64, width: f64, height: f64) -> Vec<CharBox> {
        let mut result = Vec::new();
        let mut cursor = x;
        for scalar in text.chars() {
            result.push(character(scalar as u32, cursor, y, width, height));
            cursor += width;
        }
        result.push(character(10, cursor, y, 0.0, 0.0));
        result
    }

    #[test]
    fn map_text_joins_wrapped_lines_and_marks_paragraph_gaps() {
        let mut chars = line("first line", 60.0, 20.0, 5.0, 10.0);
        chars.extend(line("second line", 60.0, 30.0, 5.0, 10.0));
        chars.extend(line("new paragraph", 60.0, 100.0, 5.0, 10.0));
        let map = text_map(&chars);
        assert_eq!(map.text, "first line second line\n\nnew paragraph ");
        let offsets: Vec<(u32, u32, u32)> = map
            .chars
            .iter()
            .map(|c| (c.char_index, c.start, c.end))
            .collect();
        assert_eq!(offsets[0], (0, 0, 1));
        assert_eq!(
            map.chars.last().unwrap().end,
            map.text.encode_utf16().count() as u32,
            "the final line break records the space it collapsed to"
        );
    }

    #[test]
    fn quad_coverage_uses_the_thirty_five_percent_rule() {
        let chars = line("abc", 60.0, 20.0, 4.0, 10.0);
        let map = text_map(&chars);
        // A box covering 34% of 'b' (1.36 of 4 pt) must not match.
        let below = Rect::new(64.0, 20.0, 1.36, 10.0);
        assert_eq!(span_overlapping(&map, &[below]), None);
        // 36% does match.
        let above = Rect::new(64.0, 20.0, 1.44, 10.0);
        assert_eq!(
            span_overlapping(&map, &[above]),
            Some(Utf16Range::new(1, 2))
        );
    }

    #[test]
    fn a_degenerate_quad_is_ignored_without_failing_the_span() {
        let chars = line("abc", 60.0, 20.0, 10.0, 10.0);
        let map = text_map(&chars);
        let degenerate = Rect::new(60.0, 20.0, 0.0, 10.0);
        assert_eq!(span_overlapping(&map, &[degenerate]), None);
        let real = Rect::new(60.0, 20.0, 10.0, 10.0);
        assert_eq!(span_overlapping(&map, &[real]), Some(Utf16Range::new(0, 1)));
    }

    #[test]
    fn sentence_expansion_and_clustering_merge_overlapping_marks() {
        let sentences = [
            Utf16Range::new(0, 10),
            Utf16Range::new(11, 25),
            Utf16Range::new(30, 40),
        ];
        // One mark inside sentence 2, one spanning sentence 2 and 3; they merge.
        let merged = clusters(
            &[Utf16Range::new(12, 14), Utf16Range::new(24, 31)],
            &sentences,
        );
        assert_eq!(merged.len(), 1);
        assert_eq!(merged[0].range, Utf16Range::new(11, 40));
        assert_eq!(merged[0].marks, vec![0, 1]);
        // A mark in the first sentence stays separate.
        let separate = clusters(
            &[Utf16Range::new(0, 1), Utf16Range::new(30, 31)],
            &sentences,
        );
        assert_eq!(separate.len(), 2);
    }

    #[test]
    fn utf16_slice_counts_surrogate_pairs_and_keeps_text_outside_the_map() {
        let text = "A🙂B";
        assert_eq!(utf16_slice(text, Utf16Range::new(0, 1)), "A");
        assert_eq!(utf16_slice(text, Utf16Range::new(1, 3)), "🙂");
        assert_eq!(utf16_slice(text, Utf16Range::new(3, 4)), "B");
    }

    #[test]
    fn text_map_omits_manuscript_gutter_counters_but_keeps_raw_char_indices() {
        for number_height in [7.0, 11.0] {
            let mut chars = Vec::new();
            for line in 0..10 {
                let y = 30.0 + f64::from(line) * 15.0;
                for (offset, digit) in format!("{:03}", line + 1).chars().enumerate() {
                    chars.push(character(
                        digit as u32,
                        15.0 + offset as f64 * 4.0,
                        y + 1.0,
                        4.0,
                        number_height,
                    ));
                }
                for (offset, scalar) in "Video generation has achieved substantial improvements"
                    .chars()
                    .enumerate()
                {
                    chars.push(character(
                        scalar as u32,
                        60.0 + offset as f64 * 5.0,
                        y,
                        5.0,
                        10.0,
                    ));
                }
                chars.push(character(10, 400.0, y, 0.0, 0.0));
            }
            let map = text_map(&chars);
            assert!(
                map.text
                    .starts_with("Video generation has achieved substantial improvements"),
                "the gutter must not leak into the sentence: {:?}",
                map.text
            );
            assert!(!map.text.contains("001") && !map.text.contains("010"));
            assert_eq!(
                map.chars.first().map(|character| character.char_index),
                Some(3)
            );
            let span = spans(
                &map,
                &[AnnotationSpanRequest {
                    id: "video".to_string(),
                    quads: Vec::new(),
                    range: (3, 7),
                }],
            );
            assert_eq!(span[0].range, Some(Utf16Range::new(0, 5)));
        }
    }
}
