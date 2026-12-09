//! Page-selection policy for the thumbnail sidebar.
//!
//! The macOS shell used to keep this policy in `AppState` (plain click replaces; shift unions
//! the inclusive anchor…clicked range and keeps the anchor; command toggles the clicked page
//! and always moves the anchor to it; a shift-click without an anchor replaces). The rules are
//! page geometry, not AppKit interaction, so they live here for every future shell to share.
//!
//! The semantics are:
//!
//! * pages are **0-based** and the returned list is sorted, de-duplicated and confined to
//!   `0..page_count`;
//! * the anchor is the page a later shift-click extends from. It may be outside the current
//!   selection (command-removing the anchor leaves it as the anchor) but it is always inside
//!   the document when [`PageSelection::anchor`] is `Some`;
//! * with both flags set, `extend` wins when an anchor exists and `toggle` wins otherwise. This
//!   is the shell's historical `selectPage(page, extending:toggling:)` precedence, kept so a
//!   caller that forwards two independent modifier results cannot observe a new rule;
//! * a click outside `0..page_count` changes no membership and is not an error. The returned
//!   state is still sanitized, so stale page numbers from a previous document revision are
//!   dropped instead of being refused.
//!
//! There is deliberately **no page-count cap**. The returned list is at most `page_count`
//! entries (the width of the type), and the shell's `page_count` comes from the open document
//! rather than from a file-authored request. Refusing a selection or adding an arbitrary limit
//! would be a new product rule, not an equivalence port.
//!
//! One rule differs from the historical shell deliberately: after a page-edit remap the anchor
//! is the **lowest selected page**. `AppState` used `Set.first`, whose value depends on Swift's
//! per-process hash seed for selections with two or more pages, so the old anchor was arbitrary
//! (and macOS/Linux could disagree). Single-page and empty selections were already identical;
//! multi-page selections now commit to a deterministic page.

use std::collections::BTreeSet;

/// The page selection after one transition: sorted 0-based pages and the extend anchor.
#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct PageSelection {
    /// Sorted, de-duplicated, 0-based pages inside the document.
    pub pages: Vec<u32>,
    /// The page a later shift-click extends from, when one is set.
    pub anchor: Option<u32>,
}

impl PageSelection {
    fn from_sanitized(pages: BTreeSet<u32>, anchor: Option<u32>) -> Self {
        Self {
            pages: pages.into_iter().collect(),
            anchor,
        }
    }
}

/// Applies one thumbnail click to the current selection.
///
/// `clicked_page` is 0-based. `extend` is the shift modifier and `toggle` the command modifier;
/// passing both reproduces the shell's precedence (extend first when an anchor exists, otherwise
/// toggle). A page count of zero or a clicked page outside the document is a no-op for
/// membership, but the returned state is sanitized. This function is total for every `u32`
/// input: it never fails, never panics on stale page numbers and never refuses a click.
pub fn update_page_selection(
    page_count: u32,
    clicked_page: u32,
    selection: &[u32],
    anchor: Option<u32>,
    extend: bool,
    toggle: bool,
) -> PageSelection {
    let mut pages: BTreeSet<u32> = selection
        .iter()
        .copied()
        .filter(|page| *page < page_count)
        .collect();
    let anchor = anchor.filter(|page| *page < page_count);

    if page_count == 0 || clicked_page >= page_count {
        return PageSelection::from_sanitized(pages, anchor);
    }

    let next_anchor = if extend {
        match anchor {
            Some(anchor) => {
                let (first, last) = (anchor.min(clicked_page), anchor.max(clicked_page));
                pages.extend(first..=last);
                // Extending keeps the anchor: the next shift-click still grows the same range.
                Some(anchor)
            }
            // A shift-click without an anchor replaces, even when `toggle` is also set.
            None if toggle => {
                toggle_page(&mut pages, clicked_page);
                Some(clicked_page)
            }
            None => {
                pages.clear();
                pages.insert(clicked_page);
                Some(clicked_page)
            }
        }
    } else if toggle {
        toggle_page(&mut pages, clicked_page);
        // Toggling always moves the anchor, including when the page was removed. The next
        // shift-click then extends from the removed page rather than from the surviving block.
        Some(clicked_page)
    } else {
        pages.clear();
        pages.insert(clicked_page);
        Some(clicked_page)
    };
    PageSelection::from_sanitized(pages, next_anchor)
}

fn toggle_page(pages: &mut BTreeSet<u32>, page: u32) {
    if !pages.remove(&page) {
        pages.insert(page);
    }
}

