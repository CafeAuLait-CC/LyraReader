//! Swift-parity text selection.
//!
//! The shell's interactive hit-testing and box→range logic lives in
//! `apps/macos/Sources/LyraReaderKit/Engine.swift` (`TextPage.characterIndex`,
//! `SelectionLine.build`, `TextPage.characterRange`). This module is a line-by-line port of
//! those rules, not a new algorithm: PDF glyph boxes describe ink, so an "exact containment"
//! hit-test answers a different question from the one the pointer path asks. The benchmark in
//! `docs/23-audit-todo.md` C1 measured the gap: on 2,500 frozen points the old containment scan
//! disagreed with Swift on 44.4% of closest indices, 31.4% of box ranges and 85.7% of
//! box→character sets. The port keeps Swift's answers, including the places where Swift is
//! arguably wrong:
//!
//! * a box that overlaps two columns selects the **whole span** between them (Swift's
//!   `first...last` range has no line/column awareness), and
//! * an isolated loose gutter box participates in the column and vertical-overlap rules.
//!
//! Those are deliberately reproduced for parity and recorded as future work rather than
//! "fixed", because changing them would change pointer and annotation behaviour.
//!
//! Recognized manuscript line-number gutters are now excluded from selection. Their original
//! indices and raw text remain intact; Rust supplies the same exclusions to Swift's fallback.
//! Recognition requires repeated consecutive small counters outside prose, leaving inline
//! numbers, equation labels, lists and same-size table values selectable.
//!
//! # Coordinate space
//!
//! Character boxes are **view space** (points, top-left origin, y grows downward), exactly the
//! values `LyraReaderDocument::text_page` returns. No transform is applied here.
//!
//! # What is line-aware
//!
//! [`SelectionTextPage::char_index_at`] is the line-aware path (Swift `TextPage.characterIndex`).
//! [`crate::TextPage::char_index_at`] remains the legacy exact-containment scan used by older
//! callers; it is deliberately **not** the interactive path.

use unicode_segmentation::UnicodeSegmentation;

use crate::{CharBox, CharIndex, TextPage};
use lyra_reader_core::{Point, Rect};

/// One hit-test stop inside a [`SelectionLine`].
///
/// A stop is normally one PDF glyph box. It can also be an **interpolated space** between two
/// glyphs: PDFium often gives whitespace a zero-size or unrelated box, and Swift invents a box
/// inside the gap so a drag through an inter-word space still resolves to the space character.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct SelectionStop {
    /// Index into the page's character array.
    pub index: u32,
    /// The box used for distance and intersection tests (view space).
    pub rect: Rect,
}

/// One visual line, with the stops that belong to it.
///
/// The line box is the union of its glyph boxes; interpolated spaces use the line's stable
/// height, matching Swift's `SelectionLine.bounds`.
#[derive(Clone, Debug, PartialEq)]
pub struct SelectionLine {
    pub bounds: Rect,
    pub stops: Vec<SelectionStop>,
}

/// An inclusive character range removed from a selection, for example a repeated running
/// header or a footer. Inclusive to match the canvas' character ranges; `start > end` is never
/// constructed by the selection code.
#[derive(Clone, Copy, Debug, PartialEq, Eq, PartialOrd, Ord, Hash)]
pub struct ExcludedRange {
    pub start: u32,
    pub end: u32,
}

/// The line decomposition Swift builds once per page (`SelectionLine.build`).
///
/// Building is intentionally separate from a page so the engine can build it once, keep it in
/// its byte-bounded cache, and answer every pointer event without repeating the scan.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct SelectionLayout {
    lines: Vec<SelectionLine>,
    excluded_indices: Vec<u32>,
}

impl SelectionLayout {
    /// Port of `SelectionLine.build(_:)` (`Engine.swift:381-417`).
    ///
    /// Order matters and is preserved exactly:
    /// 1. `\n`/`\r` end the current line and are not stops;
    /// 2. Swift's `CharacterSet.whitespaces` characters are not stops (a space with real ink
    ///    still joins the line, it is simply not a selectable stop);
    /// 3. non-positive boxes are skipped;
    /// 4. a glyph joins the current line when the vertical overlap is at least 35% of the
    ///    smaller of the two heights;
    /// 5. missing space boxes between the previous stop and this glyph are interpolated across
    ///    the horizontal gap before the line box is widened.
    pub fn build(chars: &[CharBox]) -> Self {
        let excluded_indices = crate::line_numbers::selection_exclusions(chars);
        let mut lines: Vec<SelectionLine> = Vec::new();
        let mut current: Option<SelectionLine> = None;

        for (index, character) in chars.iter().enumerate() {
            if u32::try_from(index).is_ok_and(|i| excluded_indices.binary_search(&i).is_ok()) {
                continue;
            }
            if character.unicode == 10 || character.unicode == 13 {
                if let Some(line) = current.take() {
                    lines.push(line);
                }
                continue;
            }
            // PDFium may give whitespace a zero box or an unrelated y coordinate.
            if is_swift_whitespace(character.unicode) {
                continue;
            }
            let rect = character.rect;
            if !(rect.size.width > 0.0 && rect.size.height > 0.0) {
                continue;
            }
            if let Some(mut line) = current.take() {
                let overlap =
                    line.bounds.max_y().min(rect.max_y()) - line.bounds.min_y().max(rect.min_y());
                if overlap >= line.bounds.size.height.min(rect.size.height) * 0.35 {
                    // Interpolate missing space boxes between neighbouring ink boxes.
                    if let Some(previous) = line.stops.last().copied() {
                        let previous_index = previous.index as usize;
                        if previous_index + 1 < index {
                            let gaps = &chars[previous_index + 1..index];
                            let width =
                                (rect.min_x() - previous.rect.max_x()).max(0.0) / gaps.len() as f64;
                            for (offset, gap) in gaps.iter().enumerate() {
                                if is_swift_whitespace(gap.unicode) {
                                    line.stops.push(SelectionStop {
                                        index: (previous_index + 1 + offset) as u32,
                                        rect: Rect::new(
                                            previous.rect.max_x() + offset as f64 * width,
                                            line.bounds.min_y(),
                                            width,
                                            line.bounds.size.height,
                                        ),
                                    });
                                }
                            }
                        }
                    }
                    line.bounds = line.bounds.union(rect);
                    line.stops.push(SelectionStop {
                        index: index as u32,
                        rect,
                    });
                    current = Some(line);
                    continue;
                }
                lines.push(line);
            }
            current = Some(SelectionLine {
                bounds: rect,
                stops: vec![SelectionStop {
                    index: index as u32,
                    rect,
                }],
            });
        }
        if let Some(line) = current {
            lines.push(line);
        }

        for line in &mut lines {
            line.stops.shrink_to_fit();
        }
        lines.shrink_to_fit();
        Self {
            lines,
            excluded_indices,
        }
    }

