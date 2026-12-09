//! Frozen Qt reading-adapter matrix.
//!
//! The Qt shell used to normalize wheel events, map a conversation gap to/from the saved
//! reading offset, compose the inserted-paper row/page snapshot, and resolve its thumbnail
//! selection in QML/C++. This fixture records those outputs before they were routed through the
//! shared session rules, and this test replays every field through the desktop adapters.
//!
//! `pageSelection[].pre` keeps the old Qt answers (including the two refusals) so the intentional
//! change is visible next to the shared result; `post` is what the adapters must return now.
use crate::Buffer;
use lyra_reader_session::wheel::POINTS_PER_LINE;
use serde_json::Value;
use std::path::Path;

fn golden() -> Value {
    let path = Path::new(env!("CARGO_MANIFEST_DIR"))
        .join("../../tests/fixtures/desktop-reading-adapters-golden.json");
    serde_json::from_slice(&std::fs::read(path).expect("reading-adapter golden"))
        .expect("reading-adapter golden JSON")
}

fn number(value: &Value, key: &str) -> f64 {
    value
        .get(key)
        .and_then(Value::as_f64)
        .unwrap_or_else(|| panic!("missing numeric {key} in {value}"))
}

fn frozen_legacy_wheel(case: &Value) -> f64 {
    let precise = case["precise"].as_bool().expect("precise");
    if precise {
        number(case, "pixel")
    } else {
        let lines = number(case, "lines");
        number(case, "angle") * (POINTS_PER_LINE * lines / 120.0)
    }
}

#[test]
fn frozen_qt_wheel_matrix_replays_through_the_shared_policy() {
    let golden = golden();
    let cases = golden["wheel"].as_array().expect("wheel cases");
    assert!(
        cases.len() >= 24,
        "the wheel matrix must stay representative"
    );
    for case in cases {
        let precise = case["precise"].as_bool().expect("precise");
        let pixel = number(case, "pixel");
        let angle = number(case, "angle");
        let lines = number(case, "lines");
        let legacy = frozen_legacy_wheel(case);
        // The frozen Qt signal value is what the old QML emitted and consumers subtracted.
        assert_eq!(
            legacy,
            number(case, "legacy"),
            "frozen legacy value: {case}"
        );
        let delta = crate::wheel::scroll_delta(pixel, angle, precise, lines);
        assert_eq!(delta, number(case, "offset"), "shared offset delta: {case}");
        // The desktop bridge is the same function.
        assert_eq!(
            crate::wheel::lyra_reader_desktop_wheel_scroll_delta(pixel, angle, precise, lines),
            delta
        );
        // The sign is the only difference between the old signal and the shared offset; the
        // magnitude must be identical, which also pins the association for line devices.
        assert_eq!(delta, -legacy, "negative legacy magnitude: {case}");
    }
    assert_eq!(
        crate::wheel::lyra_reader_desktop_wheel_points_per_line(),
        POINTS_PER_LINE
    );
}

#[test]
fn frozen_qt_zoom_offsets_replay_through_the_session_rule() {
    let golden = golden();
    let cases = golden["zoom"].as_array().expect("zoom cases");
    assert!(cases.len() >= 8, "the zoom matrix must stay representative");
    for case in cases {
        let expected = number(case, "expected");
        let actual = crate::lyra_reader_desktop_zoom_offset(
            number(case, "offset"),
            number(case, "anchor"),
            number(case, "old_zoom"),
            number(case, "new_zoom"),
        );
        assert_eq!(actual, expected, "zoom case: {case}");
    }
}

#[test]
fn frozen_qt_paper_snapshot_replays_through_the_display_layout() {
    let golden = golden();
    let cases = golden["paper"].as_array().expect("paper cases");
    assert!(
        cases.len() >= 12,
        "the paper matrix must stay representative"
    );
    for case in cases {
        let sizes: Vec<(f64, f64)> = case["sizes"]
            .as_array()
            .expect("sizes")
            .iter()
            .map(|size| {
                (
                    size["width"].as_f64().expect("width"),
                    size["height"].as_f64().expect("height"),
                )
            })
            .collect();
        let source = lyra_reader_session::DocumentLayout::new(sizes, 12.0);
        let actual = crate::document::layout_value(&source, &case["request"])
            .unwrap_or_else(|error| panic!("{} failed: {error}", case["label"]));
        assert_eq!(
            actual, case["response"],
            "{} must replay field-for-field",
            case["label"]
        );
    }
}

