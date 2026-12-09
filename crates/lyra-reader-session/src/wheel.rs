//! Mouse-wheel and trackpad scroll normalization.
//!
//! This is the policy that used to live in the macOS-only `WheelMotion` struct
//! (`apps/macos/Sources/LyraReaderKit/WheelMotion.swift` at `d6bc5e5c`). AppKit hands the
//! reader a `scrollingDeltaY` in **content-motion** units, with the user's natural-scrolling
//! preference and the system's pointer acceleration already applied. The reader stores a
//! top-origin scroll offset, so the one portable decision is the conversion:
//!
//! * negate Y, because scrolling the content down moves the offset down;
//! * a precise device (trackpad or Magic Mouse) already reports **screen points**; keep them;
//! * a line-based wheel reports **lines**; one line is [`POINTS_PER_LINE`] screen points.
//!
//! # What this policy does *not* contain
//!
//! The shipping implementation at the move had no event-phase or momentum branch, no velocity
//! state, no acceleration curve/LUT, no idle or timeout reset, no accumulation and no tail. The
//! shell applies each returned delta immediately (`AppState.scroll(byScreenPoints:)`), which also
//! cancels a keyboard glide, so a wheel gesture leaves no animation debt. Scaling by event
//! cadence was deliberately removed after it made a quick flick cross 6–10 pages. This module
//! preserves that exactly; adding any of those behaviours here would be a new product rule.
//!
//! Phase and momentum dispatch, including the modifier-zoom gesture state, stays in
//! `PDFCanvasView.scrollWheel(with:)` because it reads AppKit event phases. Scroll clamping and
//! the destination-based keyboard glide stay with their consumers. This module is only the pure
//! normalization every shell needs, which is what lets the recorded gesture fixture replay on
//! Linux as well as macOS.
//!
//! `timestamp` is accepted for call-site parity with the historical Swift API and with any future
//! timed policy. It has never affected a delta: no gap, reversal or cadence changes the result.
//!
//! The policy is total: zero, negative, subnormal, large, infinite and NaN deltas follow ordinary
//! `f64` arithmetic, exactly like the Swift expression. The shell drops a zero result
//! (`guard delta != 0`) and treats the rest like any other offset change; there is no hidden
//! validation or clamping here.

/// Screen points in one line-based wheel notch.
///
/// Calibrated with real mouse gestures: the median slow flick travels about one page and the
/// median quick flick about two (see `tests/fixtures/mouse-wheel-gestures.json`).
pub const POINTS_PER_LINE: f64 = 25.0;

/// The wheel-normalization state machine.
///
/// The shipping policy is stateless, which is a property worth preserving rather than hiding:
/// there is no velocity, acceleration or idle state to reset, and no tail to cancel. The type
/// exists so callers keep the historical `WheelMotion` shape and so a future timed policy has a
/// seam; [`Self::delta`] does not read or write any state.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct WheelMotion;

impl WheelMotion {
    /// A fresh policy. Equivalent to [`Default`].
    pub const fn new() -> Self {
        Self
    }

    /// Kept for gesture owners. The policy carries no state, so this is a no-op.
    pub fn reset(&mut self) {}

