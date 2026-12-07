//! The Swift oracle for the three shared text-domain features.
//!
//! `tests/fixtures/text-domain-oracle.json` is written by the check binary
//! (`LyraReaderChecks --write-text-domain-oracle`) from the current Swift reference. This test
//! rebuilds the same pages from the stored character boxes and asserts that the Rust
//! implementation reproduces every field exactly:
//!
//! * translation blocks and targets — ranges, rects, line-rect order, source text, font size,
//!   `isBlock`, target order;
//! * citation title and display-title case, including malformed and unclosed quotes;
//! * annotation map text, character offsets, spans and sentence clusters.
//!
//! Floats are compared by bit pattern: this fixture pins geometry, so a one-ulp drift is a
//! failure, not a tolerance decision.

use lyra_reader_core::{PageIndex, Point, Rect};
use lyra_reader_text::{
    AnnotationSpanRequest, CharBox, TextPage, Utf16Range, annotation_clusters,
    annotation_sentence_containing, annotation_spans, annotation_text_map, annotation_text_slice,
    citation_title, display_title, translation_blocks, translation_targets,
};
use serde_json::Value;
use std::path::PathBuf;

fn fixture() -> PathBuf {
    if let Some(override_dir) = std::env::var_os("LYRA_READER_TEST_FIXTURES")
        && !override_dir.is_empty()
    {
        let candidate = PathBuf::from(override_dir).join("text-domain-oracle.json");
        if candidate.is_file() {
            return candidate;
        }
    }
    if let Ok(current) = std::env::current_dir() {
        for ancestor in current.ancestors() {
            let candidate = ancestor
                .join("tests/fixtures")
                .join("text-domain-oracle.json");
            if candidate.is_file() {
                return candidate;
            }
        }
    }
    panic!("text-domain-oracle.json not found");
}

fn number(value: &Value) -> f64 {
    value.as_f64().expect("number")
}

fn u32_value(value: &Value) -> u32 {
    value.as_u64().expect("u32") as u32
}

fn rect(value: &Value) -> Rect {
    let row = value.as_array().expect("rect array");
    Rect::new(
        number(&row[0]),
        number(&row[1]),
        number(&row[2]),
        number(&row[3]),
    )
}

fn inclusive_range(value: &Value) -> (u32, u32) {
    let row = value.as_array().expect("range array");
    (u32_value(&row[0]), u32_value(&row[1]))
}

fn utf16_range(value: &Value) -> Utf16Range {
    let (start, end) = inclusive_range(value);
    Utf16Range::new(start, end)
}

fn chars(value: &Value) -> Vec<CharBox> {
    value
        .as_array()
        .expect("chars array")
        .iter()
        .map(|row| {
            let row = row.as_array().expect("char row");
            let rect = Rect::new(
                number(&row[1]),
                number(&row[2]),
                number(&row[3]),
                number(&row[4]),
            );
            CharBox {
                rect,
                origin: Point::new(rect.origin.x, rect.origin.y),
                unicode: u32_value(&row[0]),
                font_size: rect.size.height,
                logical_order: 0,
            }
        })
        .collect()
}

fn page(chars: Vec<CharBox>, index: u32) -> TextPage {
    TextPage {
        page: PageIndex(index),
        chars,
        blocks: Vec::new(),
        text: String::new(),
        is_generated: false,
        has_unicode_map_error: false,
    }
}

fn assert_rect(actual: Rect, expected: Rect, path: &str) {
    let actual = [
        actual.min_x(),
        actual.min_y(),
        actual.size.width,
        actual.size.height,
    ];
    let expected = [
        expected.min_x(),
        expected.min_y(),
        expected.size.width,
        expected.size.height,
    ];
    for (field, (actual, expected)) in ["minX", "minY", "width", "height"]
        .iter()
        .zip(actual.iter().zip(expected.iter()))
    {
        assert_eq!(
            actual.to_bits(),
            expected.to_bits(),
            "{path}.{field}: expected {expected:?}, got {actual:?}"
        );
    }
}

fn assert_block(actual: &lyra_reader_text::TranslationBlock, expected: &Value, path: &str) {
    assert_eq!(actual.page, u32_value(&expected["page"]), "{path}.page");
    assert_eq!(
        (actual.range.0, actual.range.1),
        inclusive_range(&expected["range"]),
        "{path}.range"
    );
    assert_rect(
        actual.rect,
        rect(&expected["rect"]),
        &format!("{path}.rect"),
    );
    let expected_lines = expected["lineRects"].as_array().expect("lineRects");
    assert_eq!(
        actual.line_rects.len(),
        expected_lines.len(),
        "{path}.lineRects count"
    );
    for (index, expected_line) in expected_lines.iter().enumerate() {
        assert_rect(
            actual.line_rects[index],
            rect(expected_line),
            &format!("{path}.lineRects[{index}]"),
        );
    }
    assert_eq!(
        actual.source_text,
        expected["sourceText"].as_str().expect("sourceText"),
        "{path}.sourceText"
    );
    assert_eq!(
        actual.source_font_pt.to_bits(),
        number(&expected["sourceFontPt"]).to_bits(),
        "{path}.sourceFontPt"
    );
}