    pub fn lines(&self) -> &[SelectionLine] {
        &self.lines
    }

    /// Original PDF character indices of confidently recognized manuscript line numbers.
    pub fn excluded_indices(&self) -> &[u32] {
        &self.excluded_indices
    }

    pub fn is_empty(&self) -> bool {
        self.lines.is_empty()
    }

    /// Approximate heap size of this layout, used by the engine's byte-bounded cache.
    pub fn estimated_bytes(&self) -> usize {
        self.lines.capacity() * std::mem::size_of::<SelectionLine>()
            + self.excluded_indices.capacity() * std::mem::size_of::<u32>()
            + self
                .lines
                .iter()
                .map(|line| line.stops.capacity() * std::mem::size_of::<SelectionStop>())
                .sum::<usize>()
    }

    /// Port of `TextPage.characterIndex(at:extendingSelection:)` (`Engine.swift:316-374`).
    ///
    /// Returns `nil` in every case Swift returns `nil`:
    /// * there are no selection lines at all;
    /// * the chosen line is more than `max(1.5 × line height, 14 pt)` away vertically;
    /// * a drag (`extendingSelection`) outside the line has no usable upper/lower neighbour.
    ///
    /// `extendingSelection` also enables Swift's visual-neighbour rule: a drag into the gap
    /// between two lines resolves to the last stop of the upper line (or one before the first
    /// stop of the lower line) instead of failing.
    pub fn char_index_at(&self, point: Point, extending_selection: bool) -> Option<u32> {
        fn distance(value: f64, low: f64, high: f64) -> f64 {
            (low - value).max(value - high).max(0.0)
        }
        fn squared_distance(point: Point, rect: Rect) -> f64 {
            let dx = distance(point.x, rect.min_x(), rect.max_x());
            let dy = distance(point.y, rect.min_y(), rect.max_y());
            dx * dx + dy * dy
        }

        // Find the horizontal text column first. A loose box in a distant line-number gutter
        // may extend into the body's interline gap; its exact y hit must not beat the body only
        // a fraction of a point away.
        let mut column: Option<&SelectionLine> = None;
        for line in &self.lines {
            let better = match column {
                None => true,
                Some(current) => {
                    squared_distance(point, line.bounds) < squared_distance(point, current.bounds)
                }
            };
            if better {
                column = Some(line);
            }
        }
        let column = column?;

        // Lines that overlap the chosen column horizontally (strict overlap, as Swift's
        // `min(maxX) > max(minX)`).
        let column_lines: Vec<&SelectionLine> = self
            .lines
            .iter()
            .filter(|line| {
                line.bounds.max_x().min(column.bounds.max_x())
                    > line.bounds.min_x().max(column.bounds.min_x())
            })
            .collect();

        let mut line: Option<&SelectionLine> = None;
        for candidate in &column_lines {
            let better = match line {
                None => true,
                Some(current) => {
                    let ay = distance(point.y, candidate.bounds.min_y(), candidate.bounds.max_y());
                    let by = distance(point.y, current.bounds.min_y(), current.bounds.max_y());
                    if ay != by {
                        ay < by
                    } else {
                        let ax =
                            distance(point.x, candidate.bounds.min_x(), candidate.bounds.max_x());
                        let bx = distance(point.x, current.bounds.min_x(), current.bounds.max_x());
                        if ax != bx {
                            ax < bx
                        } else {
                            (candidate.bounds.center().y - point.y).abs()
                                < (current.bounds.center().y - point.y).abs()
                        }
                    }
                }
            };
            if better {
                line = Some(candidate);
            }
        }
        let line = line?;

        if extending_selection && (point.y < line.bounds.min_y() || point.y > line.bounds.max_y()) {
            // Use visual neighbors within the column, independent of the order in which the
            // PDF producer emitted its text objects. Ties keep the earlier line, like Swift's
            // `max(by:)`/`min(by:)` on an array.
            let mut upper: Option<&SelectionLine> = None;
            for candidate in &column_lines {
                if candidate.bounds.max_y() < point.y
                    && upper.is_none_or(|current| candidate.bounds.max_y() > current.bounds.max_y())
                {
                    upper = Some(candidate);
                }
            }
            let mut lower: Option<&SelectionLine> = None;
            for candidate in &column_lines {
                if candidate.bounds.min_y() > point.y
                    && lower.is_none_or(|current| candidate.bounds.min_y() < current.bounds.min_y())
                {
                    lower = Some(candidate);
                }
            }
            if let (Some(upper), Some(lower)) = (upper, lower) {
                let horizontal_overlap = upper.bounds.max_x().min(lower.bounds.max_x())
                    > upper.bounds.min_x().max(lower.bounds.min_x());
                if horizontal_overlap
                    && let (Some(last), Some(first)) = (upper.stops.last(), lower.stops.first())
                    && last.index < first.index
                {
                    return Some(last.index.max(first.index - 1));
                }
            }
        }

        if (line.bounds.center().y - point.y).abs() >= (line.bounds.size.height * 1.5).max(14.0) {
            return None;
        }

        // Nearest stop in x; ties keep the earlier stop and then the closer centre, exactly as
        // Swift's `min(by:)` comparator does.
        let mut best: Option<&SelectionStop> = None;
        for stop in &line.stops {
            let stop_distance = distance(point.x, stop.rect.min_x(), stop.rect.max_x());
            let better = match best {
                None => true,
                Some(current) => {
                    let current_distance =
                        distance(point.x, current.rect.min_x(), current.rect.max_x());
                    if stop_distance != current_distance {
                        stop_distance < current_distance
                    } else {
                        (stop.rect.center().x - point.x).abs()
                            < (current.rect.center().x - point.x).abs()
                    }
                }
            };
            if better {
                best = Some(stop);
            }
        }
        best.map(|stop| stop.index)
    }

