//! Document-wide text selection: ordered page fragments and running header/footer exclusion.
//!
//! A reader can drag from one page or column to another. The canvas resolves the anchor and the
//! moving end with the existing per-page [`crate::SelectionLayout`] hit test; this module owns
//! everything that is **not** page-local:
//!
//! * turning two endpoints into one ordered, contiguous list of page fragments, including
//!   backward drags (the anchor is fixed, the end moves either way);
//! * excluding repeated running headers and footers from the fragments of a cross-page
//!   selection, while keeping an endpoint that deliberately starts or ends inside one;
//! * assembling the copied text from those fragments with exactly one page separator.
//!
//! Keeping this here instead of in the shell is deliberate: copy, the AI request preview, the
//! annotation ranges and the visual highlight must all describe the same characters, and a
//! second ordering rule in Swift is exactly how those drift apart.
//!
//! # Margins
//!
//! Margin detection is bounded and deterministic. It looks at up to
//! [`MAX_MARGIN_SAMPLE_PAGES`] pages, never more than [`MAX_MARGIN_LINES_PER_ZONE`] candidate
//! lines per page and zone, and it never matches document text against a hardcoded list of
//! strings. Two kinds of evidence can exclude a line:
//!
//! 1. **Repeated text**: the same normalized line text (`digits → '#'`, spaces and punctuation
//!    removed, case-folded) appears in the same zone and at the same relative position on at
//!    least half of the sampled pages.
//! 2. **Repeated position**: no text repeats, but an outer text-margin line sits at the same
//!    relative position on at least half of the sampled pages. The outer margin block is the
//!    few consecutive edge lines above (or below) the first vertical gap of at least
//!    [`MARGIN_ISOLATION_LINE_HEIGHTS`] line heights; that gap is what separates a running
//!    header from the first body line.
//!
//! When neither kind of evidence exists the documented fallback is the page's own text-margin
//! bounds: an outer margin-block line (the same gap rule) is treated as a margin line. Nothing
//! is guessed from the line's spelling. This fallback applies to every page of a cross-page
//! selection except the endpoint line, and it is also what a selection uses before the bounded
//! document scan has finished. It can misclassify a chapter-opening title on a document with no
//! repeated headers; that is a known limit, and the endpoint rule below still keeps the words
//! the reader actually dragged through.
//!
//! A single-page selection is never touched by margin exclusion. A cross-page selection keeps
//! the endpoint line on the anchor and end pages: if the drag starts (or ends) inside a running
//! header, that line is part of what the reader selected.

use std::collections::BTreeMap;

use lyra_reader_core::{PageIndex, Point, Rect};

use crate::SelectionTextPage;
use crate::selection::{ExcludedRange, SelectionLine};

/// Most pages one selection may span. A drag cannot reach this; the cap keeps a programmatic
/// or corrupt endpoint pair from turning into an unbounded loop and allocation.
pub const MAX_SELECTION_PAGES: u32 = 512;

/// Pages sampled for margin evidence. A uniform sample of 12 pages is enough to recognize a
/// running header while keeping the PDFium work bounded (one text extraction per sampled page).
pub const MAX_MARGIN_SAMPLE_PAGES: usize = 12;

/// Candidate margin lines considered per page and per zone.
pub const MAX_MARGIN_LINES_PER_ZONE: usize = 3;

/// Literal line text longer than this is not considered a running header/footer. Real running
/// heads are short; a whole body line at the top of a page must not become one.
pub const MAX_MARGIN_SIGNATURE_CHARS: usize = 80;

/// Minimum normalized signature length: one character is too ambiguous (a lone page number or
/// a bullet), and pure digits are ignored in any case.
pub const MIN_MARGIN_SIGNATURE_CHARS: usize = 2;

/// A margin candidate band is at least this many line heights tall, so a page of a few long
/// lines still has a usable band.
pub const MARGIN_BAND_LINE_HEIGHTS: f64 = 3.0;

/// A line is *isolated* when the gap to the next line is at least this many median line heights.
pub const MARGIN_ISOLATION_LINE_HEIGHTS: f64 = 1.8;

/// ...and at least this many points, so a document with tiny line heights does not classify
/// ordinary paragraph spacing as a margin gap.
pub const MARGIN_ISOLATION_POINTS: f64 = 14.0;

/// A line that is used as a margin candidate must lie within this fraction of the text bounds.
pub const MARGIN_CANDIDATE_BAND_FRACTION: f64 = 0.12;

/// Repeated-text position tolerance, as a fraction of the page's text height.
pub const MARGIN_TEXT_Y_TOLERANCE: f64 = 0.04;

/// Repeated-position position tolerance, as a fraction of the page's text height.
pub const MARGIN_POSITION_Y_TOLERANCE: f64 = 0.03;

/// Horizontal tolerance, as a fraction of the page's text width.
pub const MARGIN_X_TOLERANCE: f64 = 0.08;

/// One end of a selection, in 0-based page and character indices. Inclusive.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct SelectionEndpoint {
    pub page: PageIndex,
    pub index: u32,
}

impl SelectionEndpoint {
    pub const fn new(page: PageIndex, index: u32) -> Self {
        Self { page, index }
    }
}

/// One page fragment of a document selection.
///
/// `range` is contiguous in the page's character array (inclusive). `excluded` is the part of
/// that range which the margin rule removed; it is always sorted, non-overlapping and inside
/// `start..=end`. Copy, AI context and annotation ranges all consume the fragment minus the
/// excluded ranges, which is what keeps them consistent.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct SelectionFragment {
    pub page: PageIndex,
    pub start: u32,
    pub end: u32,
    pub excluded: Vec<ExcludedRange>,
}

impl SelectionFragment {
    /// The contiguous character runs an annotation can represent (the annotation model stores
    /// one inclusive range per annotation). Exclusions at either end shorten the single run;
    /// an exclusion in the middle produces two runs instead of silently marking the header.
    pub fn text_runs(&self) -> Vec<(u32, u32)> {
        let mut runs = Vec::new();
        let mut cursor = self.start;
        for excluded in &self.excluded {
            let stop = excluded.start;
            if stop > cursor {
                runs.push((cursor, stop - 1));
            }
            cursor = cursor.max(excluded.end.saturating_add(1));
            if cursor > self.end {
                return runs;
            }
        }
        if cursor <= self.end {
            runs.push((cursor, self.end));
        }
        runs
    }

    pub fn contains(&self, index: u32) -> bool {
        index >= self.start
            && index <= self.end
            && !self
                .excluded
                .iter()
                .any(|range| index >= range.start && index <= range.end)
    }
}

/// A typed, ordered, document-wide selection.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct DocumentSelection {
    /// Where the drag began. Never moves while the end extends.
    pub anchor: SelectionEndpoint,
    /// Where the drag currently ends. May be before the anchor.
    pub end: SelectionEndpoint,
    /// Ascending page order. Pages without text have no fragment.
    pub fragments: Vec<SelectionFragment>,
}

impl DocumentSelection {
    pub fn is_single_page(&self) -> bool {
        self.anchor.page == self.end.page
    }

    pub fn fragment(&self, page: PageIndex) -> Option<&SelectionFragment> {
        self.fragments.iter().find(|fragment| fragment.page == page)
    }

    /// The fragment of the page the moving end is on: what the context menu and translation
    /// action call "the current page" without pretending the whole selection is there.
    pub fn end_fragment(&self) -> Option<&SelectionFragment> {
        self.fragment(self.end.page)
    }
}

/// The character count of one page, supplied by the caller's prepared text pages.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct PageExtent {
    pub page: PageIndex,
    pub char_count: u32,
}

