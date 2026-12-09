//! The layout-anchor records cross UniFFI and answer exactly like the pure session functions.
//!
//! The expected values here are not another table: each one is computed by
//! `lyra_reader_session::anchor` from the same page sizes and display inputs, then compared to
//! what the cached `LyraReaderDocument` layout returns through the exported methods. That pins
//! the FFI wiring and the record conversion, while the session crate's golden matrix pins the
//! arithmetic itself against the values frozen from the Swift shell.

use lyra_reader_ffi::api::{
    LayoutAnchorRecord, LayoutPresentationRecord, LyraReaderDocument, LyraReaderEngine,
    PaperGapRecord, ReaderLayout,
};
use lyra_reader_session::{
    DisplayLayout, DocumentLayout, LayoutAnchor, LayoutMode, PaperGap, Presentation,
};
use std::path::{Path, PathBuf};

fn fixture(name: &str) -> PathBuf {
    if let Ok(current) = std::env::current_dir() {
        for ancestor in current.ancestors() {
            let candidate = ancestor.join("tests/fixtures").join(name);
            if candidate.is_file() {
                return candidate;
            }
        }
    }
    panic!("test fixture {name:?} was not found from the current directory");
}

fn open(name: &str) -> (std::sync::Arc<LyraReaderDocument>, Vec<(f64, f64)>) {
    let path = fixture(name);
    let engine = LyraReaderEngine::new();
    let document = engine
        .open_document(path.display().to_string(), None)
        .unwrap_or_else(|error| panic!("could not open {}: {error:?}", path.display()));
    let sizes = (0..document.page_count())
        .map(|page| {
            let size = document.page_size_pt(page).expect("page size");
            (size.width_pt, size.height_pt)
        })
        .collect();
    (document, sizes)
}

fn session_layout(sizes: &[(f64, f64)], layout: ReaderLayout, gap_pt: f64) -> DocumentLayout {
    DocumentLayout::new_with_mode(
        sizes.iter().copied(),
        gap_pt,
        match layout {
            ReaderLayout::Continuous => LayoutMode::Continuous,
            ReaderLayout::Facing => LayoutMode::Facing,
        },
    )
}

fn presentation(inset: f64, extra: f64) -> LayoutPresentationRecord {
    LayoutPresentationRecord {
        inset_pt: inset,
        extra_row_gap_pt: extra,
    }
}

fn session_presentation(record: LayoutPresentationRecord) -> Presentation {
    Presentation {
        inset_pt: record.inset_pt,
        extra_row_gap_pt: record.extra_row_gap_pt,
    }
}

fn gaps() -> Vec<PaperGapRecord> {
    vec![
        PaperGapRecord {
            page: 0,
            split_pt: Some(200.0),
            gap_pt: 120.5,
        },
        PaperGapRecord {
            page: 2,
            split_pt: None,
            gap_pt: 45.25,
        },
    ]
}

fn session_gaps(records: &[PaperGapRecord]) -> Vec<PaperGap> {
    records
        .iter()
        .map(|gap| PaperGap {
            page: gap.page,
            split_pt: gap.split_pt,
            gap_pt: gap.gap_pt,
        })
        .collect()
}