    /// Port of `TextPage.characterRange(in:)` (`Engine.swift:4307-4325`).
    ///
    /// A stop counts when `CGRect.intersects` is true. The returned range is the **span from
    /// the first to the last matching stop**, not the set of matching characters: a box that
    /// overlaps two columns therefore returns everything between them, as Swift does. Callers
    /// that need the set can iterate the span (that is what the shell's highlight drawing does).
    pub fn character_range(&self, rect: Rect) -> Option<(u32, u32)> {
        let mut first: Option<u32> = None;
        let mut last: Option<u32> = None;
        for line in &self.lines {
            for stop in &line.stops {
                if intersects(stop.rect, rect) {
                    first.get_or_insert(stop.index);
                    last = Some(stop.index);
                }
            }
        }
        match (first, last) {
            (Some(first), Some(last)) if first <= last => Some((first, last)),
            _ => None,
        }
    }

    /// Port of `TextPage.selectionRects(in:)` (`Engine.swift`, extension at the end).
    ///
    /// One rectangle per contiguous run of stops inside the range, using the line's stable
    /// height for every stop (including interpolated spaces). A run ends when the horizontal gap
    /// exceeds `line height × 1.5`. The order is the layout's line order and then left-to-right,
    /// which is the order the translation overlay and the highlight geometry rely on.
    ///
    /// `start`/`end` are inclusive character indices. Stops outside the range are skipped; the
    /// range itself need not be clamped.
    pub fn selection_rects(&self, start: u32, end: u32) -> Vec<Rect> {
        self.selection_rects_excluding(start, end, &[])
    }

    /// [`Self::selection_rects`] with inclusive character ranges removed.
    ///
    /// Stops inside an excluded range are skipped exactly as if they were outside `start..=end`.
    /// The line's stable height and the 1.5 × line-height run-gap rule are unchanged, so a
    /// selection whose header line was excluded does not widen the line above or below it.
    pub fn selection_rects_excluding(
        &self,
        start: u32,
        end: u32,
        excluded: &[ExcludedRange],
    ) -> Vec<Rect> {
        let mut result = Vec::new();
        if start > end {
            return result;
        }
        for line in &self.lines {
            let mut run: Option<Rect> = None;
            for stop in &line.stops {
                if stop.index < start || stop.index > end {
                    continue;
                }
                if excluded
                    .iter()
                    .any(|range| stop.index >= range.start && stop.index <= range.end)
                {
                    continue;
                }
                let rect = Rect::new(
                    stop.rect.min_x(),
                    line.bounds.min_y(),
                    stop.rect.size.width,
                    line.bounds.size.height,
                );
                match run {
                    Some(current) => {
                        let gap =
                            (rect.min_x() - current.max_x()).max(current.min_x() - rect.max_x());
                        if gap <= line.bounds.size.height * 1.5 {
                            run = Some(current.union(rect));
                        } else {
                            result.push(current);
                            run = Some(rect);
                        }
                    }
                    None => run = Some(rect),
                }
            }
            if let Some(current) = run {
                result.push(current);
            }
        }
        result
    }
}

/// One page's text plus the line decomposition the Swift shell builds when it loads the page.
///
/// The engine caches this value per document; callers that only need the old per-character
/// containment API can keep using [`TextPage`]. It deliberately does **not** retain the source
/// [`TextPage`]: every selectable box already lives in the layout stops, and range→string needs
/// only the Unicode scalar per index. Keeping the 64-byte `CharBox` vector as well would limit
/// the engine cache to two large pages instead of five (see the C1 byte budget).
#[derive(Clone, Debug, PartialEq)]
pub struct SelectionTextPage {
    page: lyra_reader_core::PageIndex,
    /// Unicode scalar per character index, including whitespace and characters that are not
    /// layout stops. Invalid scalars are preserved so `string_in_range` can drop them exactly
    /// like Swift's `compactMap`.
    chars: Vec<u32>,
    layout: SelectionLayout,
}

impl SelectionTextPage {
    pub fn new(page: TextPage) -> Self {
        let layout = SelectionLayout::build(&page.chars);
        Self {
            page: page.page,
            chars: page
                .chars
                .iter()
                .map(|character| character.unicode)
                .collect(),
            layout,
        }
    }

    pub fn page(&self) -> lyra_reader_core::PageIndex {
        self.page
    }

    /// Character scalars (including whitespace) by index.
    pub fn chars(&self) -> &[u32] {
        &self.chars
    }

    pub fn layout(&self) -> &SelectionLayout {
        &self.layout
    }

