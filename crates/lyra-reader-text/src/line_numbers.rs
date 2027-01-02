//! Conservative recognition of manuscript line-number gutters. Character
//! arrays and PDF indices stay intact; repeated small numbers outside prose are not stops.
use crate::CharBox;
use lyra_reader_core::{RawTextPage, Rect};
use std::borrow::Cow;

#[derive(Clone, Copy, PartialEq)]
enum GutterUse {
    /// Preserve the citation parser's stricter row boundaries: removing a
    /// number may join reference fragments across a page break.
    References,
    Selection,
    PageContext,
}

pub(super) fn raw_selection_exclusions(
    raw: &RawTextPage,
    geometry: &lyra_reader_core::PageGeometry,
) -> Vec<u32> {
    let page = crate::TextPage::from_raw_in_view(raw, geometry);
    line_number_indices(&page.chars, GutterUse::Selection)
}

fn raw_line_number_indices(raw: &RawTextPage, usage: GutterUse) -> Vec<u32> {
    if raw
        .chars
        .iter()
        .filter(|c| (48..=57).contains(&c.unicode))
        .take(6)
        .count()
        < 6
    {
        return Vec::new();
    }
    // The detector uses view coordinates (Y down), PDF pages use Y up.
    let glyphs: Vec<_> = raw
        .chars
        .iter()
        .map(|c| {
            let mut glyph = CharBox::from(c);
            glyph.rect.origin.y = -c.rect.max_y();
            glyph
        })
        .collect();
    line_number_indices(&glyphs, usage)
}

/// The citation and bibliography parsers need prose in extraction order. Keep the
/// original PDF offsets for hit testing, including when a group wraps over a gutter.
pub(super) struct ReadingPage<'a> {
    pub text: Cow<'a, RawTextPage>,
    offsets: Vec<usize>,
}

impl<'a> ReadingPage<'a> {
    pub fn new(raw: &'a RawTextPage) -> Self {
        let unchanged = Self {
            text: Cow::Borrowed(raw),
            offsets: Vec::new(),
        };
        let excluded = raw_line_number_indices(raw, GutterUse::References);
        if excluded.is_empty() {
            return unchanged;
        }
        // PDFium inserts spaces spanning the gap to a counter. Drop those
        // at line boundaries too, but retain line breaks and inline spaces.
        let mut skip = vec![false; raw.chars.len()];
        for index in excluded {
            skip[index as usize] = true;
        }
        for (i, c) in raw.chars.iter().enumerate() {
            // PDFium can also place a discretionary hyphen immediately
            // before the next line's counter, without an explicit line break.
            if (c.unicode == u32::from(' ') && i.checked_sub(1).is_some_and(|n| skip[n]))
                || (matches!(c.unicode, 32 | 2 | 173) && skip.get(i + 1) == Some(&true))
            {
                skip[i] = true;
            }
        }
        exclude_folio(raw, &mut skip);
        let mut offsets = Vec::with_capacity(raw.chars.len());
        let mut filtered = RawTextPage {
            page: raw.page,
            chars: Vec::with_capacity(raw.chars.len()),
            text: String::with_capacity(raw.chars.len()),
            is_generated: raw.is_generated,
            has_unicode_map_error: raw.has_unicode_map_error,
        };
        for (i, c) in raw.chars.iter().enumerate() {
            if skip[i] {
                continue;
            }
            offsets.push(i);
            filtered.chars.push(c.clone());
            filtered
                .text
                .push(char::from_u32(c.unicode).unwrap_or(char::REPLACEMENT_CHARACTER));
        }
        Self {
            text: Cow::Owned(filtered),
            offsets,
        }
    }

    pub fn restore(&self, start: &mut usize, end: &mut usize) {
        if let Some(i) = self.offsets.get(*start) {
            *start = *i;
        }
        if let Some(i) = end.checked_sub(1).and_then(|n| self.offsets.get(n)) {
            *end = *i + 1;
        }
    }
}

/// Only a standalone page number separated from the numbered text can be
/// a footer. Inline page locators at the end of a reference must survive.
fn exclude_folio(raw: &RawTextPage, skip: &mut [bool]) {
    let Some(start) = raw
        .chars
        .iter()
        .rposition(|c| c.unicode == 10)
        .map(|i| i + 1)
    else {
        return;
    };
    let tail = &raw.chars[start..];
    let page = (u64::from(raw.page.0) + 1).to_string();
    if tail
        .iter()
        .map(|c| c.unicode)
        .eq(page.chars().map(u32::from))
        && let Some(last) = skip[..start].iter().rposition(|v| *v)
        && raw.chars[last].rect.min_y() - tail[0].rect.max_y()
            > crate::document_selection::MARGIN_ISOLATION_POINTS
    {
        skip[start..].fill(true);
    }
}

