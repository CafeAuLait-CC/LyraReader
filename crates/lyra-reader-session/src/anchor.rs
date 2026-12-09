//! Reading anchors and display-only scroll normalization.
//!
//! The engine's [`DocumentLayout`] says where the **paper** is. The reader shows two more kinds
//! of vertical space around it, both display-only:
//!
//! - the document edge inset (and, while Fit Page is active, temporary space between rows);
//! - conversation cards inserted after a row, or at a page-local tear inside one.
//!
//! A layout change (continuous ↔ facing, page gap, calibration) rebuilds the paper rows, and
//! the reader must keep the page under the viewport top plus the offset inside that page. The
//! same display arithmetic also removes those temporary gaps from the position persisted as
//! the reading position. Before this module those two paths lived in the macOS shell
//! (`AppState.readingLayoutAnchor` / `applyLayoutChange` / `regionUnshiftedScrollYPt`), which
//! meant the Qt and Windows shells had to restate them.
//!
//! Everything here is pure: no AppKit, no PDFium, no allocation except a caller-asked page
//! list. The shell passes the display-only inputs it owns (inset, fitted row gap, card gaps)
//! and applies the returned offset.

use crate::layout::{DocumentLayout, LayoutMode, PagePlacement, PageRow};

/// A reading position: the page under the viewport top and the offset from its display top.
///
/// `offset_y_pt` is measured in content points from the page's **display** top, so it includes
/// the document inset: at the very top of the document it is `-inset_pt`, which is what lets a
/// restore put the viewport back in the leading padding. It is not a page-local Y.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct LayoutAnchor {
    pub page: u32,
    pub offset_y_pt: f64,
}

/// Display-only vertical space the shell adds around the engine's rows.
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct Presentation {
    /// Space at both document edges, in content points (the preset inset divided by zoom).
    pub inset_pt: f64,
    /// Temporary extra space between every pair of rows while Fit Page is active.
    pub extra_row_gap_pt: f64,
}

/// One conversation card's inserted gap.
///
/// `split_pt` is the page-local Y of an inside-page tear. `None` is a page-foot (row-foot)
/// gap: it belongs to the whole row, including an unequal facing partner.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct PaperGap {
    pub page: u32,
    pub split_pt: Option<f64>,
    pub gap_pt: f64,
}

/// Remove one display-only conversation interval from a global scroll offset.
///
/// This is the single-gap form of [`DisplayLayout::unshifted_scroll_y_pt`] and the policy the Qt
/// shell used to keep in `paper_document.rs`. `gap_top` is the display offset where the gap
/// starts and `gap` its height. The result is `display_y` above the gap, `gap_top` inside it and
/// `display_y - gap` below it: a viewport in conversation space persists the cut, never a point
/// inside the inserted card.
///
/// Unlike the [`DisplayLayout`] method this is a **strict** validator for a raw host value: a
/// missing, negative or non-finite input is `None`, and no clamping is applied. The Qt boundary
/// and its frozen matrix test rely on that strictness.
pub fn unshifted_scroll_y_pt(display_y: f64, gap_top: f64, gap: f64) -> Option<f64> {
    if ![display_y, gap_top, gap, gap_top + gap]
        .iter()
        .all(|value| value.is_finite())
        || display_y < 0.0
        || gap_top < 0.0
        || gap < 0.0
    {
        return None;
    }
    // Keep the historical branch association: an offset inside the gap returns `gap_top`
    // exactly, not `display_y - (display_y - gap_top)`, which can differ by one ulp.
    if display_y <= gap_top {
        Some(display_y)
    } else if display_y < gap_top + gap {
        Some(gap_top)
    } else {
        Some(display_y - gap)
    }
}

