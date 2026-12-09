//! Replay the committed real-wheel recording through the production normalization policy.
//!
//! `tests/fixtures/mouse-wheel-gestures.json` was captured with `scripts/measure-wheel.sh` from
//! real local mouse gestures (system-delivered deltas, a 350 ms gesture boundary). The native
//! suite replays it through `WheelMotion` in `ScrollTailChecks.wheelGestureReplayChecks`; before
//! the policy moved to `lyra-reader-session` that was the only half. This test runs the same
//! fixture on every platform and pins:
//!
//! * every per-event delta, including the line → point scale and the sign;
//! * the accumulated distance of each of the 30 gestures (the exact totals below);
//! * the page ratio and the native check's slow/fast median bands;
//! * the no-tail property: the policy retains no state, so a gesture adds exactly the sum of
//!   its returned deltas and an event after a long pause starts from fresh intent.
//!
//! The fixture stores only inputs, so the expected totals are written here rather than derived
//! from the production constant. Changing the constant, the sign or the precise/line branch
//! fails both these totals and the per-event comparison. The native check remains the
//! end-to-end AppState/canvas assertion (`scrollDestinationYPt == nil`, clamping, zoom
//! conversion); the pure arithmetic it shares with every future shell is this file.

use lyra_reader_session::{POINTS_PER_LINE, WheelMotion};
use serde_json::Value;
use std::collections::BTreeMap;
use std::path::{Path, PathBuf};

/// The recording's reference page height, in points. Native checks divide by the same value.
const REFERENCE_PAGE_HEIGHT_PT: f64 = 804.0;

/// The accumulated distance of each gesture, in order, frozen from the master Swift policy.
///
/// These are `-Σ scrollingDeltaY × (precise ? 1 : 25)` evaluated with IEEE-754 doubles in the
/// fixture's event order. They are literals, not a re-evaluation of the production formula, so
/// a mutation of [`POINTS_PER_LINE`], the negated sign or the precise branch is observable.
const GESTURE_TOTALS: [f64; 30] = [
    615.7524108886719,
    744.0048217773438,
    606.8534851074219,
    797.5872039794922,
    842.8985595703125,
    830.6766510009766,
    1031.5837860107422,
    440.6414031982422,
    641.5897369384766,
    840.9656524658203,
    1753.6041259765625,
    1539.0327453613281,
    1832.2578430175781,
    1564.5267486572266,
    1539.129638671875,
    1541.982650756836,
    1552.0954132080078,
    1313.949966430664,
    1306.6902160644531,
    1782.0610046386719,
    1288.7687683105469,
    997.2606658935547,
    1120.4689025878906,
    848.089599609375,
    1121.6190338134766,
    1288.8893127441406,
    1306.9252014160156,
    1513.6707305908203,
    1068.6614990234375,
    1314.8143768310547,
];

fn fixture_path() -> PathBuf {
    if let Some(directory) = std::env::var_os("LYRA_READER_TEST_FIXTURES")
        && !directory.is_empty()
    {
        let candidate = PathBuf::from(directory).join("mouse-wheel-gestures.json");
        if candidate.is_file() {
            return candidate;
        }
    }
    Path::new(env!("CARGO_MANIFEST_DIR")).join("../../tests/fixtures/mouse-wheel-gestures.json")
}

fn number(value: &Value, field: &str) -> f64 {
    value
        .get(field)
        .and_then(Value::as_f64)
        .unwrap_or_else(|| panic!("fixture event is missing numeric {field}"))
}

fn boolean(value: &Value, field: &str) -> bool {
    value
        .get(field)
        .and_then(Value::as_bool)
        .unwrap_or_else(|| panic!("fixture event is missing boolean {field}"))
}

/// The contract for one event, written independently of the production function.
fn expected_delta(scrolling_delta_y: f64, precise: bool) -> f64 {
    -scrolling_delta_y * if precise { 1.0 } else { 25.0 }
}

fn median(values: &mut [f64]) -> f64 {
    values.sort_by(|a, b| a.partial_cmp(b).expect("finite page ratios"));
    (values[(values.len() - 1) / 2] + values[values.len() / 2]) / 2.0
}