#[test]
fn rust_translation_blocks_and_targets_match_the_frozen_swift_oracle() {
    let root: Value =
        serde_json::from_str(&std::fs::read_to_string(fixture()).expect("read oracle"))
            .expect("parse oracle");
    let pages = root["translation"]["pages"]
        .as_array()
        .expect("translation.pages");
    assert!(pages.len() >= 5);
    let mut blocks_checked = 0;
    let mut targets_checked = 0;
    for raw_page in pages {
        let name = raw_page["name"].as_str().expect("page name");
        let page_number = u32_value(&raw_page["page"]);
        let text_page = page(chars(&raw_page["chars"]), page_number);

        let actual_blocks = translation_blocks(page_number, &text_page);
        let expected_blocks = raw_page["blocks"].as_array().expect("blocks");
        assert_eq!(
            actual_blocks.len(),
            expected_blocks.len(),
            "{name}.blocks count"
        );
        for (index, expected) in expected_blocks.iter().enumerate() {
            assert_block(
                &actual_blocks[index],
                expected,
                &format!("{name}.blocks[{index}]"),
            );
            blocks_checked += 1;
        }

        for (index, target_case) in raw_page["targets"]
            .as_array()
            .expect("targets")
            .iter()
            .enumerate()
        {
            let selection = inclusive_range(&target_case["selection"]);
            let actual = translation_targets(page_number, selection, &text_page);
            let expected = target_case["targets"].as_array().expect("targets array");
            assert_eq!(
                actual.len(),
                expected.len(),
                "{name}.targets[{index}] count for selection {selection:?}"
            );
            for (target_index, expected_target) in expected.iter().enumerate() {
                let path = format!("{name}.targets[{index}][{target_index}]");
                let target = &actual[target_index];
                assert_eq!(
                    target.page,
                    u32_value(&expected_target["page"]),
                    "{path}.page"
                );
                assert_eq!(
                    (target.range.0, target.range.1),
                    inclusive_range(&expected_target["range"]),
                    "{path}.range"
                );
                assert_rect(
                    target.rect,
                    rect(&expected_target["rect"]),
                    &format!("{path}.rect"),
                );
                let expected_lines = expected_target["lineRects"].as_array().expect("lineRects");
                assert_eq!(
                    target.line_rects.len(),
                    expected_lines.len(),
                    "{path}.lineRects count"
                );
                for (line_index, expected_line) in expected_lines.iter().enumerate() {
                    assert_rect(
                        target.line_rects[line_index],
                        rect(expected_line),
                        &format!("{path}.lineRects[{line_index}]"),
                    );
                }
                assert_eq!(
                    target.source_text,
                    expected_target["sourceText"].as_str().expect("sourceText"),
                    "{path}.sourceText"
                );
                assert_eq!(
                    target.source_font_pt.to_bits(),
                    number(&expected_target["sourceFontPt"]).to_bits(),
                    "{path}.sourceFontPt"
                );
                assert_eq!(
                    target.is_block,
                    expected_target["isBlock"].as_bool().expect("isBlock"),
                    "{path}.isBlock"
                );
                targets_checked += 1;
            }
        }
    }
    assert!(blocks_checked >= 16, "checked {blocks_checked} blocks");
    assert!(targets_checked >= 30, "checked {targets_checked} targets");
}

#[test]
fn rust_citation_titles_match_the_frozen_swift_oracle() {
    let root: Value =
        serde_json::from_str(&std::fs::read_to_string(fixture()).expect("read oracle"))
            .expect("parse oracle");
    let cases = root["preview"].as_array().expect("preview");
    assert!(cases.len() >= 25);
    let mut titles = 0;
    for (index, case) in cases.iter().enumerate() {
        let raw = case["raw"].as_str().expect("raw");
        let actual = citation_title(raw);
        let expected = if case["title"].is_null() {
            None
        } else {
            Some(case["title"].as_str().expect("title").to_string())
        };
        assert_eq!(actual, expected, "preview[{index}] title for {raw:?}");
        let expected_heading = case["heading"].as_str().expect("heading");
        assert_eq!(
            display_title(&actual.unwrap_or_else(|| "Reference".to_string())),
            expected_heading,
            "preview[{index}] heading"
        );
        if expected.is_some() {
            titles += 1;
        }
    }
    assert!(titles >= 15, "checked {titles} extracted titles");
}