    /// Non-whitespace ink runs in page view points. A PDF space can span a
    /// whole column gutter, so it must never contribute to the cursor bounds.
    pub fn pointer_runs(&self) -> Vec<(u32, u32, Rect)> {
        let mut runs = Vec::new();
        for line in self.layout.lines() {
            let mut run: Option<(u32, u32, Rect)> = None;
            for stop in &line.stops {
                let i = stop.index;
                if self
                    .chars
                    .get(i as usize)
                    .and_then(|&u| char::from_u32(u))
                    .is_none_or(char::is_whitespace)
                {
                    continue;
                }
                if let Some((_, last, bounds)) = &mut run {
                    let gap = (stop.rect.min_x() - bounds.max_x())
                        .max(bounds.min_x() - stop.rect.max_x());
                    if gap <= line.bounds.size.height * 0.75 {
                        *last = i;
                        *bounds = bounds.union(stop.rect);
                        continue;
                    }
                }
                runs.extend(run);
                run = Some((i, i, stop.rect));
            }
            runs.extend(run);
        }
        runs
    }

    /// Inclusive PDF scalar offsets. Unlike drag selection, double-clicks
    /// cannot snap across a margin. Unicode word offsets are UTF-8 bytes.
    pub fn word_at(&self, point: Point) -> Option<(u32, u32)> {
        use unicode_segmentation::UnicodeSegmentation;
        let i = self.layout.char_index_at(point, false)?;
        let (first, last, _) = self
            .pointer_runs()
            .into_iter()
            .find(|(start, end, rect)| (*start..=*end).contains(&i) && rect.contains(point))?;
        let excluded = self.layout.excluded_indices();
        let scalar = |index: u32| {
            if excluded.binary_search(&index).is_ok() {
                return None;
            }
            char::from_u32(*self.chars.get(index as usize)?)
        };
        if scalar(i)?.is_whitespace() {
            return None;
        }
        // Substitute one separator per invalid or omitted scalar. Dropping it
        // would shift every subsequent PDF index in this run.
        let text: String = (first..=last).map(|n| scalar(n).unwrap_or(' ')).collect();
        let (offset, _) = text.char_indices().nth((i - first) as usize)?;
        for (start, word) in text.unicode_word_indices() {
            if (start..start + word.len()).contains(&offset) {
                let lower =
                    first.checked_add(u32::try_from(text[..start].chars().count()).ok()?)?;
                return Some((
                    lower,
                    lower.checked_add(u32::try_from(word.chars().count()).ok()?.checked_sub(1)?)?,
                ));
            }
        }
        Some((i, i))
    }

    /// The line-aware hit test; see [`SelectionLayout::char_index_at`].
    pub fn char_index_at(&self, point: Point, extending_selection: bool) -> Option<CharIndex> {
        self.layout
            .char_index_at(point, extending_selection)
            .map(CharIndex)
    }

    /// The line-aware box→range; see [`SelectionLayout::character_range`].
    pub fn character_range(&self, rect: Rect) -> Option<(CharIndex, CharIndex)> {
        self.layout
            .character_range(rect)
            .map(|(first, last)| (CharIndex(first), CharIndex(last)))
    }

    /// Port of `TextPage.string(in:)` (`Engine.swift:4284-4312`).
    ///
    /// Clamps to the page's character range and drops Unicode scalars Swift's
    /// `Unicode.Scalar(_:)` rejects (surrogates and values above `U+10FFFF`). Swift traps when
    /// a range lies entirely beyond the page, a case no production caller reaches because they
    /// validate first; this returns an empty string there.
    pub fn string_in_range(&self, start: u32, end: u32) -> String {
        self.string_in_range_excluding(start, end, &[])
    }

    /// [`Self::string_in_range`] with additional inclusive character ranges removed.
    ///
    /// Used by document selections whose copied text must omit repeated running headers and
    /// footers. The original character indices stay untouched, so every other consumer (the
    /// canvas highlight, annotation ranges, the AI preview) addresses the same array.
    pub fn string_in_range_excluding(
        &self,
        start: u32,
        end: u32,
        excluded: &[ExcludedRange],
    ) -> String {
        let chars = &self.chars;
        if chars.is_empty() {
            return String::new();
        }
        let upper = chars.len() - 1;
        let low = start as usize;
        let high = (end as usize).min(upper);
        if low > high || low > upper {
            return String::new();
        }
        chars[low..=high]
            .iter()
            .enumerate()
            .filter(|(offset, _)| {
                !u32::try_from(low + offset)
                    .is_ok_and(|i| self.layout.excluded_indices.binary_search(&i).is_ok())
            })
            .filter(|(offset, _)| {
                let index = low + offset;
                !excluded
                    .iter()
                    .any(|range| index >= range.start as usize && index <= range.end as usize)
            })
            .filter_map(|(_, character)| char::from_u32(*character))
            .collect()
    }

    /// Approximate heap size used by the engine's cache budget.
    pub fn estimated_bytes(&self) -> usize {
        std::mem::size_of::<Self>()
            + self.chars.capacity() * std::mem::size_of::<u32>()
            + self.layout.estimated_bytes()
    }
}

/// Clipboard text is derived only after resolving the original character range. PDFium uses
/// U+0002 for a discretionary line-end hyphen; U+00AD is its Unicode equivalent. Join the word
/// and its wrap whitespace without changing ordinary hyphens, spaces or paragraph structure.
pub fn normalize_copied_text(text: &str) -> String {
    let mut output = String::with_capacity(text.len());
    let mut joining_word = false;
    for character in text.chars() {
        match character {
            '\u{2}' | '\u{ad}' => joining_word = true,
            c if joining_word && c.is_whitespace() => {}
            c => {
                output.push(c);
                joining_word = false;
            }
        }
    }
    output
}

