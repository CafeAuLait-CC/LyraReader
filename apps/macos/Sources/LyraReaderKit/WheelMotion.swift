import Foundation
import LyraReaderBindings

/// Mouse-wheel/trackpad scroll normalization.
///
/// The policy is owned by `lyra-reader-session` and crosses the typed UniFFI boundary; this
/// type is only the historical Swift shape the canvas, the checks and `scripts/wheel-probe.swift`
/// already call. AppKit has already applied natural scrolling and pointer acceleration, and a
/// discrete wheel delta is in lines while a precise device delta is in screen points. The Rust
/// policy negates Y once (the reader stores a top-origin offset) and scales lines by
/// `pointsPerLine`; precise deltas pass through unchanged.
///
/// There is deliberately no velocity, acceleration/LUT, idle or tail state: a wheel event is
/// applied immediately by `AppState.scroll(byScreenPoints:)` and cancels a keyboard glide, so the
/// document stops when the wheel stops. The timestamp is forwarded for API compatibility and is
/// inert in the policy (also the case before the move).
public struct WheelMotion {
    /// Screen points in one line-based wheel notch, read from the Rust policy.
    ///
    /// Calibrated with real mouse gestures: median slow flick ~1 page, quick flick ~2 pages.
    public static let pointsPerLine: CGFloat = CGFloat(wheelPolicyConstants().pointsPerLine)

    public init() {}

    /// Kept for gesture owners; wheel input carries no velocity or acceleration state.
    public mutating func reset() {}

    public mutating func delta(scrollingDeltaY: CGFloat, precise: Bool,
                               timestamp: TimeInterval) -> CGFloat {
        CGFloat(wheelMotionDelta(scrollingDeltaY: Double(scrollingDeltaY),
                                 precise: precise,
                                 timestamp: timestamp))
    }
}