/// Why a document selection could not be built. Every variant is a caller error or a stale
/// input, never a reason to clamp silently.
#[derive(Clone, Debug, PartialEq, Eq)]
pub enum SelectionBuildError {
    DuplicatePage(PageIndex),
    MissingPage(PageIndex),
    UnknownPage(PageIndex),
    EndpointOutOfRange {
        page: PageIndex,
        index: u32,
        char_count: u32,
    },
    EndpointPageHasNoText(PageIndex),
    PageSpanTooLarge {
        pages: u64,
    },
    PageTooLarge(PageIndex),
    MissingTextPage(PageIndex),
    FragmentOutOfRange {
        page: PageIndex,
        start: u32,
        end: u32,
        char_count: u32,
    },
}

impl std::fmt::Display for SelectionBuildError {
    fn fmt(&self, formatter: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        match self {
            Self::DuplicatePage(page) => write!(formatter, "duplicate page {}", page.0),
            Self::MissingPage(page) => write!(formatter, "missing page {}", page.0),
            Self::UnknownPage(page) => write!(formatter, "unknown page {}", page.0),
            Self::EndpointOutOfRange {
                page,
                index,
                char_count,
            } => write!(
                formatter,
                "character {index} is outside page {} ({char_count} characters)",
                page.0
            ),
            Self::EndpointPageHasNoText(page) => {
                write!(formatter, "page {} has no text layer", page.0)
            }
            Self::PageSpanTooLarge { pages } => write!(
                formatter,
                "selection spans {pages} pages; the supported maximum is {MAX_SELECTION_PAGES}"
            ),
            Self::PageTooLarge(page) => {
                write!(
                    formatter,
                    "page {} has more characters than a selection can address",
                    page.0
                )
            }
            Self::MissingTextPage(page) => {
                write!(
                    formatter,
                    "the text page for page {} was not supplied",
                    page.0
                )
            }
            Self::FragmentOutOfRange {
                page,
                start,
                end,
                char_count,
            } => write!(
                formatter,
                "fragment {start}..={end} is outside page {} ({char_count} characters)",
                page.0
            ),
        }
    }
}

impl std::error::Error for SelectionBuildError {}

/// Build a single-page selection from annotation rectangles.
///
/// Each rectangle is resolved with the same line-aware box→range rule as pointer selections.
/// Rectangles that overlap no glyph are ignored. The span between the first and last resolved
/// character is one fragment; text between separate rectangles is recorded as excluded so a
/// disjoint PDF highlight never selects the unmarked words (or another column) between its quads.
pub fn selection_from_boxes(
    text_page: &SelectionTextPage,
    boxes: &[Rect],
) -> Option<DocumentSelection> {
    let mut ranges: Vec<(u32, u32)> = boxes
        .iter()
        .filter_map(|rect| text_page.character_range(*rect))
        .map(|(first, last)| (first.0, last.0))
        .collect();
    if ranges.is_empty() {
        return None;
    }
    ranges.sort_unstable();
    let (first_start, first_end) = ranges[0];
    let mut last = first_end;
    let mut excluded = Vec::new();
    for (start, end) in ranges.into_iter().skip(1) {
        if let Some(expected) = last.checked_add(1)
            && start > expected
        {
            excluded.push(ExcludedRange {
                start: expected,
                end: start - 1,
            });
        }
        last = last.max(end);
    }
    let fragment = SelectionFragment {
        page: text_page.page(),
        start: first_start,
        end: last,
        excluded,
    };
    Some(DocumentSelection {
        anchor: SelectionEndpoint::new(text_page.page(), first_start),
        end: SelectionEndpoint::new(text_page.page(), last),
        fragments: vec![fragment],
    })
}

/// Build the ordered fragment list for an anchor/end pair.
///
/// `extents` must contain one entry for every page between the two endpoints (in any order).
/// The anchor is fixed; a backward drag produces the same ascending fragments with the range
/// reversed on the endpoint pages, so consumers never learn about drag direction.
pub fn build_document_selection(
    anchor: SelectionEndpoint,
    end: SelectionEndpoint,
    extents: &[PageExtent],
) -> Result<DocumentSelection, SelectionBuildError> {
    let mut by_page: BTreeMap<PageIndex, u32> = BTreeMap::new();
    for extent in extents {
        if by_page.insert(extent.page, extent.char_count).is_some() {
            return Err(SelectionBuildError::DuplicatePage(extent.page));
        }
    }

    let first_page = anchor.page.min(end.page);
    let last_page = anchor.page.max(end.page);
    let span = u64::from(last_page.0) - u64::from(first_page.0) + 1;
    if span > u64::from(MAX_SELECTION_PAGES) {
        return Err(SelectionBuildError::PageSpanTooLarge { pages: span });
    }

    for endpoint in [anchor, end] {
        let char_count = *by_page
            .get(&endpoint.page)
            .ok_or(SelectionBuildError::MissingPage(endpoint.page))?;
        if char_count == 0 {
            return Err(SelectionBuildError::EndpointPageHasNoText(endpoint.page));
        }
        if endpoint.index >= char_count {
            return Err(SelectionBuildError::EndpointOutOfRange {
                page: endpoint.page,
                index: endpoint.index,
                char_count,
            });
        }
    }

    let forward = (anchor.page, anchor.index) <= (end.page, end.index);
    let pages: Vec<PageIndex> = (first_page.0..=last_page.0).map(PageIndex).collect();
    let mut fragments = Vec::new();
    for page in pages {
        let char_count = *by_page
            .get(&page)
            .ok_or(SelectionBuildError::MissingPage(page))?;
        if char_count == 0 {
            // A blank page between two endpoints contributes no characters and no fragment.
            continue;
        }
        let last = char_count - 1;
        let (start, end) = if page == anchor.page && page == end.page {
            (anchor.index.min(end.index), anchor.index.max(end.index))
        } else if page == anchor.page {
            if forward {
                (anchor.index, last)
            } else {
                (0, anchor.index)
            }
        } else if page == end.page {
            if forward {
                (0, end.index)
            } else {
                (end.index, last)
            }
        } else {
            (0, last)
        };
        if start > end || end > last {
            return Err(SelectionBuildError::FragmentOutOfRange {
                page,
                start,
                end,
                char_count,
            });
        }
        fragments.push(SelectionFragment {
            page,
            start,
            end,
            excluded: Vec::new(),
        });
    }

    Ok(DocumentSelection {
        anchor,
        end,
        fragments,
    })
}

/// Margin exclusions for one page, as inclusive character ranges.
#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct PageMarginExclusions {
    pub pages: Vec<(PageIndex, Vec<ExcludedRange>)>,
}

impl PageMarginExclusions {
    pub fn for_page(&self, page: PageIndex) -> &[ExcludedRange] {
        self.pages
            .iter()
            .find(|(candidate, _)| *candidate == page)
            .map(|(_, ranges)| ranges.as_slice())
            .unwrap_or(&[])
    }

    pub fn is_empty(&self) -> bool {
        self.pages.iter().all(|(_, ranges)| ranges.is_empty())
    }
}

