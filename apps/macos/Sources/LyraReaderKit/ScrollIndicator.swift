import SwiftUI

/// The geometry of the overlay scroll indicator, separated from the view that draws it.
///
/// The view used to do this arithmetic inline, around a visual `.offset`: the capsule moved but
/// the gesture's `contentShape` stayed on the un-offset frame at the top of the lane, so the only
/// strip a drag could start in was the first `thumbHeight` points of the track, wherever the thumb
/// actually was. Keeping the mapping in one type also lets the checks drive a whole drag without
/// a window or a mouse (`apps/macos/Checks/ScrollIndicatorChecks.swift`).
public struct ScrollIndicatorGeometry: Equatable, Sendable {
    /// Height of the track the thumb travels in, in points.
    public let trackHeight: CGFloat
    /// Height of the thumb in points.
    public let thumbHeight: CGFloat
    /// How far the thumb's top may move from the top of the track, in points.
    public let travel: CGFloat

    /// Shortest thumb, so a very long document still has something to grab.
    public static let minimumThumbHeight: CGFloat = 44

    public init(trackHeight: CGFloat, viewportFraction: Double) {
        let track = max(0, trackHeight)
        let fraction = Self.clamp01(CGFloat(viewportFraction))
        let thumb = min(track, max(Self.minimumThumbHeight, track * fraction))
        self.trackHeight = track
        self.thumbHeight = thumb
        self.travel = track - thumb
    }

    /// Whether the thumb has anywhere to go. A document that fits leaves it no travel, which is
    /// also what keeps that case from having a hit area.
    public var isScrollable: Bool { travel > 0 }

    /// Top of the thumb for a 0…1 scroll fraction.
    public func thumbTop(forFraction fraction: Double) -> CGFloat {
        Self.clamp01(CGFloat(fraction)) * travel
    }

    /// Fraction the thumb would be at if its top were `top`; clamped, so a drag that leaves the
    /// track stops at the end of the document instead of overshooting it.
    public func fraction(forThumbTop top: CGFloat) -> Double {
        guard travel > 0 else { return 0 }
        return Double(Self.clamp01(top / travel))
    }

    /// Where the pointer sits inside the thumb. Subtracting this from every later pointer
    /// position is what stops a press anywhere but the very top of the thumb from making it jump
    /// under the hand.
    public func grabOffset(pointerY: CGFloat, at fraction: Double) -> CGFloat {
        let top = thumbTop(forFraction: fraction)
        return min(max(pointerY - top, 0), thumbHeight)
    }

    /// The scroll fraction a drag reaches when the pointer is at `pointerY` and grabbed the thumb
    /// `grabOffset` points below its top.
    public func fraction(draggingTo pointerY: CGFloat, grabOffset: CGFloat) -> Double {
        fraction(forThumbTop: pointerY - grabOffset)
    }

    /// Whether a press at `pointerY` is on the thumb. The drag uses this to choose between moving
    /// the thumb and paging the track.
    public func hitsThumb(pointerY: CGFloat, at fraction: Double) -> Bool {
        let top = thumbTop(forFraction: fraction)
        return thumbHeight > 0 && pointerY >= top && pointerY <= top + thumbHeight
    }

    /// -1 above the thumb, +1 below it, 0 on it. A track press jumps one screen in this direction.
    public func trackPageDirection(pointerY: CGFloat, at fraction: Double) -> Int {
        guard isScrollable else { return 0 }
        let top = thumbTop(forFraction: fraction)
        if pointerY < top { return -1 }
        if pointerY > top + thumbHeight { return 1 }
        return 0
    }

    private static func clamp01(_ value: CGFloat) -> CGFloat {
        min(max(value, 0), 1)
    }
}

/// Overlay scroll indicator.
///
/// Scrolling is self-managed (decision T1.4), so AppKit draws no scroller for us — this is the
/// `NSScroller` replacement: a translucent capsule that fades out while idle and can be dragged.
///
/// Visible and interactive are two different facts. The old view folded them together: the
/// indicator was both drawn and hit-testable only while `isScrolling` was true, so it vanished
/// (and took its mouse target with it) the moment a scroll ended. Now a scrollable document always
/// has a hit-testable lane, the pointer in that lane brings the capsule back, and only the fade
/// follows use. The lane is the scroller's own narrow strip on the trailing edge; outside it the
/// page keeps every click, and a document that fits has neither a lane nor an indicator.
struct ScrollIndicator: View {
    @ObservedObject var state: AppState

