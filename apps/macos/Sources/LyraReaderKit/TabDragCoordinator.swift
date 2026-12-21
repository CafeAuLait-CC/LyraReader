import AppKit
import Combine
import Foundation
import SwiftUI

/// A window's tab strip as a drop target, in screen coordinates.
public struct TabDropTarget {
    public let state: AppState
    /// The gap in the target window's order, in `0...target.tabs.count`.
    public let insertionIndex: Int
    var visibleGap: Int?

    public init(state: AppState, insertionIndex: Int) {
        self.state = state
        self.insertionIndex = insertionIndex
    }
}

/// What a released tab drag did.
public enum TabDragOutcome: Equatable {
    /// Escape ended the drag; nothing changed.
    case cancelled
    /// The tab moved inside its own strip.
    case reordered
    /// The tab moved to another window's strip.
    case moved
    /// The tab was dropped outside every strip and opened in a new window.
    case toreOff
    /// The drop was valid but the order does not change (e.g. dropped on either side of itself).
    case nothing
    /// The move was refused; the string is the reason shown to the reader.
    case refused(String)
}

/// The process-wide owner of a tab drag in progress.
///
/// A tab drag is the one gesture that has to look outside its own window: dropping on another
/// window's strip moves the tab there, and dropping on no strip at all tears the tab off into a
/// new window. The tab's AppKit input view retains pointer tracking beyond the source window
/// and asks this coordinator to resolve the event's screen point against registered strips.
///
/// It also owns the escape key. A cancelled drag must not commit the last on-strip position, so a
/// local key monitor marks the drag cancelled; the gesture checks that mark before deciding.
@MainActor
public final class TabDragCoordinator: ObservableObject {
    public static let shared = TabDragCoordinator()

    /// Asks the app for a reader window containing the prepared tab. Installed by
    /// ``ReaderWindowRoot`` and backed by ``ReaderWindowRegistry/requestNewWindow(moving:from:)``.
    /// `nil` (checks, or a build without window creation) refuses the tear-off with a sentence.
    public var tearOff: ((TabTransfer, AppState) -> Bool)?

    /// Closes a source window after a drop on another window's strip moved its last tab out.
    /// Installed next to ``tearOff`` and backed by
    /// ``ReaderWindowRegistry/closeWindowAfterTabMove(from:)``; only called after ``TabMove``
    /// reports success, so a refused move never closes the window that still owns its tab.
    public var closeEmptiedSource: ((AppState) -> Void)?

    /// A shared strip also publishes local drops because its visual gaps differ from each
    /// document's tab indices. A regular strip draws its own local indicator.
    @Published public private(set) var hover: TabDropTarget?

    /// Incremented when Escape cancels the drag. Tab strips clear their source placeholder
    /// immediately, before the pointer is released.
    @Published public private(set) var cancelGeneration = 0

    public private(set) var isDragging = false
    public private(set) var isCancelled = false

    private struct Zone {
        weak var state: AppState?
        weak var view: NSView?
        var tabOriginX: CGFloat
        var tabWidth: CGFloat
        var tabCount: Int
        var spacing: CGFloat
        // Each pane registers the same row. A nil slot belongs to its neighbour.
        var slots: [Int?]?
        var acceptsTrailingSpace: Bool
    }

    private var zones: [ObjectIdentifier: Zone] = [:]
    private var escapeMonitor: Any?
    /// Installed on cancel so mouse-up ends tracking even if the source input view disappears.
    private var mouseUpMonitor: Any?
    private var feedback: TabDragFeedback?
    package var feedbackFrame: CGRect? { feedback?.isVisible == true ? feedback?.frame : nil }

    public init() {}

    // MARK: - Drop zones

    /// Registers (or updates) a window's tab strip. `view` is a zero-effect reporter whose bounds
    /// cover the tab row, including the draggable space beyond the new-tab button.
    public func registerDropZone(
        for state: AppState,
        view: NSView,
        tabWidth: CGFloat,
        tabCount: Int,
        tabOriginX: CGFloat = 0,
        spacing: CGFloat = TabRowLayout.tabSpacing,
        slots: [Int?]? = nil,
        acceptsTrailingSpace: Bool = true
    ) {
        zones[ObjectIdentifier(state)] = Zone(
            state: state,
            view: view,
            tabOriginX: tabOriginX,
            tabWidth: tabWidth,
            tabCount: tabCount,
            spacing: spacing,
            slots: slots,
            acceptsTrailingSpace: acceptsTrailingSpace
        )
    }

    public func unregisterDropZone(for state: AppState, view: NSView? = nil) {
        // A replacement strip may register before SwiftUI dismantles the previous one.
        if let view, zones[ObjectIdentifier(state)]?.view !== view { return }
        zones.removeValue(forKey: ObjectIdentifier(state))
        if hover?.state === state { hover = nil }
    }