/// Apply margin exclusions to a cross-page selection.
///
/// A single-page selection is returned unchanged: this feature must not alter the existing
/// page-local selection semantics. On a cross-page selection every excluded line is removed
/// except the line that holds the anchor (on the anchor page) or the end (on the end page) —
/// the reader explicitly dragged through that line.
pub fn apply_margin_exclusions(
    selection: &mut DocumentSelection,
    exclusions: &PageMarginExclusions,
) {
    if selection.is_single_page() {
        return;
    }
    for fragment in &mut selection.fragments {
        let endpoint_index = if fragment.page == selection.anchor.page {
            Some(selection.anchor.index)
        } else if fragment.page == selection.end.page {
            Some(selection.end.index)
        } else {
            None
        };
        let mut clipped: Vec<ExcludedRange> = Vec::new();
        for range in exclusions.for_page(fragment.page) {
            let start = range.start.max(fragment.start);
            let end = range.end.min(fragment.end);
            if start > end {
                continue;
            }
            if let Some(index) = endpoint_index
                && index >= start
                && index <= end
            {
                // The drag started or ended here: keep that endpoint line.
                continue;
            }
            clipped.push(ExcludedRange { start, end });
        }
        clipped.sort_unstable();
        let mut merged: Vec<ExcludedRange> = Vec::with_capacity(clipped.len());
        for range in clipped {
            match merged.last_mut() {
                Some(previous) if range.start <= previous.end.saturating_add(1) => {
                    previous.end = previous.end.max(range.end);
                }
                _ => merged.push(range),
            }
        }
        fragment.excluded = merged;
    }
}

/// Assemble the clipboard text for a document selection.
///
/// Each fragment contributes the exact characters of its runs (line-number gutter glyphs and
/// excluded margin lines removed), with the existing discretionary-hyphen normalization applied
/// per page. Pages are joined with a single `\n`; a page that already ends with a newline does
/// not get a second separator, so no character is duplicated and none is dropped.
pub fn assemble_copy_text(
    selection: &DocumentSelection,
    pages: &[SelectionTextPage],
) -> Result<String, SelectionBuildError> {
    let refs: Vec<&SelectionTextPage> = pages.iter().collect();
    assemble_copy_text_from_refs(selection, &refs)
}

/// [`assemble_copy_text`] over borrowed pages, for callers that hold them behind a cache.
pub fn assemble_copy_text_from_refs(
    selection: &DocumentSelection,
    pages: &[&SelectionTextPage],
) -> Result<String, SelectionBuildError> {
    let mut by_page: BTreeMap<PageIndex, &SelectionTextPage> = BTreeMap::new();
    for page in pages {
        by_page.insert(page.page(), page);
    }
    let mut output = String::new();
    for fragment in &selection.fragments {
        let page = by_page
            .get(&fragment.page)
            .ok_or(SelectionBuildError::MissingTextPage(fragment.page))?;
        let char_count = u32::try_from(page.chars().len())
            .map_err(|_| SelectionBuildError::PageTooLarge(fragment.page))?;
        if fragment.end >= char_count {
            return Err(SelectionBuildError::FragmentOutOfRange {
                page: fragment.page,
                start: fragment.start,
                end: fragment.end,
                char_count,
            });
        }
        let raw = page.string_in_range_excluding(fragment.start, fragment.end, &fragment.excluded);
        let text = crate::selection::normalize_copied_text(&raw);
        if text.is_empty() {
            continue;
        }
        if !output.is_empty() && !output.ends_with('\n') && !text.starts_with('\n') {
            output.push('\n');
        }
        output.push_str(&text);
    }
    Ok(output)
}

/// Assemble clipboard text for a selection derived from annotation quads.
///
/// The runs inside a fragment are separate annotation regions, so they are joined with a
/// newline; this keeps line breaks visible when a PDF highlight has one quad per line or column.
/// Characters inside the excluded gaps are never copied. Fragments are joined by the same
/// single-newline page rule as [`assemble_copy_text_from_refs`].
pub fn assemble_marked_text_from_refs(
    selection: &DocumentSelection,
    pages: &[&SelectionTextPage],
) -> Result<String, SelectionBuildError> {
    let mut by_page: BTreeMap<PageIndex, &SelectionTextPage> = BTreeMap::new();
    for page in pages {
        by_page.insert(page.page(), page);
    }
    let mut output = String::new();
    for fragment in &selection.fragments {
        let page = by_page
            .get(&fragment.page)
            .ok_or(SelectionBuildError::MissingTextPage(fragment.page))?;
        let char_count = u32::try_from(page.chars().len())
            .map_err(|_| SelectionBuildError::PageTooLarge(fragment.page))?;
        if fragment.start > fragment.end || fragment.end >= char_count {
            return Err(SelectionBuildError::FragmentOutOfRange {
                page: fragment.page,
                start: fragment.start,
                end: fragment.end,
                char_count,
            });
        }
        let text = fragment
            .text_runs()
            .into_iter()
            .map(|(start, end)| page.string_in_range(start, end))
            .collect::<Vec<_>>()
            .join("\n");
        let text = crate::selection::normalize_copied_text(&text);
        if text.is_empty() {
            continue;
        }
        if !output.is_empty() && !output.ends_with('\n') && !text.starts_with('\n') {
            output.push('\n');
        }
        output.push_str(&text);
    }
    Ok(output)
}

/// One visual line considered as a running-header/footer candidate.
#[derive(Clone, Debug)]
struct MarginCandidate {
    zone: MarginZone,
    /// Character indices of the line's stops, inclusive.
    start: u32,
    end: u32,
    signature: Option<String>,
    /// Distance from the page's text top (top zone) or text bottom (bottom zone) as a fraction
    /// of the text height.
    y_fraction: f64,
    /// Distance from the text left edge as a fraction of the text width.
    x_fraction: f64,
    /// Whether this line belongs to the outer top/bottom text-margin block: the consecutive
    /// edge lines above/below the first gap of at least `MARGIN_ISOLATION_LINE_HEIGHTS` line
    /// heights. Only this block may contribute a running header/footer.
    in_margin_block: bool,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq, PartialOrd, Ord)]
pub enum MarginZone {
    Top,
    Bottom,
}

/// The document-wide evidence a margin model was built from.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum MarginEvidence {
    /// At least one repeated line text was found.
    RepeatedText,
    /// No text repeats, but an isolated line repeats its position across pages.
    RepeatedPosition,
    /// Neither repeated text nor repeated isolated position was found. Only the page-local
    /// text-margin-bounds fallback applies.
    TextMarginBounds,
    /// Not enough readable pages to say anything; no margin line is excluded.
    Unavailable,
}

impl MarginEvidence {
    pub fn as_str(self) -> &'static str {
        match self {
            Self::RepeatedText => "repeated-text",
            Self::RepeatedPosition => "repeated-position",
            Self::TextMarginBounds => "text-margin-bounds",
            Self::Unavailable => "unavailable",
        }
    }
}

/// One repeated margin pattern: a signature (for repeated text) and a relative position.
#[derive(Clone, Debug, PartialEq)]
pub struct MarginPattern {
    pub zone: MarginZone,
    pub signature: Option<String>,
    pub y_fraction: f64,
    pub x_fraction: f64,
}

/// Document-wide running header/footer geometry, cached per document by the FFI layer.
#[derive(Clone, Debug, PartialEq)]
pub struct MarginModel {
    pub evidence: MarginEvidence,
    pub sample_pages: u32,
    pub patterns: Vec<MarginPattern>,
}

impl MarginModel {
    pub fn unavailable() -> Self {
        Self {
            evidence: MarginEvidence::Unavailable,
            sample_pages: 0,
            patterns: Vec::new(),
        }
    }
}