/// Keep the same filtered pages throughout list selection, landing refinement
/// and fragment geometry. Restore PDF indices only after the last pass.
pub(super) struct ReferencePages<'a>(Vec<(u32, ReadingPage<'a>)>);

impl<'a> ReferencePages<'a> {
    pub fn new(pages: impl IntoIterator<Item = (u32, &'a RawTextPage)>) -> Self {
        Self(
            pages
                .into_iter()
                .map(|(n, p)| (n, ReadingPage::new(p)))
                .collect(),
        )
    }

    pub fn pages(&self) -> Vec<(u32, &RawTextPage)> {
        self.0.iter().map(|(n, p)| (*n, p.text.as_ref())).collect()
    }

    pub fn restore(&self, entries: &mut [crate::ReferenceEntry]) {
        let filtered = |number| {
            self.0
                .iter()
                .find(|(n, _)| *n == number)
                .map(|(_, page)| page)
                .filter(|page| !page.offsets.is_empty())
        };
        for entry in entries {
            if let Some(page) = filtered(entry.page) {
                page.restore(&mut entry.start, &mut entry.end);
            }
            for fragment in &mut entry.fragments {
                if let Some(page) = filtered(fragment.page) {
                    page.restore(&mut fragment.start, &mut fragment.end);
                }
            }
        }
    }
}

struct Candidate {
    indices: std::ops::Range<usize>,
    rect: Rect,
    value: u32,
    side: u8,
    anchor: f64,
    beside_prose: bool,
}

fn usable(character: &CharBox) -> bool {
    let r = character.rect;
    r.size.width > 0.0
        && r.size.height > 0.0
        && [
            r.min_x(),
            r.min_y(),
            r.max_x(),
            r.max_y(),
            r.size.width,
            r.size.height,
        ]
        .iter()
        .all(|v| v.is_finite())
}

/// Indices of repeated margin counters in a page of view-space (Y down) glyphs,
/// using the selection policy. Counters are normally smaller than the prose; on a
/// mixed-size row a counter between the body sizes can continue an established gutter.
pub fn selection_exclusions(chars: &[CharBox]) -> Vec<u32> {
    line_number_indices(chars, GutterUse::Selection)
}

/// Page-context margin counters. Some manuscript templates print these larger
/// than the prose, so a distinct size on either side of the body height counts.
pub fn manuscript_line_number_indices(chars: &[CharBox]) -> Vec<u32> {
    line_number_indices(chars, GutterUse::PageContext)
}

fn line_number_indices(chars: &[CharBox], usage: GutterUse) -> Vec<u32> {
    let mut letters: Vec<_> = chars
        .iter()
        .filter(|c| usable(c) && char::from_u32(c.unicode).is_some_and(char::is_alphabetic))
        .collect();
    letters.sort_by(|a, b| a.rect.center().y.total_cmp(&b.rect.center().y));
    let mut candidates = Vec::new();
    let mut index = 0;
    while index < chars.len() {
        let first = index;
        if !(48..=57).contains(&chars[index].unicode) || !usable(&chars[index]) {
            index += 1;
            continue;
        }
        let mut rect = chars[index].rect;
        let mut value = 0_u32;
        while index < chars.len() && (48..=57).contains(&chars[index].unicode) {
            if !usable(&chars[index]) {
                break;
            }
            let next = chars[index].rect;
            if index > first
                && ((next.min_x() - rect.max_x()).abs() > rect.size.height * 0.5
                    || (next.center().y - rect.center().y).abs() > rect.size.height * 0.4)
            {
                break;
            }
            if index - first < 4 {
                value = value * 10 + chars[index].unicode - 48;
            }
            rect = rect.union(next);
            index += 1;
        }
        if index - first > 4 || rect.size.height <= 0.0 || rect.size.width <= 0.0 {
            continue;
        }
        // Equation labels and numbered lists retain their punctuation and remain selectable.
        let punctuated = first
            .checked_sub(1)
            .into_iter()
            .chain((index < chars.len()).then_some(index))
            .any(|i| {
                let c = &chars[i];
                matches!(c.unicode, 40 | 41 | 46 | 58 | 91 | 93)
                    && (c.rect.center().y - rect.center().y).abs() < rect.size.height * 0.5
                    && (c.rect.min_x() - rect.max_x())
                        .max(rect.min_x() - c.rect.max_x())
                        .max(0.0)
                        < rect.size.height * 0.5
            });
        if punctuated {
            continue;
        }
        let low = letters
            .partition_point(|c| c.rect.center().y < rect.center().y - rect.size.height * 0.6);
        let high = letters
            .partition_point(|c| c.rect.center().y <= rect.center().y + rect.size.height * 0.6);
        let row = &letters[low..high];
        // A last line of a reference can be just a year and page numbers.
        // Allow it to continue an established sequence, never to establish one.
        let beside_prose = if row.len() >= 8 {
            let mut heights: Vec<_> = row.iter().map(|c| c.rect.size.height).collect();
            heights.sort_by(f64::total_cmp);
            // Review counters can be smaller or larger than the prose (manuscript
            // templates use both). Require a distinct size; same-size numeric
            // table cells and list counters stay intact.
            let median = heights[heights.len() / 2];
            if usage == GutterUse::PageContext {
                (rect.size.height - median).abs() > median * 0.04
            } else {
                // A formula in the other column can dominate this row's median.
                // A counter between the two font sizes can continue an
                // established gutter. Never promote same-size table cells.
                let mixed_sizes = usage == GutterUse::Selection
                    && rect.size.height > median * 1.04
                    && rect.size.height < heights[heights.len() - 3] * 0.96;
                if rect.size.height >= median && !mixed_sizes {
                    continue;
                }
                rect.size.height < median * 0.96
            }
        } else {
            false
        };
        let left = row
            .iter()
            .map(|c| c.rect.min_x())
            .fold(f64::INFINITY, f64::min);
        let right = row
            .iter()
            .map(|c| c.rect.max_x())
            .fold(f64::NEG_INFINITY, f64::max);
        let gap = rect.size.height * 0.75;
        // A paragraph's short last line can end far from its margin counter. Alignment and
        // the consecutive sequence, rather than proximity to that one line, establish a gutter.
        for (side, anchor, outside) in [
            (0, rect.max_x(), rect.max_x() + gap < left),
            (1, rect.min_x(), rect.min_x() - gap > right),
        ] {
            if outside {
                candidates.push(Candidate {
                    indices: first..index,
                    rect,
                    value,
                    side,
                    anchor,
                    beside_prose,
                });
            }
        }
    }
    candidates.sort_by(|a, b| a.side.cmp(&b.side).then(a.anchor.total_cmp(&b.anchor)));
    let mut excluded = Vec::new();
    let mut remaining = candidates.as_mut_slice();
    while !remaining.is_empty() {
        let first = &remaining[0];
        let count = remaining
            .iter()
            .take_while(|c| {
                c.side == first.side
                    && (c.anchor - first.anchor).abs() < first.rect.size.height * 0.4
            })
            .count();
        let (group, rest) = remaining.split_at_mut(count);
        remaining = rest;
        if group.len() < 6 {
            continue;
        }
        group.sort_by(|a, b| a.rect.center().y.total_cmp(&b.rect.center().y));
        let mut connected = vec![false; group.len()];
        for (index, pair) in group.windows(2).enumerate() {
            let step = pair[1].rect.center().y - pair[0].rect.center().y;
            let height = pair[0].rect.size.height.max(pair[1].rect.size.height);
            if pair[0].value.checked_add(1) == Some(pair[1].value)
                && step > height * 0.8
                && step < height * 4.0
            {
                connected[index] = true;
                connected[index + 1] = true;
            }
        }
        let support = connected.iter().filter(|v| **v).count();
        let prose_support = group
            .iter()
            .zip(&connected)
            .filter(|(c, hit)| c.beside_prose && **hit)
            .count();
        if prose_support < 6 || support < group.len() - group.len() / 5 {
            continue;
        }
        for (candidate, connected) in group.iter().zip(connected) {
            if connected {
                excluded.extend(
                    candidate
                        .indices
                        .clone()
                        .filter_map(|i| u32::try_from(i).ok()),
                );
            }
        }
    }
    excluded.sort_unstable();
    excluded.dedup();
    excluded
}