#[test]
fn the_recorded_wheel_gestures_replay_through_the_production_policy() {
    let path = fixture_path();
    let data = std::fs::read(&path).unwrap_or_else(|error| {
        panic!(
            "read the committed wheel fixture at {}: {error}",
            path.display()
        )
    });
    let recording: Value =
        serde_json::from_slice(&data).expect("mouse-wheel-gestures.json is valid JSON");

    assert_eq!(
        recording["reference_page_height_pt"].as_f64(),
        Some(REFERENCE_PAGE_HEIGHT_PT),
        "the recording's reference page height is part of the frozen contract"
    );
    let gestures = recording["gestures"]
        .as_array()
        .expect("the recording has a gestures array");
    assert_eq!(
        gestures.len(),
        GESTURE_TOTALS.len(),
        "the fixture and its frozen totals describe the same gestures"
    );

    let mut pages_by_mode: BTreeMap<String, Vec<f64>> = BTreeMap::new();
    let mut event_count = 0_usize;

    for (index, gesture) in gestures.iter().enumerate() {
        let mode = gesture["mode"]
            .as_str()
            .expect("every gesture has a mode")
            .to_owned();
        let events = gesture["events"]
            .as_array()
            .expect("every gesture has an events array");
        assert!(!events.is_empty(), "gesture {index} ({mode}) has no events");

        let motion = WheelMotion::new();
        let mut accumulated = 0.0_f64;
        let mut expected_accumulated = 0.0_f64;

        for event in events {
            let timestamp = number(event, "t");
            let scrolling_delta_y = number(event, "dy");
            let precise = boolean(event, "precise");

            let delta = motion.delta(scrolling_delta_y, precise, timestamp);
            let expected = expected_delta(scrolling_delta_y, precise);
            assert_eq!(
                delta, expected,
                "gesture {index} ({mode}), event {event_count}: dy={scrolling_delta_y} \
                 precise={precise} must become {expected} points"
            );

            accumulated += delta;
            expected_accumulated += expected;
            assert_eq!(
                accumulated, expected_accumulated,
                "gesture {index} ({mode}): accumulated distance is exactly the sum of deltas"
            );
            assert_eq!(
                motion,
                WheelMotion::new(),
                "gesture {index} ({mode}): a wheel event leaves no velocity/tail state"
            );
            event_count += 1;
        }

        // No queued remainder: an extra call after the gesture is identical to a fresh policy,
        // and a long pause cannot add distance the event did not ask for.
        let last = events.last().expect("nonempty event list");
        let after_pause = motion.delta(
            number(last, "dy"),
            boolean(last, "precise"),
            number(last, "t") + 600.0,
        );
        assert_eq!(
            after_pause,
            WheelMotion::new().delta(
                number(last, "dy"),
                boolean(last, "precise"),
                number(last, "t")
            ),
            "gesture {index} ({mode}): no tail or acceleration debt survives the final event"
        );

        assert_eq!(
            accumulated, GESTURE_TOTALS[index],
            "gesture {index} ({mode}) accumulated distance"
        );
        pages_by_mode
            .entry(mode)
            .or_default()
            .push(accumulated.abs() / REFERENCE_PAGE_HEIGHT_PT);
    }

    assert_eq!(event_count, 273, "the recording's event count is frozen");
    assert_eq!(
        pages_by_mode["slow"].len(),
        14,
        "slow gestures in the recording"
    );
    assert_eq!(
        pages_by_mode["fast"].len(),
        16,
        "fast gestures in the recording"
    );
    assert_eq!(
        POINTS_PER_LINE, 25.0,
        "the fixture totals were calibrated at 25 points per line"
    );

    let slow = median(pages_by_mode.get_mut("slow").expect("slow gestures"));
    let fast = median(pages_by_mode.get_mut("fast").expect("fast gestures"));
    assert!(
        (0.7..=1.5).contains(&slow),
        "the median slow flick travels about one page, got {slow}"
    );
    assert!(
        (1.5..=2.5).contains(&fast),
        "the median quick flick travels about two pages, got {fast}"
    );
}

#[test]
fn a_wheel_event_never_schedules_a_tail() {
    // The production policy has no destination, velocity or accumulator. Reusing it for a burst
    // and rebuilding it per event produce the same deltas, and nothing is owed after the last
    // event beyond the distance that event returned. The native `scrollTailDriverChecks` proves
    // the AppState consequence (`scrollDestinationYPt == nil`); this is the pure-policy half.
    let events = [
        (-1.0, false),
        (-2.5, true),
        (1.0, false),
        (0.0, true),
        (21.0, false),
    ];
    let reused = WheelMotion::new();
    let mut sum = 0.0;
    for (index, (dy, precise)) in events.iter().enumerate() {
        let timestamp = 100.0 + index as f64 * 0.008;
        let fresh = WheelMotion::new().delta(*dy, *precise, timestamp);
        let from_reused = reused.delta(*dy, *precise, timestamp);
        assert_eq!(from_reused, fresh);
        sum += from_reused;
        assert_eq!(reused, WheelMotion::new(), "no accumulator is published");
    }
    assert_eq!(
        sum,
        events
            .iter()
            .map(|(dy, precise)| expected_delta(*dy, *precise))
            .sum::<f64>(),
        "the gesture's distance is exactly the events' deltas"
    );
}