/// Detect the document-wide running header/footer patterns.
///
/// `pages` are the sampled pages in any order. Each page's own line decomposition is the only
/// input; no text is compared against a literal. The result is deterministic for a given list of
/// pages (the order of `pages` does not matter).
pub fn detect_margin_model(pages: &[SelectionTextPage]) -> MarginModel {
    // One entry per page: a duplicated page must not count as a second observation of its own
    // header and lower the repetition threshold.
    let mut unique: BTreeMap<PageIndex, &SelectionTextPage> = BTreeMap::new();
    for page in pages {
        unique.insert(page.page(), page);
    }
    let mut candidates: Vec<(PageIndex, Vec<MarginCandidate>, f64)> = Vec::new();
    for page in unique.values() {
        let Some((page_candidates, median_height)) = page_margin_candidates(page) else {
            continue;
        };
        candidates.push((page.page(), page_candidates, median_height));
    }
    let sample_pages = lyra_reader_core::saturating_u32(candidates.len());
    if candidates.len() < 2 {
        return MarginModel {
            evidence: MarginEvidence::Unavailable,
            sample_pages,
            patterns: Vec::new(),
        };
    }
    let required = required_repetition(candidates.len());

    // Group repeated line text by zone and signature. BTreeMap keeps the result deterministic.
    let mut text_groups: BTreeMap<(MarginZone, String), Vec<(f64, f64)>> = BTreeMap::new();
    for (_, page_candidates, _) in &candidates {
        for candidate in page_candidates {
            if let Some(signature) = &candidate.signature {
                text_groups
                    .entry((candidate.zone, signature.clone()))
                    .or_default()
                    .push((candidate.y_fraction, candidate.x_fraction));
            }
        }
    }
    let mut patterns = Vec::new();
    for ((zone, signature), positions) in text_groups {
        if positions.len() < required {
            continue;
        }
        if let Some((y, x)) =
            stable_position(&positions, MARGIN_TEXT_Y_TOLERANCE, MARGIN_X_TOLERANCE)
        {
            patterns.push(MarginPattern {
                zone,
                signature: Some(signature),
                y_fraction: y,
                x_fraction: x,
            });
        }
    }
    if !patterns.is_empty() {
        return MarginModel {
            evidence: MarginEvidence::RepeatedText,
            sample_pages,
            patterns,
        };
    }

    // No repeated text. Try an isolated outer line at the same position on enough pages.
    let mut position_groups: BTreeMap<(MarginZone, i64), Vec<(f64, f64)>> = BTreeMap::new();
    for (_, page_candidates, _) in &candidates {
        for candidate in page_candidates {
            if !candidate.in_margin_block {
                continue;
            }
            let key = (
                candidate.zone,
                (candidate.y_fraction * 100.0).round() as i64,
            );
            position_groups
                .entry(key)
                .or_default()
                .push((candidate.y_fraction, candidate.x_fraction));
        }
    }
    let mut positional = Vec::new();
    for ((zone, _), positions) in position_groups {
        if positions.len() < required {
            continue;
        }
        if let Some((y, x)) =
            stable_position(&positions, MARGIN_POSITION_Y_TOLERANCE, MARGIN_X_TOLERANCE)
        {
            positional.push(MarginPattern {
                zone,
                signature: None,
                y_fraction: y,
                x_fraction: x,
            });
        }
    }
    if !positional.is_empty() {
        return MarginModel {
            evidence: MarginEvidence::RepeatedPosition,
            sample_pages,
            patterns: positional,
        };
    }

    MarginModel {
        evidence: MarginEvidence::TextMarginBounds,
        sample_pages,
        patterns: Vec::new(),
    }
}

/// How many of `sample_pages` must agree before a line becomes a document-wide margin.
fn required_repetition(sample_pages: usize) -> usize {
    // Half the sampled pages, but at least two: one occurrence is not evidence.
    sample_pages.div_ceil(2).max(2)
}

/// Return the median position when every occurrence is inside both tolerances.
fn stable_position(
    positions: &[(f64, f64)],
    y_tolerance: f64,
    x_tolerance: f64,
) -> Option<(f64, f64)> {
    let first = positions.first()?;
    let (mut min_y, mut max_y) = (first.0, first.0);
    let (mut min_x, mut max_x) = (first.1, first.1);
    for (y, x) in positions {
        min_y = min_y.min(*y);
        max_y = max_y.max(*y);
        min_x = min_x.min(*x);
        max_x = max_x.max(*x);
    }
    if max_y - min_y > y_tolerance || max_x - min_x > x_tolerance {
        return None;
    }
    let mut ys: Vec<f64> = positions.iter().map(|(y, _)| *y).collect();
    let mut xs: Vec<f64> = positions.iter().map(|(_, x)| *x).collect();
    ys.sort_by(|a, b| a.total_cmp(b));
    xs.sort_by(|a, b| a.total_cmp(b));
    let mid = ys.len() / 2;
    let y = if ys.len().is_multiple_of(2) {
        (ys[mid - 1] + ys[mid]) / 2.0
    } else {
        ys[mid]
    };
    let x = if xs.len().is_multiple_of(2) {
        (xs[mid - 1] + xs[mid]) / 2.0
    } else {
        xs[mid]
    };
    Some((y, x))
}

/// The visible margin lines of one page under a model.
///
/// `RepeatedText` matches the normalized signature and relative position; `RepeatedPosition`
/// additionally requires the line to be isolated; `TextMarginBounds` applies the documented
/// page-local fallback; `Unavailable` excludes nothing.
pub fn margin_exclusions(model: &MarginModel, page: &SelectionTextPage) -> Vec<ExcludedRange> {
    if model.evidence == MarginEvidence::Unavailable {
        return Vec::new();
    }
    let Some((candidates, _)) = page_margin_candidates(page) else {
        return Vec::new();
    };
    let mut ranges = Vec::new();
    for candidate in candidates {
        let matched = match model.evidence {
            MarginEvidence::RepeatedText => model.patterns.iter().any(|pattern| {
                candidate.in_margin_block
                    && pattern.zone == candidate.zone
                    && pattern.signature.as_deref() == candidate.signature.as_deref()
                    && (candidate.y_fraction - pattern.y_fraction).abs() <= MARGIN_TEXT_Y_TOLERANCE
                    && (candidate.x_fraction - pattern.x_fraction).abs() <= MARGIN_X_TOLERANCE
            }),
            MarginEvidence::RepeatedPosition => {
                candidate.in_margin_block
                    && model.patterns.iter().any(|pattern| {
                        pattern.zone == candidate.zone
                            && (candidate.y_fraction - pattern.y_fraction).abs()
                                <= MARGIN_POSITION_Y_TOLERANCE
                            && (candidate.x_fraction - pattern.x_fraction).abs()
                                <= MARGIN_X_TOLERANCE
                    })
            }
            MarginEvidence::TextMarginBounds => candidate.in_margin_block,
            MarginEvidence::Unavailable => false,
        };
        if matched {
            // A footer is normally followed by its own newline. Excluding the glyphs but leaving
            // that newline would put a blank line between two page fragments (or a trailing
            // separator on the last page), so the line's own line ending goes with it.
            let mut end = candidate.end;
            while let Some(next) = page.chars().get(end as usize + 1) {
                if matches!(*next, 10 | 13) {
                    end = end.saturating_add(1);
                } else {
                    break;
                }
            }
            ranges.push(ExcludedRange {
                start: candidate.start,
                end,
            });
        }
    }
    ranges.sort_unstable();
    let mut merged: Vec<ExcludedRange> = Vec::with_capacity(ranges.len());
    for range in ranges {
        match merged.last_mut() {
            Some(previous) if range.start <= previous.end.saturating_add(1) => {
                previous.end = previous.end.max(range.end);
            }
            _ => merged.push(range),
        }
    }
    merged
}

/// Per-page margin exclusion ranges for the supplied pages (the middle pages of a selection).
pub fn margin_exclusions_for_pages(
    model: &MarginModel,
    pages: &[&SelectionTextPage],
) -> PageMarginExclusions {
    let mut result = PageMarginExclusions::default();
    for page in pages {
        let ranges = margin_exclusions(model, page);
        if !ranges.is_empty() {
            result.pages.push((page.page(), ranges));
        }
    }
    result
}