/// Restore the global scroll offset [`unshifted_scroll_y_pt`] removed.
///
/// An offset exactly at the cut names the conversation's top, so the gap is not re-inserted; the
/// lost position inside a display-only conversation is deliberately not reconstructed. Invalid
/// input is `None`, matching the unshift rule.
pub fn shifted_scroll_y_pt(source_y: f64, gap_top: f64, gap: f64) -> Option<f64> {
    unshifted_scroll_y_pt(0.0, gap_top, gap)?;
    if !source_y.is_finite() || source_y < 0.0 {
        return None;
    }
    let y = source_y + if source_y > gap_top { gap } else { 0.0 };
    y.is_finite().then_some(y)
}

/// The engine layout composed with the shell's display-only space.
#[derive(Clone, Copy, Debug)]
pub struct DisplayLayout<'a> {
    layout: &'a DocumentLayout,
    presentation: Presentation,
    gaps: &'a [PaperGap],
}

impl<'a> DisplayLayout<'a> {
    pub fn new(
        layout: &'a DocumentLayout,
        presentation: Presentation,
        gaps: &'a [PaperGap],
    ) -> Self {
        Self {
            layout,
            presentation,
            gaps,
        }
    }

    pub fn layout(&self) -> &DocumentLayout {
        self.layout
    }

    pub fn presentation(&self) -> Presentation {
        self.presentation
    }

    pub fn gaps(&self) -> &[PaperGap] {
        self.gaps
    }

    pub fn row_count(&self) -> usize {
        self.layout.rows().len()
    }

    /// The row that holds `page`, in the engine's row index (a facing pair is one row).
    pub fn row_for_page(&self, page: u32) -> Option<usize> {
        let page = usize::try_from(page).ok()?;
        if page >= self.layout.page_count() {
            return None;
        }
        // `build_continuous` has one page per row; `build_facing` puts the cover alone and then
        // pairs pages 2–3, 4–5, …. Arithmetic keeps this O(1) on every visible page; the row
        // iterator is still used when a row's own geometry is needed.
        Some(match self.layout.mode() {
            LayoutMode::Continuous => page,
            LayoutMode::Facing if page == 0 => 0,
            LayoutMode::Facing => 1 + (page - 1) / 2,
        })
    }

    fn row(&self, index: usize) -> Option<PageRow> {
        self.layout.rows().nth(index)
    }

    /// Space added by every card inserted in a row **before** `row`.
    fn region_shift_before_row(&self, row: usize) -> f64 {
        self.gaps
            .iter()
            .filter(|gap| {
                self.row_for_page(gap.page)
                    .is_some_and(|gap_row| gap_row < row)
            })
            .map(|gap| gap.gap_pt)
            .sum()
    }

    /// Space added by every card inserted in `row` before `index`.
    fn region_shift_before_gap_in_row(&self, index: usize, row: usize) -> f64 {
        self.gaps[..index.min(self.gaps.len())]
            .iter()
            .filter(|gap| {
                self.row_for_page(gap.page)
                    .is_some_and(|gap_row| gap_row == row)
            })
            .map(|gap| gap.gap_pt)
            .sum()
    }

    /// The Fit Page row shift of `page`: its row index times the temporary row gap.
    pub fn fitted_row_shift_pt(&self, page: u32) -> Option<f64> {
        let row = self.row_for_page(page)?;
        Some(row as f64 * self.presentation.extra_row_gap_pt)
    }

    /// Everything the shell adds above a page's engine top: inset, fitted rows, card gaps.
    pub fn display_page_shift_pt(&self, page: u32) -> Option<f64> {
        let row = self.row_for_page(page)?;
        Some(
            self.presentation.inset_pt
                + row as f64 * self.presentation.extra_row_gap_pt
                + self.region_shift_before_row(row),
        )
    }

    /// A page's top in display space (the shell's `displayPageTop`).
    pub fn display_page_top_pt(&self, page: u32) -> Option<f64> {
        Some(self.layout.page_top_pt(page)? + self.display_page_shift_pt(page)?)
    }

