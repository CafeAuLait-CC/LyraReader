//! In-place translation paragraph blocks and translation targets.
//!
//! This is the Swift reference (`TranslationBlockDetector.blocks` and
//! `TranslationTargetResolver.targets`) moved to Rust without changing its answers. The rules are
//! deliberately kept, including the ones that look arbitrary:
//!
//! * a line is a selection line built by [`crate::SelectionLayout`], not a second line parser;
//!   its character range is the span from the first to the last stop that a box intersects;
//! * a block is a group of lines with the same 20 pt column, horizontal overlap and a vertical
//!   gap between `-0.5` and `median line height × 0.8`. A block's line rectangles keep their
//!   visual order (top-to-bottom, then left-to-right);
//! * whitespace at the ends of a block is trimmed but the characters in between are untouched,
//!   so the source text and its character range stay aligned with the page;
//! * the result is sorted by `min_y` (with the historical half-point tolerance) and then `min_x`;
//! * a selection made of whole blocks becomes one target per block, in block order; anything else
//!   is one free target over the selected line rectangles.
//!
//! There is **no page-size or target-count cap**: the shell's existing limits are selection and
//! prompt limits, not domain limits. An empty page, a blank selection or a selection outside the
//! page simply yields no block/target instead of an error.
//!
//! Character indices and ranges are **inclusive** on both ends (`start..=end`), matching the
//! Swift shell's `ClosedRange<Int>` and the FFI record's `start`/`end` fields.

use crate::TextPage;
use crate::selection::{SelectionLayout, is_swift_whitespace_or_newline};
use lyra_reader_core::Rect;

/// Largest vertical gap, as a multiple of the median line height, that still reads as one
/// paragraph. The value is shared with the historical Rust block builder (0.8).
pub const GAP_FACTOR: f64 = 0.8;

/// One paragraph-level translation block.
#[derive(Clone, Debug, PartialEq)]
pub struct TranslationBlock {
    pub page: u32,
    /// Inclusive character range into the page's text layer.
    pub range: (u32, u32),
    /// Union of the block's line rectangles.
    pub rect: Rect,
    /// Line rectangles in visual order.
    pub line_rects: Vec<Rect>,
    /// The exact text the provider would receive (trimmed only at the ends).
    pub source_text: String,
    /// Planned font size for the overlay, clamped to 7…18 pt.
    pub source_font_pt: f64,
}

/// One thing an explicit Translate command will translate.
#[derive(Clone, Debug, PartialEq)]
pub struct TranslationTarget {
    pub page: u32,
    /// Inclusive character range into the page's text layer.
    pub range: (u32, u32),
    pub rect: Rect,
    pub line_rects: Vec<Rect>,
    pub source_text: String,
    pub source_font_pt: f64,
    /// True when this target is a whole paragraph block; false for a free selection.
    pub is_block: bool,
}

/// The page's content characters: non-whitespace characters that carry a positive glyph box.
///
/// Whitespace here is the shell's `whitespacesAndNewlines`, which on macOS also contains
/// U+200B; Python's `str.isspace` and `char::is_whitespace` are deliberately not used.
fn content_indices(chars: &[crate::CharBox], range: (u32, u32)) -> Vec<u32> {
    let mut result = Vec::new();
    if chars.is_empty() {
        return result;
    }
    let upper = chars.len() as u32 - 1;
    let low = range.0;
    let high = range.1.min(upper);
    if low > high {
        return result;
    }
    for index in low..=high {
        let character = &chars[index as usize];
        if is_swift_whitespace_or_newline(character.unicode) {
            continue;
        }
        if !(character.rect.size.width > 0.0 && character.rect.size.height > 0.0) {
            continue;
        }
        result.push(index);
    }
    result
}

/// Port of `TranslationBlockDetector.trimmedRange`.
///
/// The range is clamped to the page first (so a selection that reaches past the end still
/// trims to the last real character), then whitespace/newline scalars at both ends are
/// skipped. The interior is not touched or normalised: the provider must receive the same
/// characters the page has. `None` means the clamped range is empty or all whitespace.
pub fn trimmed_range(chars: &[crate::CharBox], range: (u32, u32)) -> Option<(u32, u32)> {
    if chars.is_empty() {
        return None;
    }
    let upper_bound = chars.len() as u32 - 1;
    let low = range.0.min(upper_bound);
    let high = range.1.min(upper_bound);
    if low > high {
        return None;
    }
    let is_whitespace = |index: u32| {
        let scalar = chars[index as usize].unicode;
        char::from_u32(scalar).is_none_or(|c| is_swift_whitespace_or_newline(c as u32))
    };
    let mut lower = low;
    while lower <= high && is_whitespace(lower) {
        lower += 1;
    }
    if lower > high {
        return None;
    }
    let mut upper = high;
    while upper >= lower && is_whitespace(upper) {
        if upper == lower {
            return None;
        }
        upper -= 1;
    }
    if upper < lower {
        return None;
    }
    Some((lower, upper))
}