/// Decide whether a top/bottom line's spelling can be a running header/footer signature.
pub fn normalize_margin_signature(text: &str) -> Option<String> {
    let mut output = String::new();
    let mut letters = 0usize;
    for character in text.chars().flat_map(char::to_lowercase) {
        if character.is_alphabetic() {
            output.push(character);
            letters += 1;
        } else if character.is_numeric() {
            output.push('#');
        }
        // Punctuation, separators and whitespace are dropped: a running head
        // "Journal of Examples · 12" and "Journal of Examples · 13" must agree.
    }
    if letters == 0
        || output.chars().count() < MIN_MARGIN_SIGNATURE_CHARS
        || output.chars().count() > MAX_MARGIN_SIGNATURE_CHARS
    {
        return None;
    }
    Some(output)
}

fn median(values: &mut [f64]) -> Option<f64> {
    if values.is_empty() {
        return None;
    }
    values.sort_by(|a, b| a.total_cmp(b));
    let mid = values.len() / 2;
    Some(if values.len().is_multiple_of(2) {
        (values[mid - 1] + values[mid]) / 2.0
    } else {
        values[mid]
    })
}

fn line_text(page: &SelectionTextPage, line: &SelectionLine) -> String {
    let (Some(first), Some(last)) = (line.stops.first(), line.stops.last()) else {
        return String::new();
    };
    if first.index > last.index {
        return String::new();
    }
    let chars = page.chars();
    let start = first.index as usize;
    let end = (last.index as usize).min(chars.len().saturating_sub(1));
    if start > end || start >= chars.len() {
        return String::new();
    }
    chars[start..=end]
        .iter()
        .filter_map(|scalar| char::from_u32(*scalar))
        .collect()
}

/// The margin candidates of one page, and the median line height they were measured against.
fn page_margin_candidates(page: &SelectionTextPage) -> Option<(Vec<MarginCandidate>, f64)> {
    let lines = page.layout().lines();
    if lines.len() < 2 {
        return None;
    }
    let mut bounds: Option<Rect> = None;
    let mut heights: Vec<f64> = Vec::with_capacity(lines.len());
    for line in lines {
        if line.stops.is_empty()
            || !line.bounds.size.height.is_finite()
            || line.bounds.size.height <= 0.0
        {
            continue;
        }
        bounds = Some(match bounds {
            Some(current) => current.union(line.bounds),
            None => line.bounds,
        });
        heights.push(line.bounds.size.height);
    }
    let bounds = bounds?;
    let median_height = median(&mut heights)?;
    if !median_height.is_finite()
        || median_height <= 0.0
        || !bounds.size.height.is_finite()
        || bounds.size.height <= 0.0
        || !bounds.size.width.is_finite()
        || bounds.size.width <= 0.0
    {
        return None;
    }
    let gap_threshold =
        (median_height * MARGIN_ISOLATION_LINE_HEIGHTS).max(MARGIN_ISOLATION_POINTS);
    let candidate_band = (bounds.size.height * MARGIN_CANDIDATE_BAND_FRACTION)
        .max(median_height * MARGIN_BAND_LINE_HEIGHTS);

    // Line indices sorted by vertical position, with the emission order as a stable tie-break.
    let mut ordered: Vec<usize> = (0..lines.len())
        .filter(|index| !lines[*index].stops.is_empty() && lines[*index].bounds.size.height > 0.0)
        .collect();
    ordered.sort_by(|a, b| {
        lines[*a]
            .bounds
            .min_y()
            .total_cmp(&lines[*b].bounds.min_y())
            .then_with(|| {
                lines[*a]
                    .bounds
                    .min_x()
                    .total_cmp(&lines[*b].bounds.min_x())
            })
            .then_with(|| a.cmp(b))
    });

    // The outer margin block is the consecutive run of edge lines above the first large
    // vertical gap (and the symmetric run below the last one), bounded to the few outermost
    // lines and to the edge band. A repeated body line immediately below a running header is
    // outside it, which is what stops "Page 2 opening body line..." from being treated as a
    // header merely because the page number changed and the rest of the words repeat. The
    // bound also keeps a page without a header from treating its whole body as a top block
    // because the only large gap is the one before the footer.
    let mut top_block_end: Option<usize> = None;
    for index in 0..ordered.len().saturating_sub(1) {
        let gap = lines[ordered[index + 1]].bounds.min_y() - lines[ordered[index]].bounds.max_y();
        if gap >= gap_threshold
            && index < MAX_MARGIN_LINES_PER_ZONE
            && lines[ordered[index]].bounds.max_y() - bounds.min_y() <= candidate_band
        {
            top_block_end = Some(index);
            break;
        }
    }
    let mut bottom_block_start: Option<usize> = None;
    for index in (0..ordered.len().saturating_sub(1)).rev() {
        let gap = lines[ordered[index + 1]].bounds.min_y() - lines[ordered[index]].bounds.max_y();
        let block_length = ordered.len() - (index + 1);
        if gap >= gap_threshold
            && block_length <= MAX_MARGIN_LINES_PER_ZONE
            && bounds.max_y() - lines[ordered[index + 1]].bounds.min_y() <= candidate_band
        {
            bottom_block_start = Some(index + 1);
            break;
        }
    }

    let mut candidates = Vec::new();
    for (position, line_index) in ordered.iter().enumerate() {
        let line = &lines[*line_index];
        let in_top = top_block_end.is_some_and(|end| {
            position <= end && line.bounds.min_y() - bounds.min_y() <= candidate_band
        });
        let in_bottom = bottom_block_start.is_some_and(|start| {
            position >= start && bounds.max_y() - line.bounds.max_y() <= candidate_band
        });
        if !in_top && !in_bottom {
            continue;
        }
        let zone = if in_top {
            MarginZone::Top
        } else {
            MarginZone::Bottom
        };
        if candidates
            .iter()
            .filter(|candidate: &&MarginCandidate| candidate.zone == zone)
            .count()
            >= MAX_MARGIN_LINES_PER_ZONE
        {
            continue;
        }
        let (Some(first), Some(last)) = (line.stops.first(), line.stops.last()) else {
            continue;
        };
        let y_fraction = match zone {
            MarginZone::Top => (line.bounds.min_y() - bounds.min_y()) / bounds.size.height,
            MarginZone::Bottom => (bounds.max_y() - line.bounds.max_y()) / bounds.size.height,
        };
        let x_fraction = (line.bounds.min_x() - bounds.min_x()) / bounds.size.width;
        candidates.push(MarginCandidate {
            zone,
            start: first.index,
            end: last.index,
            signature: normalize_margin_signature(&line_text(page, line)),
            y_fraction,
            x_fraction,
            in_margin_block: true,
        });
        if candidates.len() >= MAX_MARGIN_LINES_PER_ZONE * 2 {
            break;
        }
    }
    Some((candidates, median_height))
}