    /// The gap a card opens on `page` (0 when this page has no inside-page tear).
    fn inside_tear_gap_pt(&self, page: u32) -> f64 {
        self.gaps
            .iter()
            .rev()
            .find(|gap| {
                gap.page == page
                    && gap
                        .split_pt
                        .is_some_and(|split| split.is_finite() && split > 0.0)
                    && gap.gap_pt.is_finite()
                    && gap.gap_pt > 0.01
            })
            .map_or(0.0, |gap| gap.gap_pt)
    }

    /// A page's display height: its paper height, plus the inside-page gap when it is torn.
    pub fn display_page_height_pt(&self, page: u32) -> Option<f64> {
        Some(self.layout.placement(page)?.height_pt + self.inside_tear_gap_pt(page))
    }

    /// Total scrolling height, including both document insets, fitted row gaps and card gaps.
    pub fn content_height_pt(&self) -> f64 {
        let rows = self.row_count();
        let region_total: f64 = self.gaps.iter().map(|gap| gap.gap_pt).sum();
        let presentation = 2.0 * self.presentation.inset_pt
            + rows.saturating_sub(1) as f64 * self.presentation.extra_row_gap_pt;
        self.layout.content_height_pt() + region_total + presentation
    }

    /// The display top of a card's gap, by index in [`DisplayLayout::gaps`].
    pub fn paper_gap_top_pt(&self, index: usize) -> Option<f64> {
        let gap = self.gaps.get(index)?;
        let row = self.row_for_page(gap.page)?;
        if let Some(split) = gap.split_pt {
            // An inside-page tear: the gap starts at the page point itself.
            return Some(self.display_page_top_pt(gap.page)? + split);
        }
        // A page-foot gap belongs to the whole row. Its top is the row's engine foot plus the
        // gaps inserted into earlier rows, the document inset, fitted shift, and cards already
        // inserted into this row before this one.
        let engine_row_bottom = self.row(row)?.bottom_pt;
        Some(
            engine_row_bottom
                + self.region_shift_before_row(row)
                + self.presentation.inset_pt
                + row as f64 * self.presentation.extra_row_gap_pt
                + self.region_shift_before_gap_in_row(index, row),
        )
    }

    pub fn paper_gap_height_pt(&self, index: usize) -> Option<f64> {
        self.gaps.get(index).map(|gap| gap.gap_pt)
    }

    /// The page under a display point.
    ///
    /// A card gap belongs to the card's page (the reader scrolled into conversation space still
    /// names the paper the question came from). Between two rows, when the probe window touches
    /// neither page, this returns `None`; the shell supplies its previous page as the fallback,
    /// exactly as the macOS reader did.
    pub fn current_page(&self, display_y_pt: f64) -> Option<u32> {
        for index in 0..self.gaps.len() {
            let Some(top) = self.paper_gap_top_pt(index) else {
                continue;
            };
            let height = self.gaps[index].gap_pt;
            if display_y_pt >= top && display_y_pt < top + height {
                return Some(self.gaps[index].page);
            }
        }
        // The old shell asked the engine for the placements overlapping a 1 pt window and named
        // the last one starting at or above the point, else the first one in the window. Rows
        // do not overlap, so only the row whose top is at or above the probe (and the next row
        // when the probe falls just short of it) can touch that window.
        let top = display_y_pt;
        let bottom = display_y_pt + 1.0;
        let probe = display_y_pt + 0.5;
        // Ties go to the earlier page: a facing row's two pages share a top, and the viewport
        // top names the spread's left page. `Option::max_by` semantics (`<` only) keep the
        // first of equal values, which is what the previous shell's `max(by:)` did.
        let mut above: Option<(u32, f64)> = None;
        let mut first = None;
        let rows = self.row_count();
        if rows > 0 {
            let row_top = |index: usize| {
                self.row(index)
                    .and_then(|row| self.display_page_top_pt(row.first_page as u32))
            };
            // First row whose top is above the probe.
            let mut low = 0usize;
            let mut high = rows;
            while low < high {
                let mid = (low + high) / 2;
                if row_top(mid).is_some_and(|row_top| row_top <= probe) {
                    low = mid + 1;
                } else {
                    high = mid;
                }
            }
            let start = low.saturating_sub(1);
            let end = (start + 1).min(rows - 1);
            for row_index in start..=end {
                let Some(row) = self.row(row_index) else {
                    continue;
                };
                for page in
                    &self.layout.placements()[row.first_page..row.first_page + row.page_count]
                {
                    let Some(page_top) = self.display_page_top_pt(page.index) else {
                        continue;
                    };
                    let page_bottom = page_top + self.display_page_height_pt(page.index)?;
                    if page_top >= bottom || page_bottom <= top {
                        continue;
                    }
                    if first.is_none() {
                        first = Some(page.index);
                    }
                    if page_top <= probe && above.is_none_or(|(_, best_top)| page_top > best_top) {
                        above = Some((page.index, page_top));
                    }
                }
            }
        }
        above.map(|(page, _)| page).or(first)
    }