    /// The frontmost registered strip under a screen point, with the insertion gap nearest the
    /// pointer. A hidden window, or a strip whose view has left its window, is not a target.
    public func target(atScreenPoint point: CGPoint) -> TabDropTarget? {
        var best: (window: NSWindow, target: TabDropTarget)?
        for zone in zones.values {
            guard let state = zone.state, let view = zone.view, let window = view.window,
                  window.isVisible, !window.isMiniaturized, !view.isHiddenOrHasHiddenAncestor else { continue }
            let rect = window.convertToScreen(view.convert(view.bounds, to: nil))
            // Only the visible part of this pane's row may accept a drop.
            let visible = window.convertToScreen(view.convert(view.visibleRect, to: nil))
                .intersection(rect).intersection(window.frame)
            guard !visible.isNull, visible.contains(point) else { continue }
            if let best, best.window.orderedIndex <= window.orderedIndex { continue }
            let x = max(0, point.x - rect.minX - zone.tabOriginX)
            let gap = TabReorder.insertionIndex(forX: x, tabWidth: zone.tabWidth,
                                                spacing: zone.spacing, tabCount: zone.slots?.count ?? zone.tabCount)
            var insertion = gap
            if let slots = zone.slots {
                let index = Int(x / max(1, zone.tabWidth + zone.spacing))
                if slots.indices.contains(index) {
                    guard let local = slots[index] else { continue }
                    insertion = local + (gap - index)
                } else {
                    guard zone.acceptsTrailingSpace else { continue }
                    insertion = zone.tabCount
                }
            }
            var target = TabDropTarget(state: state, insertionIndex: insertion)
            if zone.slots != nil { target.visibleGap = gap }
            best = (window, target)
        }
        return best?.target
    }

    /// Convert through the stable strip reporter, never through the moving preview/input view.
    func localLocation(atScreenPoint point: CGPoint, in state: AppState) -> CGPoint? {
        guard let zone = zones[ObjectIdentifier(state)], let view = zone.view, let window = view.window else { return nil }
        let local = view.convert(window.convertPoint(fromScreen: point), from: nil)
        return CGPoint(x: local.x - view.bounds.minX - zone.tabOriginX,
                       y: view.isFlipped ? local.y - view.bounds.minY : view.bounds.maxY - local.y)
    }

    private func tabFrame(in state: AppState, index: Int) -> CGRect? {
        guard let zone = zones[ObjectIdentifier(state)], let view = zone.view, let window = view.window else { return nil }
        let strip = window.convertToScreen(view.convert(view.bounds, to: nil))
        let slot = zone.slots?.firstIndex(of: index) ?? index
        return CGRect(x: strip.minX + zone.tabOriginX + CGFloat(slot) * (zone.tabWidth + zone.spacing),
                      y: strip.maxY - TabRowLayout.height, width: zone.tabWidth, height: TabRowLayout.height)
    }

    func beginFeedback(title: String, sourceFrame: CGRect, pressPoint: CGPoint, appearance: NSAppearance) {
        feedback?.dismiss()
        feedback = TabDragFeedback(title: title, sourceFrame: sourceFrame,
                                   pressPoint: pressPoint, appearance: appearance)
    }

    func updateFeedback(screenPoint: CGPoint, source: AppState) {
        let target = target(atScreenPoint: screenPoint)
        let hint = target == nil ? "New window" : target?.state === source ? "Reorder tab" : "Move to this window"
        feedback?.update(at: screenPoint, hint: hint)
    }

    // MARK: - Drag lifecycle

    public func beginDrag() {
        guard !isDragging else { return }
        isDragging = true
        isCancelled = false
        installEscapeMonitor()
    }

    /// Escape: remember that the gesture must not commit, and clear the indicators now. The
    /// monitor is removed here so Escape goes back to its normal meaning even if the mouse-up
    /// never reaches the cancelled gesture.
    public func cancelDrag() {
        guard isDragging else { return }
        isCancelled = true
        hover = nil
        let returning = feedback
        feedback = nil
        returning?.settle(at: returning?.sourceFrame)
        cancelGeneration &+= 1
        removeEscapeMonitor()
        installMouseUpMonitor()
    }

    public func endDrag() {
        feedback?.dismiss()
        feedback = nil
        isDragging = false
        isCancelled = false
        hover = nil
        removeEscapeMonitor()
        removeMouseUpMonitor()
    }

    /// Tracks the target strip and the visible gap under the pointer.
    public func updateHover(screenPoint: CGPoint, source: AppState) {
        guard isDragging, !isCancelled else {
            if hover != nil { hover = nil }
            return
        }
        let target = target(atScreenPoint: screenPoint)
        let next = target?.state === source && target?.visibleGap == nil ? nil : target
        if next?.state !== hover?.state || next?.insertionIndex != hover?.insertionIndex || next?.visibleGap != hover?.visibleGap {
            hover = next
        }
    }

    // MARK: - Drop