/// Port of `Unicode.Scalar(c).map(CharacterSet.whitespaces.contains) == true`.
///
/// On macOS 26.3 `CharacterSet.whitespaces` is exactly these ranges (enumerated with a
/// throwaway probe): tab, the `Zs` separators, and `U+200B`. It deliberately excludes
/// `\n`, `\r`, vertical tab and form feed. The set is spelled out instead of using
/// `char::is_whitespace`, which is broader and would change line grouping.
pub fn is_swift_whitespace(unicode: u32) -> bool {
    matches!(
        unicode,
        0x0009 | 0x0020 | 0x00A0 | 0x1680 | 0x2000..=0x200B | 0x202F | 0x205F | 0x3000
    )
}

/// `CGRect.intersects`: strict overlap on both axes, but a zero-width or zero-height rectangle
/// still intersects when it lies *inside* the other one (verified against CoreGraphics; see
/// `SelectionLayout::character_range`).
pub(crate) fn intersects(a: Rect, b: Rect) -> bool {
    a.min_x() < b.max_x() && b.min_x() < a.max_x() && a.min_y() < b.max_y() && b.min_y() < a.max_y()
}

/// The cap the shell applies to one marquee-selected region, measured in extended grapheme
/// clusters (Swift `Character`s), the unit of the removed `String.prefix(limit)`.
///
/// The same number bounds the AI planner's `MAX_REGION_TEXT_CHARS`; extraction stops at it and
/// reports that it did, never silently sending a longer region.
pub const MAX_REGION_TEXT_CHARS: usize = 12_000;

#[derive(Clone, Copy, Debug, PartialEq)]
struct RegionGlyph {
    x: f64,
    max_x: f64,
    text: char,
    is_space: bool,
}

#[derive(Clone, Debug, Default, PartialEq)]
struct RegionLine {
    min_y: f64,
    max_y: f64,
    height: f64,
    glyphs: Vec<RegionGlyph>,
}

/// `CGRect.contains`: a point on the minimum edges is inside, a point on the maximum edges is
/// outside. A zero-area rectangle contains nothing.
fn contains_point(rect: Rect, point: Point) -> bool {
    rect.size.width > 0.0
        && rect.size.height > 0.0
        && point.x >= rect.min_x()
        && point.x < rect.max_x()
        && point.y >= rect.min_y()
        && point.y < rect.max_y()
}

/// `CharacterSet.whitespacesAndNewlines` for one scalar. The set is `whitespaces` plus the line
/// separators Swift also trims at the ends of an extracted region.
pub fn is_swift_whitespace_or_newline(unicode: u32) -> bool {
    is_swift_whitespace(unicode) || matches!(unicode, 0x000A..=0x000D | 0x0085 | 0x2028 | 0x2029)
}

fn trim_region(text: &str) -> &str {
    text.trim_matches(|character: char| is_swift_whitespace(character as u32))
}

fn trim_region_ends(text: &str) -> &str {
    text.trim_matches(|character: char| is_swift_whitespace_or_newline(character as u32))
}