    /// The reader's place for a display offset: page under the viewport top + offset inside it.
    ///
    /// `fallback_page` stands in when the probe window touches no page (an inter-page gap), the
    /// same fallback the shell's previous page served before this move.
    pub fn anchor(&self, display_y_pt: f64, fallback_page: u32) -> Option<LayoutAnchor> {
        let probe = display_y_pt + self.presentation.inset_pt;
        let page = self.current_page(probe).unwrap_or(fallback_page);
        let top = self.display_page_top_pt(page)?;
        let offset = (display_y_pt - top).max(-self.presentation.inset_pt);
        Some(LayoutAnchor {
            page,
            offset_y_pt: offset,
        })
    }

    /// The scroll offset that restores `anchor`, clamped to the display content range.
    pub fn restore_scroll_y_pt(
        &self,
        anchor: LayoutAnchor,
        viewport_height_pt: f64,
    ) -> Option<f64> {
        let top = self.display_page_top_pt(anchor.page)?;
        Some(clamp_scroll(
            top + anchor.offset_y_pt,
            self.content_height_pt(),
            viewport_height_pt,
        ))
    }

    /// The offset a saved reading position should store: display space minus the temporary gaps.
    ///
    /// With no display-only space this is exactly `display_y_pt` (including a negative or
    /// out-of-range value), because the previous shell returned early in that case.
    pub fn unshifted_scroll_y_pt(&self, display_y_pt: f64, fallback_page: u32) -> Option<f64> {
        if self.gaps.is_empty()
            && self.presentation.inset_pt <= 0.0
            && self.presentation.extra_row_gap_pt <= 0.0
        {
            return Some(display_y_pt);
        }
        let page = self
            .current_page(display_y_pt + self.presentation.inset_pt)
            .unwrap_or(fallback_page);
        let position = display_y_pt.max(self.display_page_top_pt(page)?);
        let row = self.row_for_page(page)?;
        let mut result =
            position - self.presentation.inset_pt - row as f64 * self.presentation.extra_row_gap_pt;
        for index in 0..self.gaps.len() {
            let Some(top) = self.paper_gap_top_pt(index) else {
                continue;
            };
            if position >= top {
                result -= self.gaps[index].gap_pt.min(position - top);
            }
        }
        Some(result.max(0.0))
    }