/// The pages a page command acts on.
///
/// This is the shell's `selectedPageIndices`: the selection filtered to the current document,
/// sorted, or — when nothing survives — the current page (1-based, clamped) as a one-page
/// selection. A zero-page document has no editable pages, so the result is empty.
pub fn selected_page_indices(page_count: u32, current_page: u32, selection: &[u32]) -> Vec<u32> {
    if page_count == 0 {
        return Vec::new();
    }
    let mut pages: Vec<u32> = selection
        .iter()
        .copied()
        .filter(|page| *page < page_count)
        .collect();
    pages.sort_unstable();
    pages.dedup();
    if pages.is_empty() {
        return vec![current_page.saturating_sub(1).min(page_count - 1)];
    }
    pages
}

/// The anchor after a page-edit remap: the lowest selected page, or none for an empty selection.
///
/// The old shell used the first element of a Swift `Set`, which is hash-seed dependent for two
/// or more pages. The single-page and empty results are unchanged; a multi-page remap now gets
/// the deterministic lowest page, which is what "the first selected page" means for a sorted
/// selection. The shell must not pass its own `Set.first` in.
pub fn post_page_edit_anchor(selection: &[u32]) -> Option<u32> {
    selection.iter().copied().min()
}

#[cfg(test)]
mod tests {
    use super::*;

    fn pages(values: &[u32]) -> Vec<u32> {
        let mut values = values.to_vec();
        values.sort_unstable();
        values.dedup();
        values
    }

    #[test]
    fn plain_click_replaces_and_sets_the_anchor() {
        let result = update_page_selection(10, 4, &[1, 2, 3], Some(1), false, false);
        assert_eq!(result.pages, vec![4]);
        assert_eq!(result.anchor, Some(4));
    }

    #[test]
    fn shift_extends_both_directions_and_keeps_the_anchor() {
        let forward = update_page_selection(10, 5, &[2], Some(2), true, false);
        assert_eq!(forward.pages, vec![2, 3, 4, 5]);
        assert_eq!(forward.anchor, Some(2));

        let backward = update_page_selection(10, 0, &[5], Some(5), true, false);
        assert_eq!(backward.pages, vec![0, 1, 2, 3, 4, 5]);
        assert_eq!(backward.anchor, Some(5));

        // A second shift-click from the same anchor grows the same union, not a moved range.
        let again = update_page_selection(10, 3, &[0, 1, 2, 3, 4, 5], Some(5), true, false);
        assert_eq!(again.pages, vec![0, 1, 2, 3, 4, 5]);
        assert_eq!(again.anchor, Some(5));
    }

    #[test]
    fn command_toggles_membership_and_always_moves_the_anchor() {
        let added = update_page_selection(10, 6, &[2], Some(2), false, true);
        assert_eq!(added.pages, vec![2, 6]);
        assert_eq!(added.anchor, Some(6));

        let removed = update_page_selection(10, 2, &[2, 6], Some(6), false, true);
        assert_eq!(removed.pages, vec![6]);
        assert_eq!(removed.anchor, Some(2));
    }

    #[test]
    fn shift_after_command_remove_extends_from_the_removed_anchor() {
        let removed = update_page_selection(10, 2, &[2, 6], Some(6), false, true);
        assert_eq!(removed.anchor, Some(2));
        let extended = update_page_selection(10, 5, &removed.pages, removed.anchor, true, false);
        assert_eq!(extended.pages, vec![2, 3, 4, 5, 6]);
        assert_eq!(extended.anchor, Some(2));
    }

    #[test]
    fn shift_without_an_anchor_replaces() {
        let result = update_page_selection(10, 3, &[1, 2], None, true, false);
        assert_eq!(result.pages, vec![3]);
        assert_eq!(result.anchor, Some(3));
    }

    #[test]
    fn extend_wins_over_toggle_when_an_anchor_exists_and_toggle_wins_without_one() {
        // The shell's historical `selectPage` precedence: `if extending, let anchor` first,
        // then `else if toggling`. Both flags can arrive from independent modifier results.
        let both_with_anchor = update_page_selection(10, 5, &[1, 2], Some(2), true, true);
        assert_eq!(both_with_anchor.pages, vec![1, 2, 3, 4, 5]);
        assert_eq!(both_with_anchor.anchor, Some(2));

        let both_without_anchor = update_page_selection(10, 5, &[1, 2], None, true, true);
        assert_eq!(both_without_anchor.pages, vec![1, 2, 5]);
        assert_eq!(both_without_anchor.anchor, Some(5));
    }

    #[test]
    fn selecting_an_already_selected_page_keeps_it_and_moves_the_plain_anchor() {
        let result = update_page_selection(10, 3, &[3], Some(7), false, false);
        assert_eq!(result.pages, vec![3]);
        assert_eq!(result.anchor, Some(3));
    }

