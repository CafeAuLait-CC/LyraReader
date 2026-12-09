//! Qt wheel normalization at the desktop boundary.
//!
//! `lyra_reader_session::wheel` owns the policy: negate Y because the reader stores a top-origin
//! offset, keep a precise device's screen points, and treat one line-based notch as
//! [`POINTS_PER_LINE`] screen points. Qt does not report the same units as AppKit, so this
//! adapter is the one place that maps a Qt event onto the shared policy:
//!
//! * a precise device reports device pixels in `pixelDelta` — identical to the policy's screen
//!   points at the shell's 1:1 logical/device scale, so the value passes through;
//! * a line-based notch reports 120 angle units (eighths of a degree) and the platform's
//!   lines-per-detent hint (`Qt.styleHints.wheelScrollLines`), which is the policy's line count.
//!
//! The frozen Qt view used `angle × (POINTS_PER_LINE × lines / 120)` and subtracted it from the
//! content offset. This adapter returns the shared **offset delta**, so the Qt view adds it. The
//! multiplication order is kept exactly: computing the line count first and letting the policy
//! multiply by 25 changes the last bits for some `lines` values (for example 5 or 2.5), and the
//! frozen matrix is compared bit-for-bit. The test below proves the relation to
//! [`WheelMotion::delta`] is the same rule, not a second one.
//!
//! The function is total, like the policy: zero, negative, subnormal, large and non-finite
//! values follow ordinary `f64` arithmetic and the shell drops a zero result.
//!
//! # Why the bridge is called per event
//!
//! The Qt view calls this through one C++ `Q_INVOKABLE` per axis (see `apps/desktop-qt/src/
//! WheelPolicy.cpp`). It is a pure `f64` operation: no allocation, no lock, no I/O, no document
//! access. That is far below one wheel event's dispatch cost and the frame budget, so the extra
//! QML→C++→Rust hop is not observable; keeping the arithmetic in Rust is what removes the
//! duplicate QML formula.

use lyra_reader_session::wheel::{POINTS_PER_LINE, WheelMotion};

/// One Qt wheel detent, in eighths of a degree.
const QT_ANGLE_UNITS_PER_DETENT: f64 = 120.0;

/// Converts one Qt wheel axis into a top-origin scroll offset delta.
///
/// `pixel_delta` is `QQuickWheelEvent.pixelDelta` for the same axis and `angle_delta` its
/// `angleDelta`; `precise` is true when either pixel component is non-zero (the Qt view's
/// existing device test); `wheel_scroll_lines` is `Qt.styleHints.wheelScrollLines`. The Qt view
/// calls this once per axis with that axis's two values.
pub fn scroll_delta(
    pixel_delta: f64,
    angle_delta: f64,
    precise: bool,
    wheel_scroll_lines: f64,
) -> f64 {
    if precise {
        // The policy's precise branch is exactly `-pixel_delta`; use it so the sign lives once.
        WheelMotion::new().delta(pixel_delta, true, 0.0)
    } else {
        // Keep the frozen Qt association (`angle * unit`, unit = 25 × lines / 120) after the
        // policy's sign. `POINTS_PER_LINE` still comes from the session policy.
        -(angle_delta * (POINTS_PER_LINE * wheel_scroll_lines / QT_ANGLE_UNITS_PER_DETENT))
    }
}

/// The shared line-based constant, for the shell and its checks.
#[unsafe(no_mangle)]
pub extern "C" fn lyra_reader_desktop_wheel_points_per_line() -> f64 {
    POINTS_PER_LINE
}

/// One bridge entry per wheel axis; returns the offset delta documented on [`scroll_delta`].
#[unsafe(no_mangle)]
pub extern "C" fn lyra_reader_desktop_wheel_scroll_delta(
    pixel_delta: f64,
    angle_delta: f64,
    precise: bool,
    wheel_scroll_lines: f64,
) -> f64 {
    scroll_delta(pixel_delta, angle_delta, precise, wheel_scroll_lines)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn precise_events_pass_points_through_the_policy_sign() {
        for pixel in [0.0, -0.0, 1.0, -1.0, 0.1, -2.5, 37.5, -1000.25] {
            assert_eq!(
                scroll_delta(pixel, f64::NAN, true, f64::NAN),
                -pixel,
                "pixel {pixel}"
            );
            assert_eq!(
                scroll_delta(pixel, 0.0, true, 3.0),
                WheelMotion::new().delta(pixel, true, 0.0)
            );
        }
    }

    #[test]
    fn line_events_match_the_session_policy_within_the_frozen_association() {
        for lines in [0.0, 0.1, 1.0, 2.5, 3.0, 5.0, 10.0] {
            for angle in [0.0, 15.0, -15.0, 120.0, -120.0, 240.0, 37.5, 1.0, -0.5] {
                let line_count = angle / QT_ANGLE_UNITS_PER_DETENT * lines;
                let policy = WheelMotion::new().delta(line_count, false, 0.0);
                let adapted = scroll_delta(0.0, angle, false, lines);
                let scale = policy.abs().max(1.0);
                assert!(
                    (adapted - policy).abs() <= 2.0 * f64::EPSILON * scale,
                    "angle {angle} lines {lines}: {adapted} vs {policy}"
                );
            }
        }
        // The frozen values for the shipping three-lines-per-detent setting are exact.
        assert_eq!(scroll_delta(0.0, 120.0, false, 3.0), -75.0);
        assert_eq!(scroll_delta(0.0, -120.0, false, 3.0), 75.0);
        assert_eq!(scroll_delta(0.0, 15.0, false, 3.0), -9.375);
    }

    #[test]
    fn wheel_normalization_is_total_like_the_policy() {
        assert!(scroll_delta(0.0, f64::NAN, false, 3.0).is_nan());
        assert!(scroll_delta(f64::NAN, 0.0, true, 3.0).is_nan());
        assert!(scroll_delta(0.0, f64::INFINITY, false, 3.0).is_infinite());
        assert_eq!(scroll_delta(0.0, 0.0, false, 3.0), 0.0);
        assert!(scroll_delta(0.0, 0.0, false, 3.0).is_sign_negative());
        assert_eq!(
            scroll_delta(0.0, 1e300, false, 3.0),
            -(1e300 * (POINTS_PER_LINE * 3.0 / QT_ANGLE_UNITS_PER_DETENT))
        );
        // The shell's `wheelScrollLines` hint is not validated here, exactly as before.
        assert_eq!(scroll_delta(0.0, 120.0, false, -1.0), 25.0);
    }

    #[test]
    fn the_constant_and_the_bridge_come_from_the_shared_policy() {
        assert_eq!(lyra_reader_desktop_wheel_points_per_line(), POINTS_PER_LINE);
        assert_eq!(
            lyra_reader_desktop_wheel_scroll_delta(0.0, 120.0, false, 3.0),
            -75.0
        );
        assert_eq!(
            lyra_reader_desktop_wheel_scroll_delta(-2.5, 0.0, true, 3.0),
            2.5
        );
    }
}