    /// Pages overlapping a display viewport, with display tops.
    ///
    /// This is the shell's `regionVisiblePages` result: the engine's band query widened to
    /// account for the gaps, then filtered in display space. The returned placements carry
    /// paper heights (a torn page's raster still has one paper rect) and display tops.
    pub fn visible_pages(
        &self,
        scroll_y_pt: f64,
        viewport_height_pt: f64,
        margin_pt: f64,
    ) -> Vec<PagePlacement> {
        if self.gaps.is_empty()
            && self.presentation.inset_pt <= 0.0
            && self.presentation.extra_row_gap_pt <= 0.0
        {
            return self
                .layout
                .visible_pages(scroll_y_pt, viewport_height_pt, margin_pt)
                .to_vec();
        }
        let raw = self.raw_visible_pages(scroll_y_pt, viewport_height_pt, margin_pt);
        let top = scroll_y_pt - margin_pt;
        let bottom = scroll_y_pt + viewport_height_pt + margin_pt;
        let mut visible = Vec::new();
        for placement in raw {
            let Some(shift) = self.display_page_shift_pt(placement.index) else {
                continue;
            };
            let display_top = placement.top_pt + shift;
            let display_height = placement.height_pt + self.inside_tear_gap_pt(placement.index);
            if display_top < bottom && display_top + display_height > top {
                visible.push(PagePlacement {
                    index: placement.index,
                    top_pt: display_top,
                    left_pt: placement.left_pt,
                    width_pt: placement.width_pt,
                    height_pt: placement.height_pt,
                });
            }
        }
        visible
    }

    /// The engine placements to filter. Mirrors the shell's two query plans: ordinary space is a
    /// uniform translation, while fitted row gaps make the row tops non-uniform, so the window
    /// is expressed in the engine's own row coordinates instead.
    fn raw_visible_pages(
        &self,
        scroll_y_pt: f64,
        viewport_height_pt: f64,
        margin_pt: f64,
    ) -> Vec<PagePlacement> {
        let region_total: f64 = self.gaps.iter().map(|gap| gap.gap_pt).sum();
        let extra = self.presentation.extra_row_gap_pt;
        if extra > 0.0 && self.row_count() > 0 {
            let rows = self.row_count();
            let mut low = 0usize;
            let mut high = rows;
            while low < high {
                let mid = (low + high) / 2;
                let row = self.row(mid);
                let first_page = row.map(|row| row.first_page as u32).unwrap_or(0);
                let page_top = self
                    .display_page_top_pt(first_page)
                    .unwrap_or(f64::NEG_INFINITY);
                if page_top <= scroll_y_pt - margin_pt {
                    low = mid + 1;
                } else {
                    high = mid;
                }
            }
            let row_index = low.saturating_sub(1);
            let row = self.row(row_index);
            let first_page = row.map(|row| row.first_page as u32).unwrap_or(0);
            let base_top = self.layout.page_top_pt(first_page).unwrap_or(0.0);
            let row_height = row.map_or(0.0, |row| row.bottom_pt - row.top_pt);
            return self
                .layout
                .visible_pages(
                    base_top,
                    viewport_height_pt
                        + 2.0 * margin_pt
                        + row_height
                        + self.layout.gap_pt()
                        + region_total,
                    0.0,
                )
                .to_vec();
        }
        let total_gap = region_total + self.presentation.inset_pt;
        self.layout
            .visible_pages(
                (scroll_y_pt - total_gap).max(0.0),
                viewport_height_pt + total_gap,
                margin_pt,
            )
            .to_vec()
    }
}

