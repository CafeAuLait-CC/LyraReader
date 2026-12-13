import AppKit
import LyraReaderKit
import SwiftUI

/// The hosted split window the checks drive: one `NSWindow`, one `ReaderSession` (the app's
/// per-window ownership) and the real ``ReaderSplitRoot`` that the app puts inside it.
@MainActor
final class SplitReadingHarness {
    enum Pane: String {
        case primary = "Primary reading pane"
        case secondary = "Secondary reading pane"
        case lyra = "Lyra split pane"
    }

    let registry: ReaderWindowRegistry
    let state: AppState
    let session: ReaderSession
    let model: AIAssistantModel
    let host: NSHostingView<ReaderSplitRoot>
    let window: NSWindow

    init(engine: PDFEngine, settings: AISettingsStore) {
        let registry = ReaderWindowRegistry()
        // The running app is up; a document arriving from outside would be delivered at once.
        registry.markReady()
        let state = AppState(engine: engine)
        state.setViewportSize(CGSize(width: 700, height: 500))
        let model = AIAssistantModel(settings: settings)
        let session = ReaderSession(state: state, registry: registry, aiAssistant: model)
        let host = NSHostingView(rootView: ReaderSplitRoot(session: session))
        let window = NSWindow(
            contentRect: CGRect(x: 40, y: 120, width: 900, height: 700),
            styleMask: [.titled, .closable, .resizable], backing: .buffered, defer: false)
        window.isReleasedWhenClosed = false
        window.contentView = host
        self.registry = registry
        self.state = state
        self.session = session
        self.model = model
        self.host = host
        self.window = window
    }

    func mount() async throws {
        window.orderFrontRegardless()
        session.attach(window: window)
        try await ReaderChecks.eventually("the hosted split window lays out", {
            self.layout()
            return !self.allViews(MetalCanvasView.self).isEmpty
        })
    }

    func teardown() {
        session.close()
        window.orderOut(nil)
        window.contentView = nil
    }

    func layout() {
        host.layoutSubtreeIfNeeded()
        window.contentView?.layoutSubtreeIfNeeded()
    }

    var windowContentWidth: CGFloat { window.contentView?.bounds.width ?? 0 }
    var windowContentHeight: CGFloat { window.contentView?.bounds.height ?? 0 }

    func setWindowContent(width: CGFloat, height: CGFloat) {
        window.setContentSize(NSSize(width: width, height: height))
        layout()
    }

    func openPrimary(_ url: URL) async throws {
        ReaderChecks.require(state.newTab(url: url), "the split suite opens its primary document")
        try await ReaderChecks.eventually("the primary document loads", {
            self.layout()
            return self.state.document != nil && self.state.canvasViewportWidthPt > 1
        })
        layout()
    }

    /// Waits until one pane's canvas has reported the same viewport width several times in a
    /// row. This is a settle check, not a fixed sleep: the canvas reports its real layout width.
    func stableCanvasWidth(_ paneState: AppState) async throws -> CGFloat {
        var last = CGFloat.nan
        var stableSamples = 0
        for _ in 0..<240 {
            layout()
            let width = paneState.canvasViewportWidthPt
            if width > 1, abs(width - last) < 0.5 {
                stableSamples += 1
                if stableSamples >= 4 { return width }
            } else {
                stableSamples = 0
                last = width
            }
            try await Task.sleep(for: .milliseconds(20))
        }
        ReaderChecks.fail("TIMEOUT: a pane's canvas width never settled")
    }

    func stablePrimaryCanvasWidth() async throws -> CGFloat {
        try await stableCanvasWidth(state)
    }

    /// Waits until one pane's zoom percentage has stopped changing across real layout passes.
    ///
    /// A pane can legitimately start at a Fit Page percentage instead of 100: the first real
    /// viewport-height change applies the fit when the current percentage is below it (and the
    /// display calibration makes that percentage machine-dependent). A check that assumed both
    /// panes start at the same percentage therefore raced the fit on another display. Sampling
    /// the settled value before and after the step makes the assertion about this pane's own
    /// change, not about the display the suite happens to run on.
    func stableZoom(_ paneState: AppState) async throws -> Int {
        var last = Int.min
        var stableSamples = 0
        for _ in 0..<240 {
            layout()
            let zoom = paneState.zoomPercent
            if zoom == last {
                stableSamples += 1
                if stableSamples >= 4 { return zoom }
            } else {
                stableSamples = 0
                last = zoom
            }
            try await Task.sleep(for: .milliseconds(20))
        }
        ReaderChecks.fail("TIMEOUT: a pane's zoom never settled (last \(last)%)")
    }

    func waitForLayout(_ message: String, _ condition: @escaping () -> Bool) async throws {
        try await ReaderChecks.eventually(message, {
            self.layout()
            return condition()
        })
    }

    func allViews<T: NSView>(_ type: T.Type) -> [T] {
        var found: [T] = []
        func walk(_ view: NSView) {
            if let match = view as? T { found.append(match) }
            for subview in view.subviews { walk(subview) }
        }
        walk(host)
        return found
    }

    func paneMarker(_ pane: Pane) -> ReaderSplitPaneMarkerView? {
        layout()
        return allViews(ReaderSplitPaneMarkerView.self).first { $0.paneLabel == pane.rawValue }
    }

    func paneFrame(_ pane: Pane) -> CGRect? {
        guard let marker = paneMarker(pane) else { return nil }
        return marker.convert(marker.bounds, to: nil)
    }

    /// The views of `type` whose centre lies inside `frame` (window coordinates). Marker views are
    /// zero-size, so the centre test also covers them.
    func views<T: NSView>(_ type: T.Type, inside frame: CGRect) -> [T] {
        layout()
        return allViews(type).filter { view in
            let viewFrame = view.convert(view.bounds, to: nil)
            return frame.contains(CGPoint(x: viewFrame.midX, y: viewFrame.midY))
        }
    }

    func workspaceMarker(inside frame: CGRect) -> AIAssistantSplitWorkspaceMarkerView? {
        views(AIAssistantSplitWorkspaceMarkerView.self, inside: frame).first
    }

    /// The widest side-panel footprint in the window. The assistant drawer is kept in the view
    /// tree at zero width when it is closed (and when the Lyra split suppresses it), so width —
    /// not presence — is what says whether it is drawn.
    var sidePanelWidth: CGFloat {
        layout()
        return allViews(ReaderSidePanelMarkerView.self).map(\.bounds.width).max() ?? 0
    }
}