/// Port of `TextPage.string(in:)` for the translation source text: clamp, drop characters the
/// Swift model could not decode, and drop the excluded line-number gutter characters that
/// selection already ignores.
fn string_in_range(page: &TextPage, layout: &SelectionLayout, range: (u32, u32)) -> String {
    if page.chars.is_empty() {
        return String::new();
    }
    let upper = page.chars.len() as u32 - 1;
    if range.0 > range.1 || range.0 > upper {
        return String::new();
    }
    let high = range.1.min(upper);
    let mut text = String::new();
    for index in range.0..=high {
        if layout.excluded_indices().binary_search(&index).is_ok() {
            continue;
        }
        if let Some(character) = char::from_u32(page.chars[index as usize].unicode) {
            text.push(character);
        }
    }
    text
}

/// Lines of the page's selection model that have ink (`width` and `height` above 0.5 pt).
fn selection_lines(layout: &SelectionLayout) -> Vec<(Rect, (u32, u32))> {
    let mut lines = Vec::new();
    for line in layout.lines() {
        let rect = line.bounds;
        if !(rect.size.width > 0.5 && rect.size.height > 0.5) {
            continue;
        }
        let Some(range) = layout.character_range(rect) else {
            continue;
        };
        lines.push((rect, range));
    }
    lines
}

/// `Int((minX / 20).rounded())`: Swift rounds half away from zero before converting.
fn column(rect: Rect) -> i64 {
    (rect.min_x() / 20.0).round() as i64
}

/// Port of `TranslationBlockDetector.blocks(page:textPage:)`.
pub fn blocks(page: u32, text_page: &TextPage) -> Vec<TranslationBlock> {
    if text_page.chars.is_empty() {
        return Vec::new();
    }
    let layout = SelectionLayout::build(&text_page.chars);
    let mut lines = selection_lines(&layout);
    if lines.is_empty() {
        return Vec::new();
    }
    let mut heights: Vec<f64> = lines.iter().map(|(rect, _)| rect.size.height).collect();
    heights.sort_by(f64::total_cmp);
    let median_height = heights[heights.len() / 2];
    let max_gap = median_height * GAP_FACTOR;
    let median_font = median_height.clamp(7.0, 18.0);

    // Swift sorts with a half-point vertical tolerance and then a horizontal tie-break. Sorting
    // is stable here (Swift's is not specified for exact ties); the oracle has no exact-tie pair.
    lines.sort_by(|lhs, rhs| {
        if (lhs.0.min_y() - rhs.0.min_y()).abs() > 0.5 {
            lhs.0.min_y().total_cmp(&rhs.0.min_y())
        } else {
            lhs.0.min_x().total_cmp(&rhs.0.min_x())
        }
    });

    struct Group {
        rect: Rect,
        lines: Vec<(Rect, (u32, u32))>,
    }
    let mut groups: Vec<Group> = Vec::new();
    for line in lines {
        let mut target: Option<usize> = None;
        for (index, group) in groups.iter().enumerate() {
            let Some(previous) = group.lines.last().map(|line| line.0) else {
                continue;
            };
            let gap = line.0.min_y() - previous.max_y();
            let overlaps = line.0.min_x() < previous.max_x() && previous.min_x() < line.0.max_x();
            if gap >= -0.5 && gap <= max_gap && overlaps && column(previous) == column(line.0) {
                target = Some(index);
                break;
            }
        }
        if let Some(index) = target {
            groups[index].rect = groups[index].rect.union(line.0);
            groups[index].lines.push(line);
        } else {
            groups.push(Group {
                rect: line.0,
                lines: vec![line],
            });
        }
    }

    let mut blocks: Vec<TranslationBlock> = groups
        .into_iter()
        .filter_map(|group| {
            let lower = group.lines.iter().map(|line| line.1.0).min()?;
            let upper = group.lines.iter().map(|line| line.1.1).max()?;
            if lower > upper || upper as usize >= text_page.chars.len() {
                return None;
            }
            let trimmed = trimmed_range(&text_page.chars, (lower, upper))?;
            let source = string_in_range(text_page, &layout, trimmed);
            if source
                .trim_matches(|c: char| is_swift_whitespace_or_newline(c as u32))
                .is_empty()
            {
                return None;
            }
            Some(TranslationBlock {
                page,
                range: trimmed,
                rect: group.rect,
                line_rects: group.lines.iter().map(|line| line.0).collect(),
                source_text: source,
                source_font_pt: median_font,
            })
        })
        .collect();
    blocks.sort_by(|lhs, rhs| {
        if (lhs.rect.min_y() - rhs.rect.min_y()).abs() > 0.5 {
            lhs.rect.min_y().total_cmp(&rhs.rect.min_y())
        } else {
            lhs.rect.min_x().total_cmp(&rhs.rect.min_x())
        }
    });
    blocks
}