#[test]
fn layout_anchor_records_round_trip_through_the_document_ffi() {
    let (document, sizes) = open("multipage.pdf");
    assert_eq!(sizes.len(), 3, "the fixture has three pages");
    let paper_gaps = gaps();
    let session_gaps = session_gaps(&paper_gaps);

    for layout in [ReaderLayout::Continuous, ReaderLayout::Facing] {
        for gap_pt in [0.0, 12.0, 12.75] {
            for (inset, extra) in [(8.0, 0.0), (11.098_765_432, 10.197_530_864)] {
                let record = presentation(inset, extra);
                let base = session_layout(&sizes, layout, gap_pt);
                let display =
                    DisplayLayout::new(&base, session_presentation(record), &session_gaps);
                let label = format!("{layout:?} gap {gap_pt} inset {inset} extra {extra}");

                assert_eq!(
                    document.display_content_height_pt(layout, gap_pt, record, paper_gaps.clone()),
                    display.content_height_pt(),
                    "{label}: content height"
                );

                for page in 0..sizes.len() as u32 {
                    assert_eq!(
                        document.display_page_top_pt(
                            page,
                            layout,
                            gap_pt,
                            record,
                            paper_gaps.clone()
                        ),
                        display.display_page_top_pt(page),
                        "{label}: display top of page {page}"
                    );
                    assert_eq!(
                        document.fitted_page_shift_pt(page, layout, gap_pt, record),
                        display.fitted_row_shift_pt(page),
                        "{label}: fitted shift of page {page}"
                    );
                }

                for index in 0..paper_gaps.len() as u32 {
                    assert_eq!(
                        document.paper_gap_top_pt(
                            index,
                            layout,
                            gap_pt,
                            record,
                            paper_gaps.clone()
                        ),
                        display.paper_gap_top_pt(index as usize),
                        "{label}: gap {index} top"
                    );
                }

                for display_y in [0.0, 8.0, 190.25, 500.0, 842.0, 2_500.0, 10_000.0] {
                    let expected_anchor = display.anchor(display_y, 0);
                    assert_eq!(
                        document.reading_layout_anchor(
                            display_y,
                            0,
                            layout,
                            gap_pt,
                            record,
                            paper_gaps.clone()
                        ),
                        expected_anchor.map(|anchor| LayoutAnchorRecord {
                            page: anchor.page,
                            offset_y_pt: anchor.offset_y_pt,
                        }),
                        "{label}: anchor at {display_y}"
                    );
                    let fallback = document.display_page_at(
                        display_y,
                        layout,
                        gap_pt,
                        record,
                        paper_gaps.clone(),
                    );
                    assert_eq!(
                        fallback,
                        display.current_page(display_y),
                        "{label}: page at {display_y}"
                    );
                    assert_eq!(
                        document.unshifted_paper_scroll_y(
                            display_y,
                            0,
                            layout,
                            gap_pt,
                            record,
                            paper_gaps.clone()
                        ),
                        display.unshifted_scroll_y_pt(display_y, 0),
                        "{label}: unshifted offset at {display_y}"
                    );
                    if let Some(expected) = expected_anchor {
                        assert_eq!(
                            document.restore_reading_layout_anchor(
                                LayoutAnchorRecord {
                                    page: expected.page,
                                    offset_y_pt: expected.offset_y_pt,
                                },
                                700.0,
                                layout,
                                gap_pt,
                                record,
                                paper_gaps.clone()
                            ),
                            display.restore_scroll_y_pt(
                                LayoutAnchor {
                                    page: expected.page,
                                    offset_y_pt: expected.offset_y_pt,
                                },
                                700.0
                            ),
                            "{label}: restore at {display_y}"
                        );
                    }
                }

                for (scroll, height, margin) in [
                    (0.0, 700.0, 0.0),
                    (400.0, 300.0, 0.0),
                    (900.0, 700.0, 1_200.0),
                    (2_500.0, 500.0, 0.0),
                ] {
                    let expected: Vec<_> = display
                        .visible_pages(scroll, height, margin)
                        .into_iter()
                        .map(|page| {
                            (
                                page.index,
                                page.top_pt,
                                page.left_pt,
                                page.width_pt,
                                page.height_pt,
                            )
                        })
                        .collect();
                    let actual: Vec<_> = document
                        .display_visible_pages(
                            scroll,
                            height,
                            margin,
                            layout,
                            gap_pt,
                            record,
                            paper_gaps.clone(),
                        )
                        .into_iter()
                        .map(|page| {
                            (
                                page.index,
                                page.top_pt,
                                page.left_pt,
                                page.width_pt.expect("known page width"),
                                page.height_pt.expect("known page height"),
                            )
                        })
                        .collect();
                    assert_eq!(
                        actual, expected,
                        "{label}: visible pages at {scroll}/{height}/{margin}"
                    );
                }
            }
        }
    }
}

#[test]
fn gap_records_do_not_change_the_source_layout() {
    let path: &Path = &fixture("multipage.pdf");
    let engine = LyraReaderEngine::new();
    let document = engine
        .open_document(path.display().to_string(), None)
        .expect("open");
    let before = (
        document.content_height_pt_for(ReaderLayout::Continuous, 12.0),
        document.page_top_pt_for(1, ReaderLayout::Continuous, 12.0),
    );
    let displayed = document.display_content_height_pt(
        ReaderLayout::Continuous,
        12.0,
        presentation(8.0, 0.0),
        gaps(),
    );
    assert!(displayed > before.0, "display space adds height");
    let after = (
        document.content_height_pt_for(ReaderLayout::Continuous, 12.0),
        document.page_top_pt_for(1, ReaderLayout::Continuous, 12.0),
    );
    assert_eq!(before, after, "the engine layout is unchanged");
}