/// Extract the text layer inside a page-local rectangle.
///
/// This is the rectangle-coverage selection mode that used to live in Swift
/// (`AIRegionText.extract`). It is kept in the same module as the pointer selection so the
/// shell's copied text, annotation quotes and region text all resolve against one page model
/// and one whitespace/glyph vocabulary; the acceptance rule differs deliberately:
///
/// * a glyph counts when its centre is inside the rectangle or at least 45% of its area is
///   covered (the pointer path uses hit-testing, not rectangle coverage);
/// * lines are assembled with a vertical-centre tolerance of `max(2.5, height × 0.45)`, in the
///   text layer's emission order (the pointer path builds visual lines once per page);
/// * glyphs in a line are sorted by x, and a space is inserted when the gap exceeds
///   `max(1.2, line height × 0.12)`; real whitespace glyphs collapse to one space.
///
/// The result is exactly the string the shell extracted before this moved to Rust: at most
/// `limit` extended grapheme clusters (Swift `Character`s), joined with a newline per line and
/// trimmed at both ends. `truncated` means the limit cut the assembled text; a cluster is never
/// split.
pub fn region_text(chars: &[CharBox], region: Rect, limit: usize) -> (String, bool) {
    let mut lines: Vec<RegionLine> = Vec::new();
    for character in chars {
        if character.unicode == 10 || character.unicode == 13 {
            continue;
        }
        let rect = character.rect;
        if !(rect.size.width > 0.0 && rect.size.height > 0.0) {
            continue;
        }
        let intersects_region = intersects(rect, region);
        let centre = rect.center();
        let covered = if intersects_region {
            let intersection = Rect::new(
                rect.min_x().max(region.min_x()),
                rect.min_y().max(region.min_y()),
                (rect.max_x().min(region.max_x()) - rect.min_x().max(region.min_x())).max(0.0),
                (rect.max_y().min(region.max_y()) - rect.min_y().max(region.min_y())).max(0.0),
            );
            intersection.size.width * intersection.size.height
                / (rect.size.width * rect.size.height).max(0.001)
        } else {
            0.0
        };
        if !(contains_point(region, centre) || covered >= 0.45) {
            continue;
        }
        let scalar = char::from_u32(character.unicode).unwrap_or('\u{FFFD}');
        let glyph = RegionGlyph {
            x: rect.min_x(),
            max_x: rect.max_x(),
            text: scalar,
            is_space: is_swift_whitespace(character.unicode),
        };
        let tolerance = (rect.size.height * 0.45).max(2.5);
        let existing = lines
            .iter()
            .rposition(|line| ((line.min_y + line.max_y) / 2.0 - centre.y).abs() <= tolerance);
        if let Some(index) = existing {
            let line = &mut lines[index];
            line.min_y = line.min_y.min(rect.min_y());
            line.max_y = line.max_y.max(rect.max_y());
            line.height = line.height.max(rect.size.height);
            line.glyphs.push(glyph);
        } else {
            lines.push(RegionLine {
                min_y: rect.min_y(),
                max_y: rect.max_y(),
                height: rect.size.height,
                glyphs: vec![glyph],
            });
        }
    }

    let mut result = String::new();
    let mut truncated = false;
    for line in &mut lines {
        line.glyphs
            .sort_by(|a, b| a.x.partial_cmp(&b.x).unwrap_or(std::cmp::Ordering::Equal));
        let mut line_text = String::new();
        let mut previous_max_x: Option<f64> = None;
        for glyph in &line.glyphs {
            if glyph.is_space {
                if !line_text.is_empty() && !line_text.ends_with(' ') {
                    line_text.push(' ');
                }
                previous_max_x =
                    Some(previous_max_x.map_or(glyph.max_x, |previous| previous.max(glyph.max_x)));
                continue;
            }
            if let Some(previous) = previous_max_x {
                let gap = glyph.x - previous;
                if gap > (line.height * 0.12).max(1.2)
                    && !line_text.is_empty()
                    && !line_text.ends_with(' ')
                {
                    line_text.push(' ');
                }
            }
            line_text.push(glyph.text);
            previous_max_x =
                Some(previous_max_x.map_or(glyph.max_x, |previous| previous.max(glyph.max_x)));
        }
        let trimmed = trim_region(&line_text);
        if trimmed.is_empty() {
            continue;
        }
        if !result.is_empty() {
            result.push('\n');
        }
        result.push_str(trimmed);
        // Swift checked `result.count` and took `prefix(limit)`: both count extended grapheme
        // clusters. Counting scalars would cut a decomposed accent or a ZWJ sequence here.
        if result.graphemes(true).count() > limit {
            result = result.graphemes(true).take(limit).collect();
            truncated = true;
            break;
        }
    }
    (trim_region_ends(&result).to_string(), truncated)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn copied_text_joins_discretionary_word_breaks_without_reflowing_prose() {
        for (source, expected) in [
            (
                "con\u{2} ditioning and ordi\u{2}\r\n  nary",
                "conditioning and ordinary",
            ),
            ("En\u{2}\n\t coder", "Encoder"),
            ("foun\u{ad}\n dation", "foundation"),
            ("\u{2} fragment\u{2}", "fragment"),
            (
                "fine-grained Time-Aware\n  42 [12]\n\n    code\tvalue",
                "fine-grained Time-Aware\n  42 [12]\n\n    code\tvalue",
            ),
            ("literal <0x02> label", "literal <0x02> label"),
            ("汉字\n段落", "汉字\n段落"),
        ] {
            assert_eq!(normalize_copied_text(source), expected);
        }
    }

    fn character(unicode: u32, x: f64, y: f64, width: f64, height: f64) -> CharBox {
        CharBox {
            rect: Rect::new(x, y, width, height),
            origin: Point::new(x, y + height),
            unicode,
            font_size: height,
            logical_order: 0,
        }
    }

    fn word(text: &str, x: f64, y: f64, size: f64) -> Vec<CharBox> {
        let mut chars = Vec::new();
        let mut cursor = x;
        for scalar in text.chars() {
            let width = if scalar == ' ' { 0.0 } else { size * 0.45 };
            let height = if scalar == ' ' { 0.0 } else { size };
            chars.push(character(scalar as u32, cursor, y, width, height));
            cursor += if scalar == ' ' { size * 0.25 } else { width };
        }
        chars
    }

    #[test]
    fn pointer_words_keep_scalar_offsets_and_exclude_gutters_and_margins() {
        let mut chars: Vec<_> = "📚 cafe\u{301},中文 don't"
            .chars()
            .enumerate()
            .map(|(i, c)| character(c as u32, i as f64 * 10., 0., 10., 12.))
            .collect();
        chars.extend(word("right", 220., 0., 12.));
        let page = SelectionTextPage::new(TextPage {
            chars,
            ..Default::default()
        });
        // Both 10 pt spaces and the column gap exceed 0.75 * 12 pt.
        assert_eq!(
            page.pointer_runs()
                .iter()
                .map(|&(a, b, _)| (a, b))
                .collect::<Vec<_>>(),
            [(0, 0), (2, 9), (11, 15), (16, 20)]
        );
        let at = |i: u32| page.word_at(Point::new(f64::from(i) * 10. + 5., 6.));
        assert_eq!(at(3), Some((2, 6)));
        assert_eq!(at(6), Some((2, 6)));
        assert_eq!(at(8), Some((8, 8)));
        assert_eq!(at(9), Some((9, 9)));
        assert_eq!(at(13), Some((11, 15)));
        assert_eq!(at(1), None);
        assert_eq!(at(19), None);
        assert_eq!(at(60), None);
    }

    fn manuscript_numbers(size: f64, punctuation: bool) -> Vec<CharBox> {
        let mut chars = Vec::new();
        for column in 0..2 {
            for line in 0..10 {
                let number = if punctuation {
                    format!("{}.", line + 1)
                } else {
                    format!("{:03}", line + column * 10 + 1)
                };
                let y = 30.0 + f64::from(line) * 15.0;
                if column == 0 {
                    chars.extend(word(&number, 15.0, y + 1.0, size));
                }
                chars.extend(word(
                    "Body 42 has useful prose",
                    60.0 + f64::from(column) * 260.0,
                    y,
                    10.0,
                ));
                if column == 1 {
                    chars.extend(word(&number, 550.0, y + 1.0, size));
                }
                chars.push(character(10, 0.0, 0.0, 0.0, 0.0));
            }
        }
        chars
    }

    #[test]
    fn interleaved_two_column_line_numbers_are_not_selection_stops_or_copied_text() {
        let chars = manuscript_numbers(7.0, false);
        let layout = SelectionLayout::build(&chars);
        let line = crate::note_line_bounds(&layout, Rect::new(90.0, 30.0, 10.0, 10.0)).unwrap();
        assert_eq!(
            line.min_x(),
            60.0,
            "A margin comment must anchor beside prose, not a manuscript line number"
        );
        let raw_text: String = chars
            .iter()
            .filter_map(|c| char::from_u32(c.unicode))
            .collect();
        let page = SelectionTextPage::new(TextPage {
            chars: chars.clone(),
            text: raw_text.clone(),
            ..TextPage::default()
        });
        assert_eq!(
            page.chars().len(),
            chars.len(),
            "PDF indices must not change"
        );
        assert_eq!(page.layout().excluded_indices().len(), 60);
        assert!(
            page.layout()
                .lines()
                .iter()
                .flat_map(|l| &l.stops)
                .all(|s| s.rect.min_x() >= 60.0 && s.rect.max_x() < 550.0)
        );
        let selected = page.string_in_range(0, u32::try_from(chars.len() - 1).unwrap());
        assert!(!selected.contains("001") && !selected.contains("020"));
        assert_eq!(selected.matches("Body 42 has useful prose").count(), 20);
        assert!(raw_text.contains("001"), "raw extraction remains complete");
        let body = chars
            .iter()
            .position(|c| c.unicode == u32::from('B'))
            .unwrap();
        assert_eq!(
            page.char_index_at(Point::new(61.0, 32.0), false),
            Some(CharIndex(u32::try_from(body).unwrap()))
        );
    }

    #[test]
    fn opposite_column_small_type_does_not_interrupt_a_proven_gutter() {
        let mut chars = manuscript_numbers(7.0, false);
        chars.extend(word(
            "small subscripts".repeat(5).as_str(),
            310.0,
            92.0,
            5.0,
        ));
        let layout = SelectionLayout::build(&chars);
        assert_eq!(layout.excluded_indices().len(), 60);
        assert!(
            layout
                .selection_rects(0, chars.len() as u32 - 1)
                .iter()
                .all(|r| r.min_x() >= 60.0 && r.max_x() < 550.0)
        );
    }

    #[test]
    fn lists_table_values_and_isolated_margin_numbers_remain_selectable() {
        assert!(
            SelectionLayout::build(&manuscript_numbers(10.0, false))
                .excluded_indices()
                .is_empty(),
            "same-size table values"
        );
        assert!(
            SelectionLayout::build(&manuscript_numbers(7.0, true))
                .excluded_indices()
                .is_empty(),
            "punctuated list counters"
        );
        let mut chars = word("001", 15.0, 31.0, 7.0);
        chars.extend(word(
            "Body text with inline 2026 and [12]",
            60.0,
            30.0,
            10.0,
        ));
        assert!(
            SelectionLayout::build(&chars).excluded_indices().is_empty(),
            "one number is not a gutter"
        );
        let mut irregular = manuscript_numbers(7.0, false);
        for (index, c) in irregular
            .iter_mut()
            .filter(|c| {
                (48..=57).contains(&c.unicode) && (c.rect.min_x() < 40.0 || c.rect.min_x() > 540.0)
            })
            .enumerate()
        {
            c.unicode = 48 + u32::try_from((index * 7) % 10).unwrap();
        }
        assert!(
            SelectionLayout::build(&irregular)
                .excluded_indices()
                .is_empty(),
            "unrelated numeric columns are not line numbers"
        );
    }

    #[test]
    fn region_text_truncates_at_a_grapheme_boundary() {
        let family = "\u{1F468}\u{200D}\u{1F469}\u{200D}\u{1F467}\u{200D}\u{1F466}";
        // Six thousand decomposed accents are 12,000 scalars; the family and tail follow.
        let nfd = "e\u{301}".repeat(6_000);
        let text = format!("{nfd}{family}tail");
        let chars = word(&text, 0.0, 0.0, 10.0);
        let region = Rect::new(-1.0, -1.0, 400_000.0, 20.0);

        let (capped, truncated) = region_text(&chars, region, 6_000);
        assert!(truncated);
        assert_eq!(capped, nfd, "the scalar cut used to return 3,000 accents");
        assert_eq!(capped.graphemes(true).count(), 6_000);

        let (with_family, truncated) = region_text(&chars, region, 6_001);
        assert!(truncated);
        assert_eq!(with_family, format!("{nfd}{family}"));
        assert!(with_family.ends_with(family), "a ZWJ run is never split");
    }

    #[test]
    fn whitespace_set_matches_swift() {
        for (value, expected) in [
            (0x09, true),
            (0x0A, false),
            (0x0B, false),
            (0x0C, false),
            (0x0D, false),
            (0x20, true),
            (0x85, false),
            (0xA0, true),
            (0x1680, true),
            (0x180E, false),
            (0x2000, true),
            (0x200B, true),
            (0x2028, false),
            (0x2029, false),
            (0x202F, true),
            (0x205F, true),
            (0x3000, true),
            (0xFEFF, false),
        ] {
            assert_eq!(is_swift_whitespace(value), expected, "U+{value:04X}");
        }
    }

    #[test]
    fn newlines_split_lines_and_whitespace_is_not_a_stop() {
        let mut chars = word("ab", 10.0, 10.0, 10.0);
        chars.push(character('\n' as u32, 0.0, 0.0, 0.0, 0.0));
        chars.extend(word("cd", 10.0, 30.0, 10.0));
        let layout = SelectionLayout::build(&chars);
        assert_eq!(layout.lines().len(), 2);
        assert_eq!(layout.lines()[0].stops.len(), 2);
        assert_eq!(layout.lines()[1].stops.len(), 2);
    }

    #[test]
    fn spaces_between_glyphs_are_interpolated() {
        let chars = word("a b", 10.0, 10.0, 10.0);
        let layout = SelectionLayout::build(&chars);
        assert_eq!(layout.lines().len(), 1);
        let stops = &layout.lines()[0].stops;
        assert_eq!(stops.len(), 3, "the space gets an interpolated stop");
        assert_eq!(stops[1].index, 1);
        assert!(stops[1].rect.size.width > 0.0);
    }

    #[test]
    fn a_glyph_needs_thirty_five_percent_vertical_overlap_to_join_a_line() {
        let mut chars = vec![character('a' as u32, 10.0, 10.0, 10.0, 10.0)];
        // 3.4 pt overlap = 34%; a new line.
        chars.push(character('b' as u32, 25.0, 16.6, 10.0, 10.0));
        let layout = SelectionLayout::build(&chars);
        assert_eq!(layout.lines().len(), 2);
        // 3.5 pt = 35%; same line.
        let mut chars = vec![character('a' as u32, 10.0, 10.0, 10.0, 10.0)];
        chars.push(character('b' as u32, 25.0, 16.5, 10.0, 10.0));
        assert_eq!(SelectionLayout::build(&chars).lines().len(), 1);
    }

    #[test]
    fn nearest_character_on_the_line_and_vertical_cutoff() {
        let chars = word("abcd", 10.0, 10.0, 10.0);
        let layout = SelectionLayout::build(&chars);
        // Between b and c: the nearer stop wins.
        assert_eq!(layout.char_index_at(Point::new(17.0, 15.0), false), Some(1));
        assert_eq!(layout.char_index_at(Point::new(23.0, 15.0), false), Some(2));
        // Inside the 14 pt cutoff (line mid 15, so 15 ± 14 == 1..29).
        assert_eq!(layout.char_index_at(Point::new(10.0, 1.0), false), Some(0));
        assert_eq!(layout.char_index_at(Point::new(10.0, 29.0), false), Some(0));
        // Outside it: Swift returns nil rather than a distant character.
        assert_eq!(layout.char_index_at(Point::new(10.0, 30.0), false), None);
        assert_eq!(layout.char_index_at(Point::new(10.0, -2.0), false), None);
    }

    #[test]
    fn extending_selection_uses_the_upper_and_lower_neighbours() {
        let mut chars = word("ab", 10.0, 10.0, 10.0);
        chars.extend(word("cd", 10.0, 40.0, 10.0));
        let layout = SelectionLayout::build(&chars);
        // Just below the first line: drag resolves to its last stop.
        assert_eq!(layout.char_index_at(Point::new(14.0, 22.0), true), Some(1));
        // Just above the second line: one before its first stop.
        assert_eq!(layout.char_index_at(Point::new(14.0, 38.0), true), Some(1));
        // A press in the same gap has no closest line within the cutoff.
        assert_eq!(layout.char_index_at(Point::new(14.0, 30.0), false), None);
    }

    #[test]
    fn box_range_is_the_span_between_first_and_last_stop() {
        let mut chars = word("ab", 10.0, 10.0, 10.0);
        chars.extend(word("cd", 200.0, 10.0, 10.0));
        let page = SelectionTextPage::new(TextPage {
            page: lyra_reader_core::PageIndex(0),
            chars,
            blocks: Vec::new(),
            text: "abcd".to_string(),
            is_generated: false,
            has_unicode_map_error: false,
        });
        let (first, last) = page
            .character_range(Rect::new(15.0, 12.0, 190.0, 4.0))
            .expect("a box across both words");
        assert_eq!((first, last), (CharIndex(1), CharIndex(3)));
        assert_eq!(page.string_in_range(first.0, last.0), "bcd");
    }

    #[test]
    fn range_string_matches_swift_scalar_filtering_and_clamping() {
        let mut chars = word("ab", 10.0, 10.0, 10.0);
        chars.push(character(0xD800, 30.0, 10.0, 5.0, 10.0));
        let page = SelectionTextPage::new(TextPage {
            page: lyra_reader_core::PageIndex(0),
            chars,
            blocks: Vec::new(),
            text: String::new(),
            is_generated: false,
            has_unicode_map_error: false,
        });
        assert_eq!(page.string_in_range(0, 1), "ab");
        assert_eq!(
            page.string_in_range(0, 2),
            "ab",
            "invalid scalar is dropped"
        );
        assert_eq!(page.string_in_range(1, 99), "b", "clamped to the page");
        assert_eq!(page.string_in_range(9, 12), "");
    }

    #[test]
    fn exclusion_aware_text_and_rects_skip_the_removed_line() {
        let mut chars = Vec::new();
        for (line, y) in [(0, 10.0), (1, 30.0), (2, 50.0)] {
            let text = ["head", "body", "foot"][line];
            let start = chars.len() as u32;
            for (offset, c) in text.chars().enumerate() {
                chars.push(character(
                    c as u32,
                    10.0 + offset as f64 * 6.0,
                    y,
                    5.0,
                    10.0,
                ));
            }
            chars.push(character(10, 34.0, y, 1.0, 10.0));
            let _ = start;
        }
        let page = SelectionTextPage::new(TextPage {
            page: lyra_reader_core::PageIndex(0),
            chars,
            blocks: Vec::new(),
            text: String::new(),
            is_generated: false,
            has_unicode_map_error: false,
        });
        let layout = page.layout();
        let last = layout
            .lines()
            .last()
            .expect("last line")
            .stops
            .last()
            .expect("last stop")
            .index;
        let all = layout.selection_rects(0, last);
        assert_eq!(all.len(), 3, "{all:?}");
        let excluded = [ExcludedRange { start: 0, end: 4 }];
        let rects = layout.selection_rects_excluding(0, last, &excluded);
        assert_eq!(rects.len(), 2, "{rects:?}");
        assert!(rects[0].min_y() > 20.0, "{rects:?}");
        assert!(
            !page
                .string_in_range_excluding(0, last, &excluded)
                .contains("head")
        );
        assert!(
            page.string_in_range_excluding(0, last, &excluded)
                .contains("body")
        );
    }
}
