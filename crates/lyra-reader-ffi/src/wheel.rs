//! Mouse-wheel normalization at the UniFFI edge.
//!
//! [`lyra_reader_session::wheel`] owns the policy; this module only carries the typed constants
//! and the per-event call across the boundary. The shell's `WheelMotion` keeps its historical
//! Swift shape (a value type with `reset()` and `delta(scrollingDeltaY:precise:timestamp:)`) and
//! forwards both to these functions, so no arithmetic is duplicated in Swift.
//!
//! The policy is stateless and has existed since before the move: a wheel event is converted
//! immediately, with no velocity, acceleration/LUT, idle reset or tail. `timestamp` is accepted
//! for call-site parity and is inert (the native driver's cadence checks depend on that).
//! Phase/momentum dispatch remains in `PDFCanvasView` because it reads AppKit event phases.

use lyra_reader_session::wheel as policy;

/// The constants a shell needs to describe or drive the wheel policy.
///
/// This is a record rather than a scalar so a future timed policy can add a field without
/// changing every call site's signature. `points_per_line` is the calibrated 25 screen points
/// used for line-based devices; precise devices report points and are not scaled.
#[derive(Clone, Copy, Debug, PartialEq, uniffi::Record)]
pub struct WheelPolicyConstants {
    /// Screen points in one line-based wheel notch.
    pub points_per_line: f64,
}

/// The constants of the shipping wheel policy.
#[uniffi::export]
pub fn wheel_policy_constants() -> WheelPolicyConstants {
    WheelPolicyConstants {
        points_per_line: policy::POINTS_PER_LINE,
    }
}

/// Converts one `NSEvent.scrollingDeltaY` into a screen-point scroll delta.
///
/// Line-based devices are scaled by `WheelPolicyConstants::points_per_line`; precise devices
/// (trackpad, Magic Mouse) pass their screen-point distance through. The result is negated
/// because the reader stores a top-origin offset. `timestamp` is accepted for call-site parity
/// and ignored: no gap, reversal or cadence changes the result, and no tail is scheduled.
///
/// Zero, negative, subnormal, large and non-finite deltas follow ordinary `f64` arithmetic; the
/// shell drops a zero delta before dispatching it, exactly as the native `guard delta != 0` did.
#[uniffi::export]
pub fn wheel_motion_delta(scrolling_delta_y: f64, precise: bool, timestamp: f64) -> f64 {
    policy::WheelMotion::new().delta(scrolling_delta_y, precise, timestamp)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn constants_come_from_the_session_policy() {
        assert_eq!(
            wheel_policy_constants(),
            WheelPolicyConstants {
                points_per_line: policy::POINTS_PER_LINE,
            }
        );
        assert_eq!(wheel_policy_constants().points_per_line, 25.0);
    }

    #[test]
    fn line_and_precise_events_match_the_policy_and_the_frozen_contract() {
        assert_eq!(wheel_motion_delta(-1.0, false, 1.0), 25.0);
        assert_eq!(wheel_motion_delta(1.0, false, 1.0), -25.0);
        assert_eq!(wheel_motion_delta(-1.0, true, 1.0), 1.0);
        assert_eq!(wheel_motion_delta(-2.5, true, 1.0), 2.5);
        assert_eq!(
            wheel_motion_delta(-0.100006103515625, false, 1.0),
            2.500152587890625
        );
    }

    #[test]
    fn the_timestamp_crosses_the_boundary_without_changing_the_delta() {
        for timestamp in [0.0, 1.0, 1.01, 350.0, f64::NAN] {
            assert_eq!(wheel_motion_delta(-1.0, false, timestamp), 25.0);
            assert_eq!(wheel_motion_delta(-2.5, true, timestamp), 2.5);
        }
    }

    #[test]
    fn zero_and_large_deltas_keep_their_arithmetic() {
        assert_eq!(wheel_motion_delta(0.0, false, 1.0), 0.0);
        assert!(wheel_motion_delta(0.0, false, 1.0).is_sign_negative());
        assert_eq!(wheel_motion_delta(1e300, false, 1.0), -2.5e301);
        assert!(wheel_motion_delta(f64::MAX, false, 1.0).is_infinite());
    }
}