    #[test]
    fn stale_selection_entries_are_sanitized_in_every_branch() {
        let replace = update_page_selection(3, 1, &[1, 2, 9], Some(2), false, false);
        assert_eq!(replace.pages, vec![1]);
        assert_eq!(replace.anchor, Some(1));

        let toggle = update_page_selection(3, 0, &[1, 2, 9], Some(2), false, true);
        assert_eq!(toggle.pages, vec![0, 1, 2]);
        assert_eq!(toggle.anchor, Some(0));

        let extend = update_page_selection(3, 2, &[0, 9], Some(0), true, false);
        assert_eq!(extend.pages, vec![0, 1, 2]);
        assert_eq!(extend.anchor, Some(0));
    }

    #[test]
    fn a_stale_anchor_does_not_extend_and_is_dropped() {
        let result = update_page_selection(3, 1, &[0, 2], Some(7), true, false);
        assert_eq!(result.pages, vec![1]);
        assert_eq!(result.anchor, Some(1));
    }

    #[test]
    fn zero_pages_and_clicks_outside_the_document_are_not_errors() {
        assert_eq!(
            update_page_selection(0, 0, &[0, 1], Some(0), false, false),
            PageSelection::default()
        );
        assert_eq!(
            update_page_selection(0, 0, &[], None, true, true),
            PageSelection::default()
        );

        // A click on `page_count` makes no membership change, but stale state still sanitizes.
        let out_of_range = update_page_selection(3, 3, &[0, 1, 7], Some(7), true, false);
        assert_eq!(out_of_range.pages, vec![0, 1]);
        assert_eq!(out_of_range.anchor, None);

        // A valid in-range click on the last page still works at the type boundary.
        let last = update_page_selection(u32::MAX, u32::MAX - 1, &[], None, false, false);
        assert_eq!(last.pages, vec![u32::MAX - 1]);
        assert_eq!(last.anchor, Some(u32::MAX - 1));
    }

    #[test]
    fn duplicates_and_unsorted_input_are_canonicalized() {
        let result = update_page_selection(6, 5, &[4, 2, 4], Some(4), true, false);
        assert_eq!(result.pages, vec![2, 4, 5]);
        assert_eq!(result.anchor, Some(4));

        let empty = update_page_selection(6, 5, &[], Some(4), true, false);
        assert_eq!(empty.pages, vec![4, 5]);
        assert_eq!(empty.anchor, Some(4));
    }

    #[test]
    fn selected_pages_filter_fallback_and_clamp() {
        assert!(selected_page_indices(0, 1, &[]).is_empty());
        assert!(selected_page_indices(0, 1, &[0, 1]).is_empty());

        assert_eq!(selected_page_indices(5, 1, &[]), vec![0]);
        assert_eq!(selected_page_indices(5, 3, &[]), vec![2]);
        assert_eq!(selected_page_indices(5, 0, &[]), vec![0]);
        assert_eq!(selected_page_indices(5, 9, &[]), vec![4]);

        assert_eq!(selected_page_indices(5, 3, &[4, 0, 9]), vec![0, 4]);
        assert_eq!(selected_page_indices(5, 3, &[9, 12]), vec![2]);
        assert_eq!(selected_page_indices(5, 3, &[2, 2, 0]), vec![0, 2]);
    }

    #[test]
    fn post_edit_anchor_is_the_lowest_selected_page() {
        assert_eq!(post_page_edit_anchor(&[]), None);
        assert_eq!(post_page_edit_anchor(&[4]), Some(4));
        assert_eq!(post_page_edit_anchor(&[4, 0, 2]), Some(0));
        assert_eq!(post_page_edit_anchor(&[3, 1, 1]), Some(1));
        // The historical `Set.first` for this selection depends on the process hash seed. The
        // deterministic rule must pick the lowest page, which also proves the check would catch
        // a regression to `Set.first`.
        assert_eq!(post_page_edit_anchor(&(0..5).collect::<Vec<_>>()), Some(0));
    }

    #[test]
    fn the_returned_page_list_is_always_sorted_within_the_document() {
        let transitions = [
            (10u32, 5u32, vec![4, 2], Some(2), true, false),
            (10, 5, vec![4, 2], Some(2), false, true),
            (10, 5, vec![4, 2], Some(2), false, false),
            (3, 2, vec![9, 1, 1], Some(9), true, false),
        ];
        for (page_count, clicked, selection, anchor, extend, toggle) in transitions {
            let result =
                update_page_selection(page_count, clicked, &selection, anchor, extend, toggle);
            assert_eq!(
                result.pages,
                pages(&result.pages),
                "pages must be sorted, unique and in range"
            );
            assert!(result.pages.iter().all(|page| *page < page_count));
            assert!(result.anchor.is_none_or(|page| page < page_count));
        }
    }
}
