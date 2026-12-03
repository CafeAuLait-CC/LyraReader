//! Explicit page-operation targets, independent of the page being read.
//!
//! This freezes the native thumbnail policy: extend unions an inclusive range
//! without moving its anchor; toggle updates the anchor even when removing it.
use lyra_reader_core::{ErrorCode, LyraReaderError, Result, Severity};
use std::collections::BTreeSet;

/// Bounds file-controlled range materialization, without restricting document reading.
pub const PAGE_SELECTION_LIMIT: usize = 65_536;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum PageSelectionIntent {
    Replace,
    Toggle,
    Extend,
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct PageSelection {
    pub pages: Vec<u32>,
    pub anchor: Option<u32>,
}

fn invalid(message: &str) -> LyraReaderError {
    LyraReaderError::new(ErrorCode::InvalidArgument, message).with_severity(Severity::Recoverable)
}

pub fn update_page_selection(
    page_count: u32,
    selected: &[u32],
    anchor: Option<u32>,
    page: u32,
    intent: PageSelectionIntent,
) -> Result<PageSelection> {
    if page_count == 0 || page >= page_count {
        return Err(invalid(
            "The page selection target is outside the document.",
        ));
    }
    if selected.len() > PAGE_SELECTION_LIMIT {
        return Err(invalid("Select a smaller range of pages."));
    }
    if selected.iter().any(|&p| p >= page_count) || anchor.is_some_and(|p| p >= page_count) {
        return Err(invalid(
            "The page selection belongs to a different document revision.",
        ));
    }
    let mut pages: BTreeSet<u32> = selected.iter().copied().collect();
    let next_anchor = match (intent, anchor) {
        (PageSelectionIntent::Extend, Some(anchor)) => {
            let first = anchor.min(page);
            let last = anchor.max(page);
            let span = u64::from(last) - u64::from(first) + 1;
            let overlap = pages.range(first..=last).count();
            let count = pages.len() as u64 + span - overlap as u64;
            if count > PAGE_SELECTION_LIMIT as u64 {
                return Err(invalid("Select a smaller range of pages."));
            }
            pages.extend(first..=last);
            Some(anchor)
        }
        (PageSelectionIntent::Toggle, _) => {
            if !pages.remove(&page) {
                if pages.len() == PAGE_SELECTION_LIMIT {
                    return Err(invalid("Select a smaller range of pages."));
                }
                pages.insert(page);
            }
            Some(page)
        }
        (PageSelectionIntent::Replace | PageSelectionIntent::Extend, _) => {
            pages.clear();
            pages.insert(page);
            Some(page)
        }
    };
    Ok(PageSelection {
        pages: pages.into_iter().collect(),
        anchor: next_anchor,
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn native_modifier_sequence_keeps_disjoint_targets_and_a_removed_anchor() {
        let replace =
            update_page_selection(10, &[], None, 1, PageSelectionIntent::Replace).unwrap();
        let toggle = update_page_selection(
            10,
            &replace.pages,
            replace.anchor,
            6,
            PageSelectionIntent::Toggle,
        )
        .unwrap();
        assert_eq!(
            toggle,
            PageSelection {
                pages: vec![1, 6],
                anchor: Some(6)
            }
        );
        let extend = update_page_selection(
            10,
            &toggle.pages,
            toggle.anchor,
            4,
            PageSelectionIntent::Extend,
        )
        .unwrap();
        assert_eq!(
            extend,
            PageSelection {
                pages: vec![1, 4, 5, 6],
                anchor: Some(6)
            }
        );
        let remove = update_page_selection(
            10,
            &extend.pages,
            extend.anchor,
            6,
            PageSelectionIntent::Toggle,
        )
        .unwrap();
        assert_eq!(
            remove,
            PageSelection {
                pages: vec![1, 4, 5],
                anchor: Some(6)
            }
        );
        let reverse = update_page_selection(
            10,
            &remove.pages,
            remove.anchor,
            8,
            PageSelectionIntent::Extend,
        )
        .unwrap();
        assert_eq!(
            reverse,
            PageSelection {
                pages: vec![1, 4, 5, 6, 7, 8],
                anchor: Some(6)
            }
        );
    }
    #[test]
    fn missing_anchor_replaces_and_duplicates_are_canonicalized() {
        assert_eq!(
            update_page_selection(5, &[4, 2, 4], None, 1, PageSelectionIntent::Extend).unwrap(),
            PageSelection {
                pages: vec![1],
                anchor: Some(1)
            }
        );
        assert_eq!(
            update_page_selection(5, &[4, 2, 4], Some(4), 3, PageSelectionIntent::Toggle).unwrap(),
            PageSelection {
                pages: vec![2, 3, 4],
                anchor: Some(3)
            }
        );
        assert_eq!(
            update_page_selection(5, &[2], Some(2), 2, PageSelectionIntent::Toggle).unwrap(),
            PageSelection {
                pages: vec![],
                anchor: Some(2)
            }
        );
    }
    #[test]
    fn invalid_inputs_and_huge_ranges_fail_before_range_allocation() {
        for (count, pages, anchor, page) in [
            (0, vec![], None, 0),
            (2, vec![2], None, 0),
            (2, vec![], Some(2), 0),
            (2, vec![0], Some(0), 2),
        ] {
            let old = pages.clone();
            let err =
                update_page_selection(count, &pages, anchor, page, PageSelectionIntent::Extend)
                    .unwrap_err();
            assert_eq!(err.code, ErrorCode::InvalidArgument);
            assert_eq!(err.severity, Severity::Recoverable);
            assert_eq!(pages, old);
        }
        assert!(
            update_page_selection(
                u32::MAX,
                &[],
                Some(0),
                u32::MAX - 1,
                PageSelectionIntent::Extend
            )
            .is_err()
        );
        let too_many = vec![0; PAGE_SELECTION_LIMIT + 1];
        assert!(
            update_page_selection(1, &too_many, None, 0, PageSelectionIntent::Replace).is_err()
        );
    }

    #[test]
    fn union_budget_counts_overlap_and_allows_removing_from_a_full_selection() {
        let last = PAGE_SELECTION_LIMIT as u32 - 1;
        let full = update_page_selection(
            last + 2,
            &[0, last],
            Some(0),
            last,
            PageSelectionIntent::Extend,
        )
        .unwrap();
        assert_eq!(full.pages.len(), PAGE_SELECTION_LIMIT);
        assert_eq!(
            update_page_selection(
                last + 2,
                &full.pages,
                Some(0),
                last,
                PageSelectionIntent::Extend
            )
            .unwrap(),
            full
        );
        assert!(
            update_page_selection(
                last + 2,
                &full.pages,
                Some(0),
                last + 1,
                PageSelectionIntent::Toggle
            )
            .is_err()
        );
        assert_eq!(
            update_page_selection(
                last + 2,
                &full.pages,
                Some(0),
                last,
                PageSelectionIntent::Toggle
            )
            .unwrap()
            .pages
            .len(),
            PAGE_SELECTION_LIMIT - 1
        );
    }
}
