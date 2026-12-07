//! Thumbnail page-selection policy at the UniFFI edge.
//!
//! `lyra-reader-session::page_selection` owns the rules; this module only carries the typed
//! records and converts. The shell keeps `@Published` state (`Set<Int>` plus an optional anchor)
//! and calls these functions for every thumbnail click, every page command's target list, and
//! the anchor after a page-edit remap.
//!
//! All pages are **0-based** and ranges elsewhere in the app are inclusive. `current_page` is the
//! one value that stays 1-based here, because that is the shell's published reading position and
//! the fallback rule has always been "the current page, clamped". The functions are total: an
//! out-of-range click or a stale page number is sanitized, not refused, and no page-count cap is
//! applied beyond the `u32` type. This mirrors master's sanitize/fallback behaviour rather than
//! the Linux branch's stale refusal and 65,536-page limit.

use lyra_reader_session::page_selection::{self as policy, PageSelection};

/// The selection carried across the boundary: sorted 0-based pages and the extend anchor.
///
/// `anchor` is the page a later shift-click extends from. It can be a page that is no longer in
/// `pages` (command-clicking the anchor removes the page but leaves the anchor), but it is
/// always inside the document when present. An out-of-range anchor or page is dropped by the
/// transition instead of failing the call.
#[derive(Clone, Debug, Default, PartialEq, Eq, uniffi::Record)]
pub struct PageSelectionRecord {
    /// Sorted, de-duplicated, 0-based pages.
    pub pages: Vec<u32>,
    /// The shift-extension anchor, when one is set.
    pub anchor: Option<u32>,
}

impl From<PageSelection> for PageSelectionRecord {
    fn from(selection: PageSelection) -> Self {
        Self {
            pages: selection.pages,
            anchor: selection.anchor,
        }
    }
}

/// Applies one thumbnail click to the current selection.
///
/// `extend` is the shift modifier, `toggle` the command modifier. With both set, `extend` wins
/// when `selection.anchor` is present and `toggle` wins otherwise — the shell's historical
/// `selectPage(page, extending:toggling:)` precedence. Passing both is legal so the shell can
/// forward two independent modifier results unchanged.
///
/// `clicked_page == page_count` (or any larger value) makes no membership change and is not an
/// error; the returned state is still sanitized. `page_count == 0` returns an empty selection
/// with no anchor. The result never contains a page outside `0..page_count`.
#[uniffi::export]
pub fn update_page_selection(
    page_count: u32,
    clicked_page: u32,
    selection: PageSelectionRecord,
    extend: bool,
    toggle: bool,
) -> PageSelectionRecord {
    policy::update_page_selection(
        page_count,
        clicked_page,
        &selection.pages,
        selection.anchor,
        extend,
        toggle,
    )
    .into()
}

/// The pages a page command acts on: the filtered/sorted selection, or the current page.
///
/// `current_page` is **1-based** and only used when nothing in `selection` is inside the
/// document; it is clamped into `0..page_count`. A zero-page document returns an empty list.
/// Stale selection entries are filtered out rather than refused.
#[uniffi::export]
pub fn selected_page_indices(page_count: u32, current_page: u32, selection: Vec<u32>) -> Vec<u32> {
    policy::selected_page_indices(page_count, current_page, &selection)
}

/// The anchor after a page-edit remap: the lowest selected page, or none when nothing is selected.
///
/// The shell must pass the remapped selection, not its own `Set.first`. The old `Set.first` was
/// hash-seed dependent for two or more pages; single-page and empty selections keep their old
/// value, and a multi-page selection now deterministically anchors at its lowest page.
#[uniffi::export]
pub fn post_page_edit_anchor(selection: Vec<u32>) -> Option<u32> {
    policy::post_page_edit_anchor(&selection)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn state(pages: &[u32], anchor: Option<u32>) -> PageSelectionRecord {
        PageSelectionRecord {
            pages: pages.to_vec(),
            anchor,
        }
    }

    #[test]
    fn records_cross_the_boundary_without_losing_the_anchor() {
        let result = update_page_selection(10, 5, state(&[1, 2], Some(2)), true, false);
        assert_eq!(result, state(&[1, 2, 3, 4, 5], Some(2)));
    }

    #[test]
    fn zero_pages_is_an_empty_state_not_a_refusal() {
        assert_eq!(
            update_page_selection(0, 0, state(&[0, 1], Some(0)), false, false),
            state(&[], None)
        );
        assert_eq!(selected_page_indices(0, 1, vec![0, 1]), Vec::<u32>::new());
    }

    #[test]
    fn clicks_at_both_ends_are_accepted() {
        assert_eq!(
            update_page_selection(10, 0, state(&[], None), false, false),
            state(&[0], Some(0))
        );
        assert_eq!(
            update_page_selection(10, 9, state(&[], None), false, false),
            state(&[9], Some(9))
        );
    }

    #[test]
    fn a_click_at_page_count_is_sanitized_without_an_error() {
        // This is the boundary the Linux branch refuses. Master's shell guard simply does not
        // change membership; the Rust policy additionally drops stale pages.
        assert_eq!(
            update_page_selection(10, 10, state(&[2, 11], Some(11)), true, true),
            state(&[2], None)
        );
        assert_eq!(
            update_page_selection(10, u32::MAX, state(&[2], Some(2)), true, false),
            state(&[2], Some(2))
        );
    }

    #[test]
    fn a_stale_anchor_sanitizes_to_a_replace_not_a_refusal() {
        assert_eq!(
            update_page_selection(10, 3, state(&[2], Some(10)), true, false),
            state(&[3], Some(3))
        );
    }

    #[test]
    fn extend_and_toggle_together_keep_the_shell_precedence() {
        // shift+command forwarded as two independent flags: extend wins with an anchor…
        assert_eq!(
            update_page_selection(10, 5, state(&[1, 2], Some(2)), true, true),
            state(&[1, 2, 3, 4, 5], Some(2))
        );
        // …and toggle wins when there is none.
        assert_eq!(
            update_page_selection(10, 5, state(&[1, 2], None), true, true),
            state(&[1, 2, 5], Some(5))
        );
    }

    #[test]
    fn selected_indices_filter_fall_back_and_clamp() {
        assert_eq!(selected_page_indices(5, 1, vec![]), vec![0]);
        assert_eq!(selected_page_indices(5, 3, vec![9, 0, 4]), vec![0, 4]);
        assert_eq!(selected_page_indices(5, 0, vec![9]), vec![0]);
        assert_eq!(selected_page_indices(5, 99, vec![]), vec![4]);
    }

    #[test]
    fn post_edit_anchor_is_lowest_and_empty_is_none() {
        assert_eq!(post_page_edit_anchor(vec![]), None);
        assert_eq!(post_page_edit_anchor(vec![3]), Some(3));
        assert_eq!(post_page_edit_anchor(vec![4, 0, 2]), Some(0));
        assert_eq!(post_page_edit_anchor((0..5).collect()), Some(0));
    }
}