    /// Keep the resting thumb inside the usual page margin. Hovering or
    /// dragging expands it inwards without moving the outside edge.
    private var laneWidth: CGFloat { ReaderChrome.scrollIndicatorLaneWidthPt }
    private let trailingInset: CGFloat = 2
    private var width: CGFloat { state.isDraggingScrollIndicator || state.isScrollIndicatorHovered ? 9 : 6 }

    var body: some View {
        GeometryReader { proxy in
            let geometry = ScrollIndicatorGeometry(
                trackHeight: proxy.size.height,
                viewportFraction: state.viewportFraction
            )
            ZStack(alignment: .topTrailing) {
                ScrollIndicatorInput(state: state)
                    .frame(maxWidth: .infinity, maxHeight: .infinity)
                    .onHover { state.setScrollIndicatorHovered($0) }

                Capsule()
                    .fill(active ? LyraReaderTheme.scrollThumbHover : LyraReaderTheme.scrollThumb)
                    .frame(width: width, height: geometry.thumbHeight)
                    .padding(.trailing, trailingInset)
                    // Visual only: the native view owns the hit area, so the thumb's position
                    // can be animated without moving where the mouse grabs.
                    .offset(y: geometry.thumbTop(forFraction: state.scrollFraction))
                    .animation(
                        state.isDraggingScrollIndicator ? nil : .easeOut(duration: 0.15),
                        value: state.scrollFraction
                    )
                    .animation(.easeOut(duration: 0.25), value: active)
                    .allowsHitTesting(false)
                    .opacity(state.showsScrollIndicator ? 1 : 0)
                    .animation(.easeOut(duration: 0.25), value: state.showsScrollIndicator)
            }
            .frame(width: laneWidth, height: proxy.size.height, alignment: .topTrailing)
        }
        .frame(width: laneWidth)
        // Interaction is the document's fact, not the fade's: a scrollable document is grabbable
        // even while the capsule is transparent, and a document that fits is not grabbable at all.
        .allowsHitTesting(state.scrollIndicatorIsInteractive)
    }

    private var active: Bool {
        state.isScrolling || state.isDraggingScrollIndicator
    }
}

/// Keep pointer capture on the thumb when a drag crosses the split divider.
/// Forward wheel events to this pane's canvas so the overlay has no dead strip.
private struct ScrollIndicatorInput: NSViewRepresentable {
    let state: AppState

    func makeNSView(context: Context) -> Lane { Lane() }
    func updateNSView(_ view: Lane, context: Context) { view.state = state }

    final class Lane: NSView {
        weak var state: AppState?
        private var grabOffset: CGFloat?
        private var documentID: UUID?

        override var isFlipped: Bool { true }
        override var mouseDownCanMoveWindow: Bool { false }
        override func acceptsFirstMouse(for event: NSEvent?) -> Bool { true }

        override func hitTest(_ point: NSPoint) -> NSView? {
            state?.scrollIndicatorIsInteractive == true ? super.hitTest(point) : nil
        }

        override func mouseDown(with event: NSEvent) {
            guard let state, state.scrollIndicatorIsInteractive else { return }
            let geometry = ScrollIndicatorGeometry(trackHeight: bounds.height, viewportFraction: state.viewportFraction)
            let y = convert(event.locationInWindow, from: nil).y
            let fraction = state.scrollFraction
            if geometry.hitsThumb(pointerY: y, at: fraction) {
                documentID = state.document?.id
                grabOffset = geometry.grabOffset(pointerY: y, at: fraction)
                state.beginScrollIndicatorDrag()
            } else {
                let direction = geometry.trackPageDirection(pointerY: y, at: fraction)
                state.scrollByKeyboardStep(CGFloat(direction) * geometry.trackHeight * 0.9)
            }
        }

        override func mouseDragged(with event: NSEvent) {
            guard let state, let grabOffset, state.document?.id == documentID,
                  state.isDraggingScrollIndicator else { return }
            let geometry = ScrollIndicatorGeometry(trackHeight: bounds.height, viewportFraction: state.viewportFraction)
            let y = convert(event.locationInWindow, from: nil).y
            state.scroll(toFraction: geometry.fraction(draggingTo: y, grabOffset: grabOffset))
        }

        override func mouseUp(with event: NSEvent) {
            if grabOffset != nil { state?.endScrollIndicatorDrag() }
            grabOffset = nil
            documentID = nil
        }

        override func scrollWheel(with event: NSEvent) {
            state?.attachedCanvas?.scrollWheel(with: event)
        }
    }
}