fn desktop_page_selection(request: &Value) -> Result<Value, String> {
    use crate::page_selection::SelectionRequest;
    let selected: Vec<u32> = request["selected"]
        .as_array()
        .expect("selected")
        .iter()
        .map(|page| page.as_u64().expect("page") as u32)
        .collect();
    let request = SelectionRequest {
        page_count: request["page_count"].as_u64().expect("page_count") as u32,
        page: request["page"].as_u64().expect("page") as u32,
        intent: request["intent"].as_u64().expect("intent") as u32,
        anchor: request["anchor"].as_i64().expect("anchor"),
        selected: selected.as_ptr(),
        selected_len: selected.len(),
    };
    let mut output = Buffer {
        data: std::ptr::null_mut(),
        len: 0,
    };
    let mut error = Buffer {
        data: std::ptr::null_mut(),
        len: 0,
    };
    // SAFETY: the request and its selected array use live local storage, and the output slots
    // are distinct, aligned and empty for the call.
    let ok = unsafe {
        crate::page_selection::lyra_reader_desktop_page_selection_update(
            &request,
            &mut output,
            &mut error,
        )
    };
    if !ok {
        // SAFETY: the adapter wrote one error buffer that this test owns and frees once.
        let message = unsafe {
            String::from_utf8_lossy(std::slice::from_raw_parts(error.data, error.len)).into_owned()
        };
        // SAFETY: `error` is the owner returned by the adapter and is retired exactly once.
        unsafe { crate::lyra_reader_desktop_buffer_free(error) };
        return Err(message);
    }
    // SAFETY: the adapter wrote one output buffer that this test owns and frees once.
    let value = unsafe {
        serde_json::from_slice(std::slice::from_raw_parts(output.data, output.len))
            .expect("page selection JSON")
    };
    // SAFETY: `output` is the owner returned by the adapter and is retired exactly once.
    unsafe { crate::lyra_reader_desktop_buffer_free(output) };
    Ok(value)
}

#[test]
fn frozen_qt_page_selection_matrix_replays_through_the_shared_policy() {
    let golden = golden();
    let cases = golden["pageSelection"].as_array().expect("selection cases");
    assert!(
        cases.len() >= 10,
        "the selection matrix must stay representative"
    );
    let mut differences = 0usize;
    for case in cases {
        let actual = desktop_page_selection(&case["request"]);
        match actual {
            Ok(value) => assert_eq!(value, case["post"], "{}: {case}", case["label"]),
            Err(message) => assert_eq!(
                case["post"].get("error").and_then(Value::as_str),
                Some(message.as_str()),
                "{}: {case}",
                case["label"]
            ),
        }
        // Every difference from the historical Qt answer is the removal of a refusal: a stale
        // page/anchor or an out-of-document click now sanitizes instead of failing.
        assert!(
            case["pre"] == case["post"] || case["pre"].get("error").is_some(),
            "an accepted case must not change its result: {case}"
        );
        if case["pre"].get("error").is_some() && case["post"].get("error").is_none() {
            differences += 1;
        }
    }
    assert_eq!(
        differences, 4,
        "a stale anchor/selection and an out-of-document or zero-page click adopt the shared rule"
    );
}

#[test]
fn frozen_qt_post_edit_anchor_replays_through_the_shared_rule() {
    let golden = golden();
    for case in golden["postEditAnchor"]
        .as_array()
        .expect("post-edit anchor cases")
    {
        let selected: Vec<u32> = case["selected"]
            .as_array()
            .expect("selected")
            .iter()
            .map(|page| page.as_u64().expect("page") as u32)
            .collect();
        // SAFETY: the vec is live for the call; null is permitted only for an empty slice.
        let actual = unsafe {
            crate::page_selection::lyra_reader_desktop_page_selection_edit_anchor(
                if selected.is_empty() {
                    std::ptr::null()
                } else {
                    selected.as_ptr()
                },
                selected.len(),
            )
        };
        assert_eq!(actual, case["expected"].as_i64().expect("anchor"), "{case}");
    }
}