/// Clamp a scroll offset into `0 … max(0, content_height − viewport_height)`.
///
/// Duplicated in [`crate::viewport`] for the shell's existing FFI; kept here so this module can
/// be used without pulling in the zoom policy.
fn clamp_scroll(offset: f64, content_height: f64, viewport_height: f64) -> f64 {
    let maximum = (content_height - viewport_height).max(0.0);
    offset.clamp(0.0, maximum)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn layout(sizes: &[(f64, f64)], mode: LayoutMode, gap: f64) -> DocumentLayout {
        DocumentLayout::new_with_mode(sizes.iter().copied(), gap, mode)
    }

    #[test]
    fn rows_expose_the_engine_row_index() {
        let layout = layout(&[(595.0, 842.0); 3], LayoutMode::Facing, 12.0);
        let rows: Vec<_> = layout.rows().collect();
        assert_eq!(rows.len(), 2);
        assert_eq!(rows[0].first_page, 0);
        assert_eq!((rows[0].top_pt, rows[0].bottom_pt), (0.0, 842.0));
        assert_eq!(rows[1].first_page, 1);
        assert_eq!(rows[1].page_count, 2);
        assert_eq!((rows[1].top_pt, rows[1].bottom_pt), (854.0, 1696.0));
    }

    #[test]
    fn display_top_and_content_height_match_the_shell_formulas() {
        let layout = layout(&[(595.0, 842.0); 3], LayoutMode::Continuous, 12.0);
        let presentation = Presentation {
            inset_pt: 8.0,
            extra_row_gap_pt: 10.0,
        };
        let gaps = [PaperGap {
            page: 1,
            split_pt: Some(200.0),
            gap_pt: 100.0,
        }];
        let display = DisplayLayout::new(&layout, presentation, &gaps);
        // Page 0: inset only. Page 1: inset + row gap + page-0's row shift (none). Page 2:
        // inset + 2 row gaps + the card gap after row 1.
        assert_eq!(display.display_page_top_pt(0), Some(8.0));
        assert_eq!(display.display_page_top_pt(1), Some(854.0 + 8.0 + 10.0));
        assert_eq!(
            display.display_page_top_pt(2),
            Some(1708.0 + 8.0 + 20.0 + 100.0)
        );
        // 3 × 842 + 2 × 12 + 2 × 8 + 2 × 10 + 100
        assert_eq!(
            display.content_height_pt(),
            3.0 * 842.0 + 2.0 * 12.0 + 16.0 + 20.0 + 100.0
        );
        assert_eq!(display.fitted_row_shift_pt(2), Some(20.0));
        assert_eq!(display.display_page_shift_pt(2), Some(128.0));
    }

    #[test]
    fn inside_page_gap_starts_at_the_page_point_and_foot_gap_at_the_row_foot() {
        let layout = layout(&[(600.0, 1200.0); 3], LayoutMode::Continuous, 12.0);
        let presentation = Presentation {
            inset_pt: 8.0,
            extra_row_gap_pt: 0.0,
        };
        let gaps = [PaperGap {
            page: 0,
            split_pt: Some(190.0),
            gap_pt: 300.0,
        }];
        let display = DisplayLayout::new(&layout, presentation, &gaps);
        assert_eq!(display.paper_gap_top_pt(0), Some(198.0));
        assert_eq!(display.display_page_top_pt(1), Some(1520.0));
        assert_eq!(display.display_page_top_pt(2), Some(2732.0));
        assert_eq!(display.content_height_pt(), 3940.0);
        assert_eq!(display.display_page_height_pt(0), Some(1500.0));

        let foot = [PaperGap {
            page: 0,
            split_pt: None,
            gap_pt: 300.0,
        }];
        let foot_display = DisplayLayout::new(&layout, presentation, &foot);
        assert_eq!(foot_display.paper_gap_top_pt(0), Some(1208.0));
        assert_eq!(foot_display.display_page_top_pt(1), Some(1520.0));
    }

    #[test]
    fn gap_belongs_to_the_card_page_and_removes_itself_from_the_saved_offset() {
        let layout = layout(&[(600.0, 1200.0); 3], LayoutMode::Continuous, 12.0);
        let presentation = Presentation {
            inset_pt: 8.0,
            extra_row_gap_pt: 0.0,
        };
        let gaps = [PaperGap {
            page: 0,
            split_pt: Some(190.0),
            gap_pt: 300.0,
        }];
        let display = DisplayLayout::new(&layout, presentation, &gaps);
        assert_eq!(display.current_page(250.0), Some(0));
        assert_eq!(display.unshifted_scroll_y_pt(250.0, 0), Some(190.0));
        assert_eq!(display.unshifted_scroll_y_pt(100.0, 0), Some(92.0));
        assert_eq!(display.unshifted_scroll_y_pt(600.0, 0), Some(292.0));
        assert_eq!(display.unshifted_scroll_y_pt(1520.0, 0), Some(1212.0));
        assert_eq!(display.display_page_height_pt(0), Some(1500.0));
    }

    #[test]
    fn anchor_restores_across_a_layout_change_and_clamps_after_a_shrink() {
        let sizes = [(595.0, 842.0); 3];
        let continuous = layout(&sizes, LayoutMode::Continuous, 12.0);
        let facing = layout(&sizes, LayoutMode::Facing, 12.0);
        let presentation = Presentation {
            inset_pt: 8.0,
            extra_row_gap_pt: 0.0,
        };
        let old = DisplayLayout::new(&continuous, presentation, &[]);
        let anchor = old.anchor(1200.0, 0).expect("anchor");
        assert_eq!(anchor.page, 1);
        assert_eq!(anchor.offset_y_pt, 338.0);
        let new = DisplayLayout::new(&facing, presentation, &[]);
        // Facing content is 1712 pt tall; a 900 pt viewport clamps 1200 to 812.
        assert_eq!(new.content_height_pt(), 1712.0);
        assert_eq!(new.restore_scroll_y_pt(anchor, 900.0), Some(812.0));
    }

    #[test]
    fn fractional_gaps_and_offsets_keep_the_anchor() {
        let sizes = [(595.0, 842.0), (610.0, 790.0), (842.0, 595.0)];
        let continuous = layout(&sizes, LayoutMode::Continuous, 12.75);
        let facing = layout(&sizes, LayoutMode::Facing, 12.75);
        let presentation = Presentation {
            inset_pt: 5.333_333_333_333_333,
            extra_row_gap_pt: 0.0,
        };
        let old = DisplayLayout::new(&continuous, presentation, &[]);
        let anchor = old.anchor(1100.5, 0).expect("anchor");
        let new = DisplayLayout::new(&facing, presentation, &[]);
        // The facing content is shorter than the recorded offset, so the clamp is part of the
        // frozen behaviour: `content − viewport` with fractional inset and row gap.
        let restored = new.restore_scroll_y_pt(anchor, 700.0).expect("restore");
        assert!(
            (restored - 955.416_666_666_666_7).abs() < 1e-9,
            "restored {restored}"
        );
    }

    #[test]
    fn visible_pages_keep_both_halves_of_a_facing_row_and_skip_gaps() {
        let sizes = [(500.0, 800.0); 5];
        let facing = layout(&sizes, LayoutMode::Facing, 12.0);
        let presentation = Presentation {
            inset_pt: 8.0,
            extra_row_gap_pt: 0.0,
        };
        let display = DisplayLayout::new(&facing, presentation, &[]);
        let visible: Vec<u32> = display
            .visible_pages(854.0, 100.0, 0.0)
            .iter()
            .map(|page| page.index)
            .collect();
        assert_eq!(visible, vec![1, 2]);
    }

    #[test]
    fn fitted_row_gaps_participate_in_the_band_query() {
        let sizes = [(595.0, 842.0); 3];
        let continuous = layout(&sizes, LayoutMode::Continuous, 12.0);
        let presentation = Presentation {
            inset_pt: 10.0,
            extra_row_gap_pt: 40.0,
        };
        let display = DisplayLayout::new(&continuous, presentation, &[]);
        // Page 2's display top is 10 + 2 × 40 + 2 × 854 = 1798.
        assert_eq!(display.display_page_top_pt(2), Some(1798.0));
        let visible: Vec<u32> = display
            .visible_pages(1798.0, 100.0, 0.0)
            .iter()
            .map(|page| page.index)
            .collect();
        assert_eq!(visible, vec![2]);
    }

    #[test]
    fn no_display_space_is_the_identity_for_saved_offsets() {
        let layout = layout(&[(595.0, 842.0); 2], LayoutMode::Continuous, 12.0);
        let display = DisplayLayout::new(&layout, Presentation::default(), &[]);
        assert_eq!(display.unshifted_scroll_y_pt(123.5, 0), Some(123.5));
        assert_eq!(display.unshifted_scroll_y_pt(-4.0, 0), Some(-4.0));
    }

    #[test]
    fn single_gap_scroll_maps_match_the_frozen_qt_reading_state() {
        // The Qt shell persisted the offset before an inserted card, so a viewport in the gap
        // stores the cut rather than a conversation point.
        for (display, expected) in [
            (0.0, 0.0),
            (100.0, 100.0),
            (469.999, 469.999),
            (470.0, 470.0),
            (470.25, 470.0),
            (520.0, 470.0),
            (569.999, 470.0),
            (570.0, 470.0),
            (600.0, 500.0),
            (10_000.0, 9_900.0),
        ] {
            assert_eq!(
                unshifted_scroll_y_pt(display, 470.0, 100.0),
                Some(expected),
                "display {display}"
            );
        }
        for source in [0.0, 100.0, 469.75, 470.0, 470.25, 900.0] {
            let display = shifted_scroll_y_pt(source, 470.0, 100.0).expect("display");
            assert_eq!(
                unshifted_scroll_y_pt(display, 470.0, 100.0),
                Some(source),
                "source {source}"
            );
        }
        // An offset exactly at the cut does not gain the gap back.
        assert_eq!(shifted_scroll_y_pt(470.0, 470.0, 100.0), Some(470.0));
        assert_eq!(
            shifted_scroll_y_pt(470.000_000_01, 470.0, 100.0).map(|y| y > 570.0),
            Some(true)
        );
        // A zero gap is the identity in both directions.
        assert_eq!(unshifted_scroll_y_pt(123.5, 470.0, 0.0), Some(123.5));
        assert_eq!(shifted_scroll_y_pt(123.5, 470.0, 0.0), Some(123.5));
    }

    #[test]
    fn single_gap_scroll_maps_reject_invalid_inputs_and_overflow() {
        // A bad gap interval invalidates both directions, including `gap_top + gap` overflow.
        for (top, gap) in [
            (f64::NAN, 0.0),
            (0.0, f64::NAN),
            (-1.0, 0.0),
            (0.0, -1.0),
            (f64::INFINITY, 0.0),
            (0.0, f64::INFINITY),
            (f64::MAX, f64::MAX),
        ] {
            assert_eq!(unshifted_scroll_y_pt(100.0, top, gap), None);
            assert_eq!(shifted_scroll_y_pt(100.0, top, gap), None);
        }
        // A host offset must be non-negative and finite; a source offset likewise.
        for display in [f64::NAN, -1.0, f64::INFINITY] {
            assert_eq!(unshifted_scroll_y_pt(display, 470.0, 100.0), None);
        }
        for source in [-1.0, f64::NAN, f64::INFINITY] {
            assert_eq!(shifted_scroll_y_pt(source, 470.0, 100.0), None);
        }
        assert_eq!(shifted_scroll_y_pt(f64::MAX, 0.0, f64::MAX), None);
    }

    #[test]
    fn single_gap_scroll_maps_agree_with_the_display_layout_method() {
        // The Qt boundary gets the gap interval from the layout snapshot, while the shell asks
        // the composed layout for the same answer. They share one rule; cross-check every probe
        // outside the strict-validation differences (negative offsets, which the layout method
        // clamps and the raw host contract rejects).
        let layout = layout(&[(600.0, 1200.0); 3], LayoutMode::Continuous, 12.0);
        let gap = PaperGap {
            page: 0,
            split_pt: Some(190.0),
            gap_pt: 300.0,
        };
        let gaps = [gap];
        let display = DisplayLayout::new(&layout, Presentation::default(), &gaps);
        let gap_top = display.paper_gap_top_pt(0).expect("gap top");
        for y in [
            0.0, 100.0, 190.0, 197.9, 198.0, 300.0, 497.9, 498.0, 500.0, 1520.0,
        ] {
            let expected = display.unshifted_scroll_y_pt(y, 0).expect("unshifted");
            let single = unshifted_scroll_y_pt(y, gap_top, 300.0).expect("single gap");
            assert!(
                (single - expected).abs() < 1e-9,
                "y {y}: {single} vs {expected}"
            );
        }
    }
}