/// Port of `TranslationTargetResolver.targets(page:range:textPage:)`.
///
/// `range` is inclusive. A selection whose non-whitespace characters are exactly the union of
/// whole blocks becomes one target per block; anything else (part of a paragraph, a table row, a
/// line crossing a gutter) becomes one free target that keeps the selected line rectangles.
pub fn targets(page: u32, range: (u32, u32), text_page: &TextPage) -> Vec<TranslationTarget> {
    let Some(trimmed) = trimmed_range(&text_page.chars, range) else {
        return Vec::new();
    };
    let blocks = blocks(page, text_page);
    let selected = content_indices(&text_page.chars, trimmed);
    let mut covered: Vec<u32> = Vec::new();
    let mut whole: Vec<TranslationBlock> = Vec::new();
    for block in blocks {
        if trimmed.0 <= block.range.0 && block.range.1 <= trimmed.1 {
            let indices = content_indices(&text_page.chars, block.range);
            if indices.is_empty() || !indices.iter().all(|index| selected.contains(index)) {
                continue;
            }
            for index in indices {
                if !covered.contains(&index) {
                    covered.push(index);
                }
            }
            whole.push(block);
        }
    }
    let mut sorted_selected = selected.clone();
    sorted_selected.sort_unstable();
    covered.sort_unstable();
    if !whole.is_empty() && covered == sorted_selected {
        return whole
            .into_iter()
            .map(|block| TranslationTarget {
                page: block.page,
                range: block.range,
                rect: block.rect,
                line_rects: block.line_rects,
                source_text: block.source_text,
                source_font_pt: block.source_font_pt,
                is_block: true,
            })
            .collect();
    }

    let layout = SelectionLayout::build(&text_page.chars);
    let line_rects = layout.selection_rects(trimmed.0, trimmed.1);
    let Some(first) = line_rects.first().copied() else {
        return Vec::new();
    };
    let union = line_rects
        .iter()
        .skip(1)
        .fold(first, |union, rect| union.union(*rect));
    if !(union.size.width > 0.5 && union.size.height > 0.5) {
        return Vec::new();
    }
    let source = string_in_range(text_page, &layout, trimmed);
    if source
        .trim_matches(|c: char| is_swift_whitespace_or_newline(c as u32))
        .is_empty()
    {
        return Vec::new();
    }
    let mut heights: Vec<f64> = line_rects
        .iter()
        .map(|rect| rect.size.height)
        .filter(|height| *height > 0.0)
        .collect();
    heights.sort_by(f64::total_cmp);
    let font = if heights.is_empty() {
        10.0
    } else {
        heights[heights.len() / 2].clamp(7.0, 18.0)
    };
    vec![TranslationTarget {
        page,
        range: trimmed,
        rect: union,
        line_rects,
        source_text: source,
        source_font_pt: font,
        is_block: false,
    }]
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::{CharBox, TextPage};
    use lyra_reader_core::{PageIndex, Point};

    fn character(unicode: u32, x: f64, y: f64, width: f64, height: f64) -> CharBox {
        CharBox {
            rect: Rect::new(x, y, width, height),
            origin: Point::new(x, y),
            unicode,
            font_size: height,
            logical_order: 0,
        }
    }

    /// A page with two 10 pt lines at `y` and `y + 10`, each spelled from its text.
    fn page(lines: &[(&str, f64)], x: f64) -> TextPage {
        let mut chars = Vec::new();
        for (line, y) in lines {
            let mut cursor = x;
            for scalar in line.chars() {
                chars.push(character(scalar as u32, cursor, *y, 5.0, 10.0));
                cursor += 5.0;
            }
            chars.push(character(10, cursor, *y, 0.0, 0.0));
        }
        TextPage {
            page: PageIndex(0),
            chars,
            blocks: Vec::new(),
            text: String::new(),
            is_generated: false,
            has_unicode_map_error: false,
        }
    }

    #[test]
    fn gap_at_the_threshold_joins_and_past_it_splits() {
        // A 10 pt line height gives max_gap = 8. The next line starts at previous.max_y + gap.
        for (gap, expected_blocks) in [(8.0, 1), (8.01, 2)] {
            let first_y = 20.0;
            let second_y = first_y + 10.0 + gap;
            let text = page(&[("First line", first_y), ("Second line", second_y)], 60.0);
            assert_eq!(
                blocks(0, &text).len(),
                expected_blocks,
                "gap {gap} must produce {expected_blocks} block(s)"
            );
        }
    }

    #[test]
    fn a_negative_gap_within_half_a_point_joins_but_a_vertical_overlap_does_not() {
        // gap >= -0.5 is the Swift rule; -0.49 joins and -0.51 splits.
        for (gap, expected_blocks) in [(-0.49, 1), (-0.51, 2)] {
            let text = page(
                &[("First line", 20.0), ("Second line", 20.0 + 10.0 + gap)],
                60.0,
            );
            assert_eq!(blocks(0, &text).len(), expected_blocks, "gap {gap}");
        }
    }

    #[test]
    fn the_column_rule_keeps_columns_apart_even_on_shared_baselines() {
        // Content-stream order is one column after the other: the selection line builder joins
        // only vertically overlapping glyphs, so the right column's first line starts a new
        // line, and the block classifier then keeps the two columns apart by x.
        let mut chars = Vec::new();
        for (line_index, line_text) in ["Left column line", "left column two"].iter().enumerate() {
            for (index, scalar) in line_text.chars().enumerate() {
                chars.push(character(
                    scalar as u32,
                    60.0 + index as f64 * 5.0,
                    20.0 + line_index as f64 * 10.0,
                    5.0,
                    10.0,
                ));
            }
            chars.push(character(
                10,
                60.0 + line_text.chars().count() as f64 * 5.0,
                20.0 + line_index as f64 * 10.0,
                0.0,
                0.0,
            ));
        }
        for (line_index, line_text) in ["Right column line", "right column two"].iter().enumerate()
        {
            for (index, scalar) in line_text.chars().enumerate() {
                chars.push(character(
                    scalar as u32,
                    330.0 + index as f64 * 5.0,
                    20.0 + line_index as f64 * 10.0,
                    5.0,
                    10.0,
                ));
            }
            chars.push(character(
                10,
                330.0 + line_text.chars().count() as f64 * 5.0,
                20.0 + line_index as f64 * 10.0,
                0.0,
                0.0,
            ));
        }
        let text = TextPage {
            page: PageIndex(0),
            chars,
            blocks: Vec::new(),
            text: String::new(),
            is_generated: false,
            has_unicode_map_error: false,
        };
        let found = blocks(0, &text);
        assert_eq!(found.len(), 2, "columns must not merge: {found:?}");
        assert!(found[0].rect.min_x() < found[1].rect.min_x());
    }

    #[test]
    fn trimming_keeps_interior_spaces_and_removes_the_edges() {
        let text = page(&[("  word  ", 20.0)], 60.0);
        // Stop inside the word so the selection is not a whole block: this exercises the
        // free-selection trimming path, not only the block builder's line range.
        let targets = targets(0, (0, 4), &text);
        assert_eq!(targets.len(), 1);
        assert!(!targets[0].is_block);
        assert_eq!(targets[0].source_text, "wor");
        assert_eq!(
            targets[0].range,
            (2, 4),
            "inclusive range starts at the first non-space character"
        );
    }

    #[test]
    fn the_last_character_of_the_page_is_included_in_the_clamped_range() {
        let mut text = page(&[("tail", 20.0)], 60.0);
        // Drop the helper's trailing newline so the page ends on a letter.
        text.chars.pop();
        // A selection wholly past the page clamps to the page's last character, like Swift's
        // `ClosedRange.clamped(to:)`, and is not rejected.
        let targets = targets(0, (100, 200), &text);
        assert_eq!(targets.len(), 1);
        assert_eq!(targets[0].range, (3, 3));
        assert_eq!(targets[0].source_text, "l");
    }

    #[test]
    fn a_blank_selection_has_no_target_and_does_not_panic() {
        let text = page(&[("   ", 20.0)], 60.0);
        assert!(targets(0, (0, text.chars.len() as u32 - 1), &text).is_empty());
    }

    #[test]
    fn an_empty_page_has_no_blocks_or_targets() {
        let empty = TextPage {
            page: PageIndex(0),
            chars: Vec::new(),
            blocks: Vec::new(),
            text: String::new(),
            is_generated: false,
            has_unicode_map_error: false,
        };
        assert!(blocks(0, &empty).is_empty());
        assert!(targets(0, (0, 0), &empty).is_empty());
    }

    #[test]
    fn a_selection_beyond_the_page_is_clamped_not_rejected() {
        let text = page(&[("Clamped", 20.0)], 60.0);
        let targets = targets(0, (0, 10_000), &text);
        assert_eq!(targets.len(), 1);
        assert!(targets[0].range.1 < text.chars.len() as u32);
        assert!(!targets[0].source_text.is_empty());
    }
}