#[test]
fn rust_annotation_maps_spans_and_clusters_match_the_frozen_swift_oracle() {
    let root: Value =
        serde_json::from_str(&std::fs::read_to_string(fixture()).expect("read oracle"))
            .expect("parse oracle");
    let cases = root["annotations"].as_array().expect("annotations");
    assert!(cases.len() >= 4);
    let mut spans_checked = 0;
    for case in cases {
        let name = case["name"].as_str().expect("annotation case name");
        let list = chars(&case["chars"]);
        let map = annotation_text_map(&list);
        assert_eq!(
            map.text,
            case["mapText"].as_str().expect("mapText"),
            "{name}.mapText"
        );
        let expected_offsets = case["offsets"].as_array().expect("offsets");
        assert_eq!(
            map.chars.len(),
            expected_offsets.len(),
            "{name}.offsets count"
        );
        for (index, expected) in expected_offsets.iter().enumerate() {
            let row = expected.as_array().expect("offset row");
            let expected_row = (u32_value(&row[0]), u32_value(&row[1]), u32_value(&row[2]));
            let actual = map.chars[index];
            assert_eq!(
                (actual.char_index, actual.start, actual.end),
                expected_row,
                "{name}.offsets[{index}]"
            );
        }

        let sentences: Vec<Utf16Range> = case["sentences"]
            .as_array()
            .expect("sentences")
            .iter()
            .map(utf16_range)
            .collect();
        let requests: Vec<AnnotationSpanRequest> = case["requests"]
            .as_array()
            .expect("requests")
            .iter()
            .map(|request| AnnotationSpanRequest {
                id: request["id"].as_str().expect("request id").to_string(),
                quads: request["quads"]
                    .as_array()
                    .expect("quads")
                    .iter()
                    .map(rect)
                    .collect(),
                range: (u32_value(&request["start"]), u32_value(&request["end"])),
            })
            .collect();
        let actual_spans = annotation_spans(&map, &requests);
        let expected_spans = case["spans"].as_array().expect("spans");
        assert_eq!(
            actual_spans.len(),
            expected_spans.len(),
            "{name}.spans count"
        );
        for (index, expected) in expected_spans.iter().enumerate() {
            assert_eq!(
                actual_spans[index].id,
                expected["id"].as_str().expect("span id"),
                "{name}.spans[{index}].id"
            );
            let expected_range = if expected["range"].is_null() {
                None
            } else {
                Some(utf16_range(&expected["range"]))
            };
            assert_eq!(
                actual_spans[index].range, expected_range,
                "{name}.spans[{index}].range"
            );
            if actual_spans[index].range.is_some() {
                spans_checked += 1;
            }
        }

        // Only resolved spans participate, exactly like the Swift build path, which skips an
        // annotation when its quads or character range resolve to no text. Keep the original
        // span index so cluster ids address `actual_spans`, not the filtered slice.
        let resolved: Vec<(usize, Utf16Range)> = actual_spans
            .iter()
            .enumerate()
            .filter_map(|(index, span)| span.range.map(|range| (index, range)))
            .collect();
        let mark_ranges: Vec<Utf16Range> = resolved.iter().map(|(_, range)| *range).collect();
        let actual_clusters = annotation_clusters(&mark_ranges, &sentences);
        let expected_clusters = case["clusters"].as_array().expect("clusters");
        assert_eq!(
            actual_clusters.len(),
            expected_clusters.len(),
            "{name}.clusters count"
        );
        for (index, expected) in expected_clusters.iter().enumerate() {
            let cluster = &actual_clusters[index];
            assert_eq!(
                cluster.range.start,
                u32_value(&expected["start"]),
                "{name}.clusters[{index}].start"
            );
            assert_eq!(
                annotation_text_slice(&map.text, cluster.range),
                expected["text"].as_str().expect("cluster text"),
                "{name}.clusters[{index}].text"
            );
            let expected_ids: Vec<&str> = expected["ids"]
                .as_array()
                .expect("cluster ids")
                .iter()
                .map(|value| value.as_str().expect("id"))
                .collect();
            let actual_ids: Vec<&str> = cluster
                .marks
                .iter()
                .map(|mark| actual_spans[resolved[*mark].0].id.as_str())
                .collect();
            assert_eq!(actual_ids, expected_ids, "{name}.clusters[{index}].ids");
            for mark in &cluster.marks {
                let expanded = annotation_sentence_containing(&sentences, mark_ranges[*mark]);
                assert_eq!(
                    expanded, cluster.range,
                    "{name}.clusters[{index}] sentence expansion"
                );
            }
        }
    }
    assert!(spans_checked >= 10, "checked {spans_checked} spans");
}