    /// Converts one `NSEvent.scrollingDeltaY` into a screen-point scroll delta.
    ///
    /// The result is `-scrolling_delta_y`, multiplied by [`POINTS_PER_LINE`] for a line-based
    /// device and by `1` for a precise device. `timestamp` is ignored, as it always was; it is
    /// retained so the caller can pass the event clock without the boundary inventing state.
    pub fn delta(&self, scrolling_delta_y: f64, precise: bool, timestamp: f64) -> f64 {
        // No time-based state exists at this revision. Keeping the parameter explicit documents
        // that a time gap cannot acquire inertia or acceleration debt.
        let _ = timestamp;
        -scrolling_delta_y * if precise { 1.0 } else { POINTS_PER_LINE }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn line(delta: f64) -> f64 {
        WheelMotion::new().delta(delta, false, 0.0)
    }

    fn precise(delta: f64) -> f64 {
        WheelMotion::new().delta(delta, true, 0.0)
    }

    #[test]
    fn line_devices_scale_by_25_and_negate_for_the_top_origin_offset() {
        assert_eq!(line(-1.0), 25.0);
        assert_eq!(line(1.0), -25.0);
        assert_eq!(line(2.5), -62.5);
        assert_eq!(line(-2.5), 62.5);
        assert_eq!(line(-0.100006103515625), 2.500152587890625);
        assert_eq!(line(-21.034576416015625), 525.8644104003906);
    }

    #[test]
    fn precise_devices_pass_screen_points_through_unchanged() {
        assert_eq!(precise(-2.5), 2.5);
        assert_eq!(precise(2.5), -2.5);
        assert_eq!(precise(-0.1), 0.1);
        assert_eq!(precise(0.1), -0.1);
        assert_eq!(precise(-1.0), 1.0);
        // A discrete notch after a precise event uses its own units, never the previous scale.
        assert_eq!(line(-1.0), 25.0);
    }

    #[test]
    fn zero_keeps_the_negated_sign_and_requests_no_scroll() {
        let zero = line(0.0);
        assert_eq!(zero, 0.0);
        assert!(
            zero.is_sign_negative(),
            "-0.0 is preserved like the Swift expression"
        );
        let negative_zero = line(-0.0);
        assert_eq!(negative_zero, 0.0);
        assert!(!negative_zero.is_sign_negative());
        // The canvas drops a zero delta before dispatching it; the equality above is why.
        assert_eq!(precise(0.0).to_bits(), (-0.0_f64).to_bits());
    }

    #[test]
    fn large_and_non_finite_deltas_follow_plain_f64_arithmetic() {
        assert_eq!(line(1e300), -2.5e301);
        assert!(line(f64::MAX).is_infinite());
        assert!(line(f64::MAX).is_sign_negative());
        assert!(line(f64::INFINITY).is_infinite());
        assert!(line(f64::NEG_INFINITY).is_infinite());
        assert!(line(f64::NAN).is_nan());
        assert!(precise(f64::NAN).is_nan());
    }

    #[test]
    fn event_cadence_never_scales_the_distance_a_second_time() {
        for interval in [0.15, 0.05, 0.01] {
            let motion = WheelMotion::new();
            let mut sum = 0.0;
            for index in 0..10 {
                sum += motion.delta(-1.0, false, 1.0 + f64::from(index) * interval);
            }
            assert_eq!(
                sum, 250.0,
                "ten notches stay ten lines at {interval} s cadence"
            );
        }
    }

    #[test]
    fn time_gaps_do_not_change_a_delta_or_leave_acceleration_debt() {
        let motion = WheelMotion::new();
        assert_eq!(motion.delta(-1.0, false, 1.0), 25.0);
        assert_eq!(
            motion.delta(-1.0, false, 1.01),
            25.0,
            "a rapid event keeps its distance"
        );
        assert_eq!(
            motion.delta(-1.0, false, 1.11),
            25.0,
            "slowing leaves no retained boost"
        );
        assert_eq!(
            motion.delta(1.0, false, 1.12),
            -25.0,
            "direction reversal is immediate"
        );
        assert_eq!(
            motion.delta(-1.0, false, 350.0),
            25.0,
            "a long pause carries no debt"
        );
        assert_eq!(
            motion.delta(-1.0, false, f64::NAN),
            25.0,
            "the clock cannot affect a delta"
        );
        assert_eq!(
            motion,
            WheelMotion::new(),
            "the policy retains no state between events"
        );
    }

    #[test]
    fn wheel_policy_is_stateless_and_reset_is_a_no_op() {
        let mut motion = WheelMotion::new();
        assert_eq!(motion, WheelMotion);
        motion.reset();
        assert_eq!(motion, WheelMotion);
        // Rebuilding the policy is indistinguishable from reusing it; this is the "no tail"
        // property the native `scrollDestinationYPt == nil` assertions cover at AppState level.
        assert_eq!(
            motion.delta(-3.0, false, 10.0),
            WheelMotion::new().delta(-3.0, false, 0.0)
        );
    }

    #[test]
    fn horizontal_motion_has_no_vertical_component() {
        // `scrollingDeltaY` is zero for a horizontal-only event; the policy has no X axis, and
        // the canvas drops this delta before the zoom/scroll dispatch.
        assert_eq!(line(0.0), 0.0);
        assert_eq!(precise(0.0), 0.0);
    }

    #[test]
    fn the_calibrated_constant_is_25_points_per_line() {
        assert_eq!(POINTS_PER_LINE, 25.0);
    }
}