    /// Resolves a released drag. This is the only place a drop mutates windows, so the guess "is
    /// the pointer over a strip?" and the side effect cannot disagree.
    ///
    /// - over the source strip: reorder at `localInsertionIndex`;
    /// - over another window's strip: move the tab there at that strip's insertion index, and
    ///   close the source window if that was its last tab;
    /// - over no strip at all: tear the tab off into a new window.
    @discardableResult
    public func finishDrag(
        source: AppState,
        sourceIndex: Int,
        localInsertionIndex: Int,
        screenPoint: CGPoint
    ) -> TabDragOutcome {
        var landing: CGRect?
        var returnToSource = true
        defer {
            let preview = feedback
            feedback = nil
            preview?.settle(at: returnToSource ? preview?.sourceFrame : landing)
            endDrag()
        }
        if isCancelled { return .cancelled }
        guard source.tabs.indices.contains(sourceIndex) else { return .nothing }

        if let target = target(atScreenPoint: screenPoint) {
            if target.state === source {
                let localInsertionIndex = target.visibleGap == nil ? localInsertionIndex : target.insertionIndex
                let destination = TabReorder.destinationIndex(sourceIndex: sourceIndex,
                    insertionIndex: localInsertionIndex, tabCount: source.tabs.count) ?? sourceIndex
                landing = tabFrame(in: source, index: destination)
                returnToSource = false
                return source.moveTab(
                    from: sourceIndex, toInsertionIndex: localInsertionIndex) ? .reordered : .nothing
            }
            if TabMove.move(
                from: source, tabAtIndex: sourceIndex,
                to: target.state, insertionIndex: target.insertionIndex
            ) {
                landing = tabFrame(in: target.state, index: target.insertionIndex)
                returnToSource = false
                closeEmptiedSourceIfNeeded(source)
                target.state.activateTabPane()
                zones[ObjectIdentifier(target.state)]?.view?.window?.makeKeyAndOrderFront(nil)
                return .moved
            }
            return .refused(source.lastError ?? "The tab could not be moved to the other window.")
        }

        guard let transfer = source.prepareTabTransfer(at: sourceIndex) else {
            return .refused(source.lastError ?? "The tab could not be moved.")
        }
        guard let tearOff else {
            let reason = "LyraReader can’t open a new window right now, so the tab was not moved."
            source.reportTabTransferFailure(reason)
            return .refused(reason)
        }
        if tearOff(transfer, source) { returnToSource = false; return .toreOff }
        return .refused(source.lastError ?? "The new window could not be created.")
    }

    /// The cross-window move is complete and the source has no tabs left: the window goes with
    /// them. Called only after ``TabMove`` succeeded, so a refused or failed move changes nothing.
    private func closeEmptiedSourceIfNeeded(_ source: AppState) {
        guard source.tabs.isEmpty else { return }
        closeEmptiedSource?(source)
    }

    // MARK: - Escape

    private func installEscapeMonitor() {
        guard escapeMonitor == nil else { return }
        // The AppKit event monitor runs on the main thread; the closure is declared here and
        // AppKit calls it inside the main run loop, so the actor-isolated state is safe to touch.
        escapeMonitor = NSEvent.addLocalMonitorForEvents(matching: .keyDown) { [weak self] event in
            guard let self else { return event }
            guard self.isDragging, event.keyCode == 53 else { return event }
            self.cancelDrag()
            return nil
        }
    }

    private func removeEscapeMonitor() {
        guard let escapeMonitor else { return }
        NSEvent.removeMonitor(escapeMonitor)
        self.escapeMonitor = nil
    }

    private func installMouseUpMonitor() {
        guard mouseUpMonitor == nil else { return }
        mouseUpMonitor = NSEvent.addLocalMonitorForEvents(matching: .leftMouseUp) { [weak self] event in
            self?.endDrag()
            return event
        }
    }

    private func removeMouseUpMonitor() {
        guard let mouseUpMonitor else { return }
        NSEvent.removeMonitor(mouseUpMonitor)
        self.mouseUpMonitor = nil
    }
}

/// Reports a tab strip's content rectangle to ``TabDragCoordinator``. The view has no drawing and
/// refuses hit testing; its only job is to give the coordinator a frame that follows SwiftUI
/// layout, horizontal scrolling and window movement.
struct TabDropZoneReporter: NSViewRepresentable {
    let state: AppState
    let tabWidth: CGFloat
    let tabCount: Int
    let tabOriginX: CGFloat
    var slots: [Int?]? = nil
    var acceptsTrailingSpace = true

    func makeNSView(context: Context) -> NSView {
        let view = ZoneView()
        view.appState = state
        register(view)
        return view
    }

    func updateNSView(_ nsView: NSView, context: Context) {
        if let view = nsView as? ZoneView, view.appState !== state {
            if let previous = view.appState {
                TabDragCoordinator.shared.unregisterDropZone(for: previous, view: view)
            }
            view.appState = state
        }
        register(nsView)
    }

    static func dismantleNSView(_ nsView: NSView, coordinator: ()) {
        guard let view = nsView as? ZoneView, let state = view.appState else { return }
        TabDragCoordinator.shared.unregisterDropZone(for: state, view: view)
    }

    private func register(_ view: NSView) {
        TabDragCoordinator.shared.registerDropZone(
            for: state, view: view, tabWidth: tabWidth, tabCount: tabCount, tabOriginX: tabOriginX,
            slots: slots, acceptsTrailingSpace: acceptsTrailingSpace)
    }

    final class ZoneView: NSView {
        weak var appState: AppState?

        override func hitTest(_ point: NSPoint) -> NSView? { nil }
    }
}