/// Clamp a hit test to the nearest character when the pointer is outside the text block.
///
/// Used by a drag that leaves the page vertically (select to the first/last line) or
/// horizontally (select to the nearest character in the line). The ordinary hit test keeps its
/// exact rules; this is only the extension path's answer when that test returns `None`.
pub fn clamped_char_index(layout: &crate::selection::SelectionLayout, point: Point) -> Option<u32> {
    if let Some(index) = layout.char_index_at(point, true) {
        return Some(index);
    }
    let mut nearest: Option<(&SelectionLine, f64)> = None;
    for line in layout.lines() {
        let dx = (line.bounds.min_x() - point.x)
            .max(point.x - line.bounds.max_x())
            .max(0.0);
        let dy = (line.bounds.min_y() - point.y)
            .max(point.y - line.bounds.max_y())
            .max(0.0);
        let distance = dx * dx + dy * dy;
        if nearest.is_none_or(|(_, best)| distance < best) {
            nearest = Some((line, distance));
        }
    }
    let (line, _) = nearest?;
    let first = line.stops.first()?;
    let last = line.stops.last()?;
    if point.y < line.bounds.min_y() + line.bounds.size.height * 0.5 {
        Some(first.index)
    } else {
        Some(last.index)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::{CharBox, SelectionTextPage, TextPage};
    use lyra_reader_core::Point;

    struct LineSpec {
        x: f64,
        y: f64,
        text: &'static str,
        size: f64,
    }

    fn build_page(page: u32, lines: &[LineSpec]) -> SelectionTextPage {
        let mut chars = Vec::new();
        for line in lines {
            let mut x = line.x;
            for character in line.text.chars() {
                if character == ' ' {
                    chars.push(CharBox {
                        rect: Rect::new(x, line.y, line.size * 0.25, line.size),
                        origin: Point::new(x, line.y),
                        unicode: u32::from(character),
                        font_size: line.size,
                        logical_order: 0,
                    });
                    x += line.size * 0.25;
                    continue;
                }
                let width = line.size * 0.5;
                chars.push(CharBox {
                    rect: Rect::new(x, line.y, width, line.size),
                    origin: Point::new(x, line.y),
                    unicode: u32::from(character),
                    font_size: line.size,
                    logical_order: 0,
                });
                x += width;
            }
            chars.push(CharBox {
                rect: Rect::new(x, line.y, 0.0, line.size),
                origin: Point::new(x, line.y),
                unicode: 10,
                font_size: line.size,
                logical_order: 0,
            });
        }
        SelectionTextPage::new(TextPage {
            page: PageIndex(page),
            chars,
            blocks: Vec::new(),
            text: String::new(),
            is_generated: false,
            has_unicode_map_error: false,
        })
    }

    /// Three body lines starting at y=90, then a footer at y=820.
    fn plain_page(page: u32, body: &'static [&'static str]) -> SelectionTextPage {
        let mut lines = Vec::new();
        for (index, text) in body.iter().enumerate() {
            lines.push(LineSpec {
                x: 40.0,
                y: 90.0 + index as f64 * 14.0,
                text,
                size: 10.0,
            });
        }
        lines.push(LineSpec {
            x: 40.0,
            y: 820.0,
            text: "Journal of Examples 12",
            size: 8.0,
        });
        build_page(page, &lines)
    }

    fn extents(pages: &[&SelectionTextPage]) -> Vec<PageExtent> {
        pages
            .iter()
            .map(|page| PageExtent {
                page: page.page(),
                char_count: lyra_reader_core::saturating_u32(page.chars().len()),
            })
            .collect()
    }

    fn line_range(page: &SelectionTextPage, line_index: usize) -> (u32, u32) {
        let line = &page.layout().lines()[line_index];
        (
            line.stops.first().unwrap().index,
            line.stops.last().unwrap().index,
        )
    }

    #[test]
    fn annotation_boxes_record_gaps_and_marked_text_keeps_line_breaks() {
        let page = plain_page(0, &["alpha one", "alpha two"]);
        let (first, _) = line_range(&page, 0);
        let (second, _) = line_range(&page, 1);
        let mut boxes = page.layout().selection_rects(first, first + 4);
        boxes.extend(page.layout().selection_rects(second, second + 4));
        boxes.reverse();
        let selection = selection_from_boxes(&page, &boxes).expect("two quads select text");
        assert_eq!(selection.fragments.len(), 1);
        let fragment = &selection.fragments[0];
        assert_eq!((fragment.start, fragment.end), (first, second + 4));
        assert_eq!(
            fragment.excluded,
            [ExcludedRange {
                start: first + 5,
                end: second - 1,
            }]
        );
        let text = assemble_marked_text_from_refs(&selection, &[&page]).expect("marked text");
        assert_eq!(text, "alpha\nalpha");
        assert!(selection_from_boxes(&page, &[Rect::new(-100.0, -100.0, 1.0, 1.0)]).is_none());
    }

    #[test]
    fn forward_and_backward_drags_produce_the_same_ordered_fragments() {
        let pages = [
            plain_page(0, &["alpha one", "alpha two"]),
            plain_page(1, &["beta one", "beta two"]),
        ];
        let extents = extents(&[&pages[0], &pages[1]]);
        let (a_start, a_end) = line_range(&pages[0], 0);
        let (_, b_end) = line_range(&pages[1], 1);
        let forward = build_document_selection(
            SelectionEndpoint::new(PageIndex(0), a_start + 2),
            SelectionEndpoint::new(PageIndex(1), b_end),
            &extents,
        )
        .expect("forward selection");
        let backward = build_document_selection(
            SelectionEndpoint::new(PageIndex(1), b_end),
            SelectionEndpoint::new(PageIndex(0), a_start + 2),
            &extents,
        )
        .expect("backward selection");
        assert_eq!(forward.fragments.len(), 2);
        assert_eq!(forward.fragments, backward.fragments);
        assert_eq!(forward.fragments[0].page, PageIndex(0));
        assert_eq!(forward.fragments[1].page, PageIndex(1));
        assert_eq!(forward.fragments[0].start, a_start + 2);
        assert_eq!(
            forward.fragments[0].end,
            u32::try_from(pages[0].chars().len()).expect("page length") - 1
        );
        assert_eq!(forward.fragments[1].start, 0);
        assert_eq!(forward.fragments[1].end, b_end);
        assert_ne!(forward.anchor, backward.anchor);
        let _ = a_end;
    }

    #[test]
    fn single_page_selection_is_unchanged_by_margin_exclusions() {
        let page = plain_page(0, &["alpha one", "alpha two"]);
        let extents = extents(&[&page]);
        let (start, end) = line_range(&page, 0);
        let mut selection = build_document_selection(
            SelectionEndpoint::new(PageIndex(0), start),
            SelectionEndpoint::new(PageIndex(0), end),
            &extents,
        )
        .expect("selection");
        let model = detect_margin_model(std::slice::from_ref(&page));
        let exclusions = margin_exclusions_for_pages(&model, &[&page]);
        apply_margin_exclusions(&mut selection, &exclusions);
        assert!(selection.fragments[0].excluded.is_empty());
        assert_eq!(selection.fragments[0].text_runs(), vec![(start, end)]);
    }

    #[test]
    fn repeated_footer_is_excluded_from_the_middle_page_only() {
        let pages = [
            plain_page(0, &["alpha one", "alpha two", "alpha three"]),
            plain_page(1, &["beta one", "beta two", "beta three"]),
            plain_page(2, &["gamma one", "gamma two", "gamma three"]),
        ];
        let model = detect_margin_model(&[pages[0].clone(), pages[1].clone(), pages[2].clone()]);
        assert_eq!(model.evidence, MarginEvidence::RepeatedText);
        let exclusions = margin_exclusions_for_pages(&model, &[&pages[0], &pages[1], &pages[2]]);
        let all = extents(&[&pages[0], &pages[1], &pages[2]]);
        let (first_start, _) = line_range(&pages[0], 0);
        let (_, last_end) = line_range(&pages[2], 2);
        let mut selection = build_document_selection(
            SelectionEndpoint::new(PageIndex(0), first_start),
            SelectionEndpoint::new(PageIndex(2), last_end),
            &all,
        )
        .expect("selection");
        apply_margin_exclusions(&mut selection, &exclusions);
        // Every page's footer is a repeated margin line, so all three fragments exclude it.
        let footer = pages[1].layout().lines().last().expect("footer").clone();
        let footer_range = (
            footer.stops.first().unwrap().index,
            footer.stops.last().unwrap().index,
        );
        let middle = &selection.fragments[1];
        assert!(
            middle
                .excluded
                .iter()
                .any(|range| range.start <= footer_range.0 && range.end >= footer_range.1)
        );
        // The copied text must not contain the footer or the page number.
        let text = assemble_copy_text(
            &selection,
            &[pages[0].clone(), pages[1].clone(), pages[2].clone()],
        )
        .expect("copy text");
        assert!(!text.contains("Journal of Examples"), "{text}");
        assert!(text.contains("beta three"), "{text}");
        assert!(text.contains("alpha three"), "{text}");
        assert!(text.contains("gamma three"), "{text}");
        // Exactly one newline between page fragments: the footer's own newline is excluded
        // together with its text, so no double separator appears.
        assert!(!text.contains("\n\n"), "{text:?}");
    }

    #[test]
    fn endpoint_inside_a_footer_keeps_that_footer_line() {
        let pages = [
            plain_page(0, &["alpha one", "alpha two"]),
            plain_page(1, &["beta one", "beta two"]),
            plain_page(2, &["gamma one", "gamma two"]),
        ];
        let model = detect_margin_model(&[pages[0].clone(), pages[1].clone(), pages[2].clone()]);
        let exclusions = margin_exclusions_for_pages(&model, &[&pages[0], &pages[1], &pages[2]]);
        let all = extents(&[&pages[0], &pages[1], &pages[2]]);
        let (first_start, _) = line_range(&pages[0], 0);
        let (footer_start, footer_end) = line_range(&pages[2], 2);
        let mut selection = build_document_selection(
            SelectionEndpoint::new(PageIndex(0), first_start),
            SelectionEndpoint::new(PageIndex(2), footer_end),
            &all,
        )
        .expect("selection");
        apply_margin_exclusions(&mut selection, &exclusions);
        let text = assemble_copy_text(
            &selection,
            &[pages[0].clone(), pages[1].clone(), pages[2].clone()],
        )
        .expect("copy text");
        // The drag ended in the footer, so the endpoint line is kept.
        assert!(text.contains("Journal of Examples"), "{text}");
        assert!(selection.fragments[2].contains(footer_end));
        assert!(selection.fragments[2].contains(footer_start));
    }

    #[test]
    fn two_column_page_selects_only_the_dragged_column_lines() {
        let mut lines = Vec::new();
        for index in 0..3 {
            lines.push(LineSpec {
                x: 40.0,
                y: 90.0 + index as f64 * 14.0,
                text: "left col",
                size: 10.0,
            });
        }
        for index in 0..3 {
            lines.push(LineSpec {
                x: 310.0,
                y: 90.0 + index as f64 * 14.0,
                text: "right col",
                size: 10.0,
            });
        }
        lines.push(LineSpec {
            x: 40.0,
            y: 820.0,
            text: "Journal of Examples 12",
            size: 8.0,
        });
        let page = build_page(0, &lines);
        let (left_start, _) = line_range(&page, 0);
        let (_, right_end) = line_range(&page, 5);
        let extents = extents(&[&page]);
        let selection = build_document_selection(
            SelectionEndpoint::new(PageIndex(0), left_start),
            SelectionEndpoint::new(PageIndex(0), right_end),
            &extents,
        )
        .expect("selection");
        let text = assemble_copy_text(&selection, std::slice::from_ref(&page)).expect("copy text");
        assert!(text.contains("left col"), "{text}");
        assert!(text.contains("right col"), "{text}");
        // The selection is a span: the cross-column whole-span behaviour is deliberately kept
        // (docs/24), so the characters between the columns are included as before.
        let runs = selection.fragments[0].text_runs();
        assert_eq!(runs, vec![(left_start, right_end)]);
    }

    #[test]
    fn text_margin_fallback_keeps_normal_body_lines() {
        // No repeated text and no repeated isolated position: every page has a different first
        // line, normal line spacing and a different footer. The fallback must not classify the
        // body's first line as a header.
        let page_a = build_page(
            0,
            &[
                LineSpec {
                    x: 40.0,
                    y: 90.0,
                    text: "unique opening a",
                    size: 10.0,
                },
                LineSpec {
                    x: 40.0,
                    y: 104.0,
                    text: "body a",
                    size: 10.0,
                },
                LineSpec {
                    x: 40.0,
                    y: 118.0,
                    text: "more a",
                    size: 10.0,
                },
                LineSpec {
                    x: 40.0,
                    y: 132.0,
                    text: "end a",
                    size: 10.0,
                },
                LineSpec {
                    x: 40.0,
                    y: 830.0,
                    text: "footnote a",
                    size: 8.0,
                },
            ],
        );
        let page_b = build_page(
            1,
            &[
                LineSpec {
                    x: 40.0,
                    y: 90.0,
                    text: "unique opening b",
                    size: 10.0,
                },
                LineSpec {
                    x: 40.0,
                    y: 104.0,
                    text: "body b",
                    size: 10.0,
                },
                LineSpec {
                    x: 40.0,
                    y: 118.0,
                    text: "more b",
                    size: 10.0,
                },
                LineSpec {
                    x: 40.0,
                    y: 132.0,
                    text: "end b",
                    size: 10.0,
                },
                LineSpec {
                    x: 40.0,
                    y: 822.0,
                    text: "footnote b",
                    size: 8.0,
                },
            ],
        );
        let model = detect_margin_model(&[page_a.clone(), page_b.clone()]);
        let exclusions = margin_exclusions_for_pages(&model, &[&page_a, &page_b]);
        // The body's first line is not isolated from the second, so it must stay selectable
        // even under the fallback.
        let first_line = &page_a.layout().lines()[0];
        let range = (
            first_line.stops.first().unwrap().index,
            first_line.stops.last().unwrap().index,
        );
        assert!(
            !exclusions
                .for_page(PageIndex(0))
                .iter()
                .any(|excluded| { excluded.start <= range.1 && excluded.end >= range.0 }),
            "{exclusions:?}"
        );
    }

    #[test]
    fn document_without_repeated_margins_uses_geometry_only() {
        // Four body lines with ordinary spacing, different on every page, and no isolated
        // outer line. There is no repetition evidence, so the model falls back to the page's
        // text-margin bounds and must still find nothing to exclude.
        let mut pages = Vec::new();
        for page in 0..3u32 {
            let mut lines = Vec::new();
            let texts: [&'static str; 4] = match page {
                0 => ["opening a", "second a", "third a", "fourth a"],
                1 => ["opening b", "second b", "third b", "fourth b"],
                _ => ["opening c", "second c", "third c", "fourth c"],
            };
            for (index, text) in texts.iter().enumerate() {
                lines.push(LineSpec {
                    x: 40.0,
                    y: 90.0 + index as f64 * 14.0,
                    text,
                    size: 10.0,
                });
            }
            pages.push(build_page(page, &lines));
        }
        let model = detect_margin_model(&pages);
        assert_eq!(model.evidence, MarginEvidence::TextMarginBounds);
        for page in &pages {
            assert!(
                margin_exclusions(&model, page).is_empty(),
                "page {}",
                page.page().0
            );
        }
    }

    #[test]
    fn repeated_body_lines_below_a_header_are_not_margin_lines() {
        // Mirrors the committed running-headers fixture: the body's first two lines repeat
        // across pages except for the page number, and they sit close below the header. They
        // must stay selectable; only the header and the page-number footer are margins.
        let mut pages = Vec::new();
        for page in 1..=3u32 {
            let opening = match page {
                1 => "Page 1 opening body line for the cross-page selection.",
                2 => "Page 2 opening body line for the cross-page selection.",
                _ => "Page 3 opening body line for the cross-page selection.",
            };
            let second = match page {
                1 => "Page 1 second body line remains selectable.",
                2 => "Page 2 second body line remains selectable.",
                _ => "Page 3 second body line remains selectable.",
            };
            let third = match page {
                1 => "Page 1 third body line ends the middle paragraph.",
                2 => "Page 2 third body line ends the middle paragraph.",
                _ => "Page 3 third body line ends the middle paragraph.",
            };
            let lines = vec![
                LineSpec {
                    x: 60.0,
                    y: 40.0,
                    text: "Journal of Synthetic Selection",
                    size: 8.0,
                },
                LineSpec {
                    x: 60.0,
                    y: 110.0,
                    text: opening,
                    size: 10.0,
                },
                LineSpec {
                    x: 60.0,
                    y: 124.0,
                    text: second,
                    size: 10.0,
                },
                LineSpec {
                    x: 60.0,
                    y: 138.0,
                    text: third,
                    size: 10.0,
                },
                LineSpec {
                    x: 280.0,
                    y: 800.0,
                    text: "Page 1",
                    size: 8.0,
                },
            ];
            pages.push(build_page(page - 1, &lines));
        }
        let model = detect_margin_model(&pages);
        assert!(
            matches!(
                model.evidence,
                MarginEvidence::RepeatedText | MarginEvidence::RepeatedPosition
            ),
            "{model:?}"
        );
        let exclusions = margin_exclusions_for_pages(&model, &[&pages[0], &pages[1], &pages[2]]);
        let opening = &pages[1].layout().lines()[1];
        let range = (
            opening.stops.first().unwrap().index,
            opening.stops.last().unwrap().index,
        );
        assert!(
            !exclusions
                .for_page(PageIndex(1))
                .iter()
                .any(|excluded| { excluded.start <= range.1 && excluded.end >= range.0 }),
            "{exclusions:?}"
        );
        // The header line itself is excluded.
        let header = &pages[1].layout().lines()[0];
        let header_range = (
            header.stops.first().unwrap().index,
            header.stops.last().unwrap().index,
        );
        assert!(
            exclusions.for_page(PageIndex(1)).iter().any(|excluded| {
                excluded.start <= header_range.0 && excluded.end >= header_range.1
            }),
            "{exclusions:?}"
        );
    }

    #[test]
    fn text_runs_splits_around_a_middle_exclusion() {
        let fragment = SelectionFragment {
            page: PageIndex(0),
            start: 5,
            end: 20,
            excluded: vec![ExcludedRange { start: 10, end: 12 }],
        };
        assert_eq!(fragment.text_runs(), vec![(5, 9), (13, 20)]);
        assert!(!fragment.contains(11));
        assert!(fragment.contains(13));
    }

    #[test]
    fn clamped_hit_test_selects_the_page_edge_line() {
        let page = build_page(
            0,
            &[
                LineSpec {
                    x: 40.0,
                    y: 90.0,
                    text: "alpha one",
                    size: 10.0,
                },
                LineSpec {
                    x: 40.0,
                    y: 104.0,
                    text: "alpha two",
                    size: 10.0,
                },
                LineSpec {
                    x: 40.0,
                    y: 118.0,
                    text: "alpha three",
                    size: 10.0,
                },
            ],
        );
        let (first, _) = line_range(&page, 0);
        let (_, last) = line_range(&page, 2);
        // Far above the text block: the first line's first character.
        assert_eq!(
            clamped_char_index(page.layout(), Point::new(200.0, -500.0)),
            Some(first)
        );
        // Far below: the last line's last character.
        assert_eq!(
            clamped_char_index(page.layout(), Point::new(200.0, 5_000.0)),
            Some(last)
        );
    }

    #[test]
    fn signature_normalization_ignores_page_numbers_and_punctuation() {
        assert_eq!(
            normalize_margin_signature("Journal of Examples · 12").as_deref(),
            Some("journalofexamples##")
        );
        assert_eq!(normalize_margin_signature("12"), None);
        assert_eq!(normalize_margin_signature("•"), None);
    }

    #[test]
    fn out_of_range_endpoints_are_errors_not_silent_clamps() {
        let page = plain_page(0, &["alpha one", "alpha two"]);
        let extents = extents(&[&page]);
        let error = build_document_selection(
            SelectionEndpoint::new(PageIndex(0), 0),
            SelectionEndpoint::new(PageIndex(0), 10_000),
            &extents,
        )
        .expect_err("out of range");
        assert!(matches!(
            error,
            SelectionBuildError::EndpointOutOfRange { .. }
        ));
    }

    #[test]
    fn copy_text_has_no_missing_or_duplicated_characters() {
        let pages = [
            plain_page(0, &["alpha one", "alpha two"]),
            plain_page(1, &["beta one", "beta two"]),
        ];
        let all = extents(&[&pages[0], &pages[1]]);
        let (_, first_end) = line_range(&pages[0], 1);
        let (last_start, _) = line_range(&pages[1], 0);
        let selection = build_document_selection(
            SelectionEndpoint::new(PageIndex(0), 0),
            SelectionEndpoint::new(PageIndex(1), first_end.min(last_start)),
            &all,
        )
        .expect("selection");
        let text = assemble_copy_text(&selection, &[pages[0].clone(), pages[1].clone()])
            .expect("copy text");
        let first = pages[0].string_in_range(
            0,
            u32::try_from(pages[0].chars().len()).expect("page 0 length") - 1,
        );
        let second = pages[1].string_in_range(0, first_end.min(last_start));
        let separator = if first.ends_with('\n') || second.starts_with('\n') {
            ""
        } else {
            "\n"
        };
        assert_eq!(
            text,
            crate::selection::normalize_copied_text(&format!("{first}{separator}{second}"))
        );
    }

    #[test]
    fn partial_start_and_end_lines_copy_only_the_dragged_characters() {
        let pages = [
            plain_page(0, &["alpha one", "alpha two"]),
            plain_page(1, &["beta one", "beta two"]),
        ];
        let all = extents(&[&pages[0], &pages[1]]);
        // The character index of the second word on each page. The fixture is ASCII, so the
        // scalar offset is also the text-layer index.
        let first_text = pages[0].string_in_range(
            0,
            u32::try_from(pages[0].chars().len()).expect("length") - 1,
        );
        let second_text = pages[1].string_in_range(
            0,
            u32::try_from(pages[1].chars().len()).expect("length") - 1,
        );
        let first_word = first_text.find("two").expect("second word on page 0");
        let second_word = second_text.find("beta two").expect("last line on page 1");
        let start = u32::try_from(first_word).expect("index");
        let end = u32::try_from(second_word + "beta".len() - 1).expect("index");
        let selection = build_document_selection(
            SelectionEndpoint::new(PageIndex(0), start),
            SelectionEndpoint::new(PageIndex(1), end),
            &all,
        )
        .expect("partial selection");
        let text = assemble_copy_text(&selection, &[pages[0].clone(), pages[1].clone()])
            .expect("copy text");
        assert!(text.starts_with("two"), "{text:?}");
        assert!(!text.contains("alpha two"), "{text:?}");
        assert!(text.ends_with("beta"), "{text:?}");
        assert!(!text.contains("beta two"), "{text:?}");
    }
}
