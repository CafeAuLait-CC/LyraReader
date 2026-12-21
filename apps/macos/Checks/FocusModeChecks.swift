import AppKit
@testable import LyraReaderKit
import SwiftUI

/// Focus / reading mode: the View menu command, its shortcut, the chrome it hides, the reading
/// state it must not disturb, and the Escape exit.
///
/// The suite has three parts:
///
/// * pure state checks for the mode, the shortcut's collision rules and the chrome-height maths
///   that separates "Focus Mode hid a toolbar" from "the window was resized";
/// * hosted-window checks that enter and leave the mode through the menu’s `AppState` methods,
///   measure the real AppKit frames of the chrome markers, check native button visibility,
///   and drive a real Escape key event through the local monitor;
/// * source checks for the View menu command and its keyboard shortcut.
@MainActor
private final class FocusModeHarness {
    let state: AppState
    let model: AIAssistantModel
    let host: NSHostingView<AnyView>
    let titlebar: ReaderTitlebarLayout
    let window: ReaderChecks.DragRecordingWindow
    private(set) var canvas: MetalCanvasView?

    init(state: AppState, model: AIAssistantModel, defaults: UserDefaults) {
        self.state = state
        self.model = model
        self.host = NSHostingView(rootView: AnyView(ReaderWindow(
            state: state,
            opener: DocumentOpenCoordinator(state: state),
            integratesTitlebar: true,
            aiAssistant: model
        ).defaultAppStorage(defaults).ignoresSafeArea(.container, edges: .top)))
        // The reader's minimum window: the mode may not force a larger frame, and it must work
        // when a sidebar and the assistant together leave only a narrow canvas.
        self.window = ReaderChecks.DragRecordingWindow(
            contentRect: CGRect(x: 120, y: 120, width: 900, height: 620),
            styleMask: [.titled, .resizable, .closable, .miniaturizable, .fullSizeContentView],
            backing: .buffered, defer: false)
        window.titleVisibility = .hidden
        window.titlebarAppearsTransparent = true
        window.titlebarSeparatorStyle = .none
        window.isMovable = false
        titlebar = ReaderTitlebarLayout(window: window)
        // The suite closes the window itself in the "close while focused" step; AppKit's default
        // release-on-close would leave the harness's reference dangling for `defer`.
        window.isReleasedWhenClosed = false
        window.contentView = host
    }

    func mount() async throws {
        NSApplication.shared.activate(ignoringOtherApps: true)
        window.makeKeyAndOrderFront(nil)
        window.orderFrontRegardless()
        try await ReaderChecks.eventually("the focus-mode harness lays out its canvas", {
            self.host.layoutSubtreeIfNeeded()
            self.canvas = self.findCanvas(in: self.host)
            return self.canvas != nil
        })
        host.layoutSubtreeIfNeeded()
    }

    func close() {
        window.orderOut(nil)
        window.contentView = nil
    }

    private func findCanvas(in view: NSView) -> MetalCanvasView? {
        if let found = view as? MetalCanvasView { return found }
        return view.subviews.lazy.compactMap { self.findCanvas(in: $0) }.first
    }

    var canvasRect: CGRect {
        host.layoutSubtreeIfNeeded()
        guard let canvas else { return .zero }
        if let clip = canvas.enclosingScrollView?.contentView {
            // A full-size clip can still contain a canvas shifted by AppKit's titlebar inset.
            return host.convert(clip.bounds, from: clip)
                .intersection(host.convert(canvas.bounds, from: canvas))
        }
        return host.convert(canvas.bounds, from: canvas)
    }

    var panelTotalWidth: CGFloat {
        host.layoutSubtreeIfNeeded()
        func find(_ view: NSView) -> ReaderSidePanelMarkerView? {
            if let found = view as? ReaderSidePanelMarkerView { return found }
            return view.subviews.lazy.compactMap { find($0) }.first
        }
        return find(host)?.bounds.width ?? 0
    }

    func chromeView(_ kind: ReaderChromeMarkerView.Kind) -> ReaderChromeMarkerView? {
        func find(_ view: NSView) -> ReaderChromeMarkerView? {
            if let found = view as? ReaderChromeMarkerView, found.kind == kind { return found }
            return view.subviews.lazy.compactMap { find($0) }.first
        }
        host.layoutSubtreeIfNeeded()
        return find(host)
    }

    func chromeRect(_ kind: ReaderChromeMarkerView.Kind) -> CGRect? {
        guard let marker = chromeView(kind) else { return nil }
        return host.convert(marker.bounds, from: marker)
    }

    func dragAreaRect() -> CGRect? {
        func find(_ view: NSView) -> ReaderTitlebarDragView? {
            if let found = view as? ReaderTitlebarDragView { return found }
            return view.subviews.lazy.compactMap { find($0) }.first
        }
        host.layoutSubtreeIfNeeded()
        guard let drag = find(host) else { return nil }
        return host.convert(drag.bounds, from: drag)
    }

    var hoverArea: FocusModeHoverArea.TrackingView? {
        func find(_ view: NSView) -> FocusModeHoverArea.TrackingView? {
            if let found = view as? FocusModeHoverArea.TrackingView { return found }
            return view.subviews.lazy.compactMap { find($0) }.first
        }
        host.layoutSubtreeIfNeeded()
        return find(host)
    }

    func findEscapeMonitor() -> FocusModeEscapeHandler.MonitorView? {
        func find(_ view: NSView) -> FocusModeEscapeHandler.MonitorView? {
            if let found = view as? FocusModeEscapeHandler.MonitorView { return found }
            return view.subviews.lazy.compactMap { find($0) }.first
        }
        host.layoutSubtreeIfNeeded()
        return find(host)
    }

    /// Whether a click at the canvas centre still reaches the canvas after the chrome is hidden.
    func canvasOwnsCentreHit() -> Bool {
        host.layoutSubtreeIfNeeded()
        guard let canvas else { return false }
        let local = CGPoint(x: canvas.bounds.midX, y: canvas.bounds.midY)
        let inHost = host.convert(local, from: canvas)
        var hit = host.hitTest(host.convert(inHost, to: host.superview))
        while let view = hit {
            if view === canvas { return true }
            hit = view.superview
        }
        return false
    }
}

extension ReaderChecks {
    /// Standalone entry point: `LyraReaderChecks --check-focus-mode .`
    @MainActor static func focusModeChecks(root: URL) async throws {
        focusModeShortcutChecks()
        focusWindowGeometryChecks()
        focusModeEscapeRulesChecks()
        try await focusModeStateChecks(root: root)
        try focusModeSourceChecks(root: root)
        try await focusModeWindowChecks(root: root)
        print("Focus-mode checks passed")
    }

    @MainActor private static func focusWindowGeometryChecks() {
        let paper = CGSize(width: 918, height: 1188)
        let notebook = CGSize(width: 1440, height: 850)
        let desktop = CGSize(width: 2560, height: 1380)
        let small = FocusWindowLayout.recommended(paper: paper, display: notebook)
        let large = FocusWindowLayout.recommended(paper: paper, display: desktop)
        require(small < large && FocusWindowLayout.presets(paper: paper, display: notebook).contains(small),
                "a smaller desktop offers a smaller focus preset")
        let spread = CGSize(width: 1850, height: 1188)
        require(FocusWindowLayout.recommended(paper: spread, display: notebook) < small,
                "a facing spread fits both pages on a notebook")
        let frame = CGRect(x: -1150, y: 10, width: 900, height: 800)
        let visible = CGRect(x: -1440, y: 0, width: notebook.width, height: notebook.height)
        for usable in [CGRect(x: 0, y: 80, width: 1440, height: 780),
                       CGRect(x: 80, y: 0, width: 1360, height: 860),
                       CGRect(x: -1440, y: 0, width: 1360, height: 860)] {
            func resized(_ width: CGFloat) -> CGRect {
                FocusWindowLayout.frame(from: frame, center: CGPoint(x: usable.minX + 300, y: 250),
                    visible: usable, paperWidth: width, heightPerWidth: 0.8, bordered: false, scale: 2)
            }
            let normal = resized(800), tall = resized(1100), wider = resized(1250)
            require(normal.height == 640 && tall.height == usable.height && wider.height == tall.height
                    && wider.width > tall.width && usable.contains(wider) && usable.contains(normal),
                    "focus scales proportionally then fills only usable height, including side Docks")
        }
        for scale: CGFloat in [1, 2] {
            let fitted = FocusWindowLayout.frame(from: frame, center: CGPoint(x: -200, y: frame.midY), visible: visible,
                paperWidth: 630.25, heightPerWidth: nil, bordered: true, scale: scale)
            require(fitted.width == (scale == 2 ? 642.5 : 643) && fitted.maxX == 0 && fitted.height == 800,
                    "focus width snaps to the backing pixel and stays on its display at \(scale)x")
            let borderless = FocusWindowLayout.frame(from: frame, center: CGPoint(x: -800, y: frame.midY), visible: visible,
                paperWidth: 630, heightPerWidth: nil, bordered: false, scale: scale)
            require(borderless.width == 630, "borderless focus adds no side margins at \(scale)x")
            let oversized = FocusWindowLayout.frame(from: frame, center: CGPoint(x: -1100, y: frame.midY), visible: visible,
                paperWidth: 5000, heightPerWidth: nil, bordered: false, scale: scale)
            require(oversized.width == visible.width && oversized.minX == visible.minX,
                    "large zoom stops at the usable screen edges")
        }
    }

    // MARK: - Shortcut and Escape rules

    @MainActor
    private static func focusModeShortcutChecks() {
        // ⇧⌘F. The collision list is the native menu's own registry, so a future command that
        // takes the chord trips the same test the performance panel uses.
        require(FocusModeShortcut.key == "f", "Focus Mode uses the F key")
        require(FocusModeShortcut.modifiers == [.command, .shift],
                "Focus Mode uses Shift-Command-F")
        require(FocusModeShortcut.menuTitle(active: false) == "Enter Focus Mode",
                "the View menu offers Enter Focus Mode while reading")
        require(FocusModeShortcut.menuTitle(active: true) == "Exit Focus Mode",
                "the View menu reflects the active Focus Mode")
        var registrations = 0
        for (key, modifiers) in PerformancePanelShortcut.reservedNativeChords
        where key == FocusModeShortcut.key && modifiers == FocusModeShortcut.modifiers {
            registrations += 1
        }
        require(registrations == 1,
                "the focus-mode chord appears once in the native menu's reserved-chord list")
        // The two obvious immersive chords are taken by the platform: ⌥⌘H is Hide Others and
        // ⌃⌘F is full screen. Neither may be stolen, and neither is what this command uses.
        require(FocusModeShortcut.modifiers != [.command, .option]
                    || FocusModeShortcut.key != "h",
                "Focus Mode does not take macOS's Hide Others chord")
        require(FocusModeShortcut.modifiers != [.command, .control]
                    || FocusModeShortcut.key != "f",
                "Focus Mode does not take the system full-screen chord")
        require(FocusModeShortcut.modifiers != [.command],
                "Focus Mode leaves plain Command-F to Find")
        require(!(FocusModeShortcut.key == "s" && FocusModeShortcut.modifiers == [.command, .shift]),
                "Focus Mode does not take Save As")
    }

    @MainActor
    private static func focusModeEscapeRulesChecks() {
        require(FocusModeEscape.isTextEditingResponder(NSTextView()),
                "Escape in a text editor is the editor's own cancel, not Focus Mode's exit")
        require(!FocusModeEscape.isTextEditingResponder(NSView()),
                "a plain view does not own Escape")
    }

    // MARK: - State

    @MainActor
    private static func focusModeStateChecks(root: URL) async throws {
        let scratch = FileManager.default.temporaryDirectory
            .appendingPathComponent("lyra-focus-state-\(UUID())")
        do {
            try FileManager.default.createDirectory(at: scratch, withIntermediateDirectories: true)
        } catch {
            fail("FAIL: could not make the focus-mode scratch directory: \(error)")
        }
        defer { try? FileManager.default.removeItem(at: scratch) }
        let fixture = scratch.appendingPathComponent("multi.pdf")
        let rootFixture = root.appendingPathComponent("tests/fixtures/multipage.pdf")
        do {
            try FileManager.default.copyItem(at: rootFixture, to: fixture)
        } catch {
            fail("FAIL: could not copy the multipage fixture: \(error)")
        }

        let state = AppState(engine: focusModeEngine())
        require(!state.canToggleFocusReadingMode,
                "Focus Mode is unavailable before a document is open")
        state.toggleFocusReadingMode()
        require(!state.focusReadingMode, "a toggle without a document is a no-op")
        state.setViewportSize(CGSize(width: 900, height: 700))
        require(state.open(url: fixture), "the focus-mode fixture opens")
        require(state.canToggleFocusReadingMode, "Focus Mode is available once a document is open")

        state.sidebarVisible = true
        state.sidebarTab = .outline
        state.searchSidebarVisible = true
        state.rightPanelVisible = true
        state.contentTextRecovery = "Focus draft"
        state.zoomPercent = 115
        state.scroll(toFraction: 0.4)
        let zoom = state.zoomPercent
        let scroll = state.scrollYPt
        let sidebarTab = state.sidebarTab

        state.enterFocusReadingMode()
        require(state.focusReadingMode, "entering Focus Mode sets the presentation flag")
        require(!state.effectiveSidebarVisible
                    && !state.effectiveSearchSidebarVisible
                    && !state.effectiveRightPanelVisible
                    && !state.effectivePerformancePanelVisible
                    && !state.effectiveContentEditInspectorVisible
                    && !state.effectiveFillSignInspectorVisible
                    && !state.effectivePageOverviewVisible
                    && !state.showsScrollIndicatorLane,
                "Focus Mode hides every drawer, inspector, overview and the scroll lane")
        require(state.sidebarVisible && state.searchSidebarVisible && state.rightPanelVisible,
                "the raw chrome flags are preserved, not rewritten, by Focus Mode")
        require(state.sidebarTab == sidebarTab,
                "the selected sidebar tab survives entering Focus Mode")
        require(state.contentTextRecovery == "Focus draft",
                "an unresolved content draft survives entering Focus Mode")
        require(state.zoomPercent == zoom && state.scrollYPt == scroll,
                "entering Focus Mode changes neither zoom nor the reading offset")
        state.enterFocusReadingMode()
        require(state.focusReadingMode, "entering Focus Mode twice is idempotent")

        state.exitFocusReadingMode()
        require(!state.focusReadingMode, "leaving Focus Mode clears the presentation flag")
        require(state.effectiveSidebarVisible && state.effectiveSearchSidebarVisible
                    && state.effectiveRightPanelVisible,
                "leaving Focus Mode restores exactly the chrome that was open")
        require(state.sidebarTab == sidebarTab && state.contentTextRecovery == "Focus draft",
                "leaving Focus Mode loses neither the sidebar state nor the draft")
        require(state.zoomPercent == zoom && state.scrollYPt == scroll,
                "leaving Focus Mode changes neither zoom nor the reading offset")

        // With no zoom or viewport change, the mode switch alone must update
        // the canvas placements and clamp the old padded bottom offset.
        let gap = state.displayPageTop(1) - state.displayPageTop(0)
        state.scroll(toFraction: 1)
        state.enterFocusReadingMode()
        requireFocusBottom(state)
        state.setViewportSize(CGSize(width: 912, height: 712), focusBorder: false)
        requireFocusBottom(state)
        state.gotoPage(0)
        require(state.canvasPageFrames.first?.topPt == 0 && state.scrollYPt == 0,
                "the first page touches the focus canvas at the top")
        require(abs(state.displayPageTop(1) - gap) < 0.01,
                "the space between pages is unchanged")
        state.exitFocusReadingMode()
        require(abs((state.canvasPageFrames.first?.topPt ?? 0) * state.zoomFactor - AppState.zoomPresetInsetPt) < 0.01,
                "exiting at the same zoom restores the ordinary top inset")

        // Closing the last tab returns to the ordinary empty window instead of a chrome-less one.
        // A fresh state has no recovered draft that would legitimately hold the tab open.
        let closing = AppState(engine: focusModeEngine())
        closing.setViewportSize(CGSize(width: 900, height: 700))
        require(closing.newTab(url: fixture), "the closing fixture opens as a tab")
        closing.enterFocusReadingMode()
        require(closing.focusReadingMode, "the closing fixture is in Focus Mode")
        closing.closeTab(0)
        try await eventually("closing the last document clears it", { closing.document == nil })
        require(!closing.focusReadingMode, "closing the last document leaves Focus Mode")

        // The presentation token separates Focus Mode from a window resize.
        let fitted = AppState(engine: focusModeEngine())
        fitted.setViewportSize(CGSize(width: 900, height: 700))
        require(fitted.open(url: fixture), "the fitted-page fixture opens")
        fitted.zoomFitPage()
        fitted.scroll(toFraction: 0.4)
        let fittedZoom = fitted.zoomPercent
        let fittedScroll = fitted.scrollYPt
        let fittedSpacing = fitted.fittedPageExtraGapPt
        fitted.enterFocusReadingMode()
        require(fitted.displayPageTop(0) == 0, "Fit Page does not reintroduce a top inset in Focus Mode")
        // The sidebar, lane and toolbar collapse: the canvas grows in both axes while the
        // window itself keeps its frame. This is the layout change the mode flags; a real
        // window resize in the same mode must still feed Fit Page (asserted below).
        fitted.setViewportSize(CGSize(width: 1_137, height: 746))
        require(fitted.zoomPercent == fittedZoom,
                "the Focus Mode layout change keeps a Fit Page document at its percentage "
                    + "(got \(fitted.zoomPercent)%, want \(fittedZoom)%)")
        require(abs(fitted.scrollYPt - fittedScroll) < 0.5,
                "the Focus Mode layout change keeps the reading offset "
                    + "(got \(fitted.scrollYPt), want \(fittedScroll))")
        require(abs(fitted.fittedPageExtraGapPt - fittedSpacing) < 0.5,
                "the Focus Mode layout change keeps the fitted-page spacing")
        fitted.setViewportSize(CGSize(width: 1_149, height: 758), focusBorder: false)
        require(fitted.zoomPercent == fittedZoom && abs(fitted.scrollYPt - fittedScroll) < 0.5,
                "switching to borderless keeps Fit Page zoom and offset")
        fitted.exitFocusReadingMode()
        fitted.setViewportSize(CGSize(width: 900, height: 700))
        require(fitted.zoomPercent == fittedZoom && abs(fitted.scrollYPt - fittedScroll) < 0.5,
                "leaving Focus Mode keeps the fitted percentage and offset too")

        // A real window resize still feeds the Fit Page policy: the same chrome, a taller
        // window, and a page that now fits larger must be re-fitted.
        fitted.setViewportSize(CGSize(width: 1_137, height: 886))
        require(fitted.zoomPercent > fittedZoom,
                "a taller window still re-fits a Fit Page document "
                    + "(got \(fitted.zoomPercent)%, was \(fittedZoom)%)")
    }

    @MainActor
    private static func requireFocusBottom(_ state: AppState) {
        guard let page = state.canvasPageFrames.first(where: { $0.index == (state.document?.pageCount ?? 0) - 1 }) else {
            fail("FAIL: missing final page in Focus Mode")
        }
        let bottom = (page.topPt + page.heightPt - state.scrollYPt) * state.zoomFactor
        require(abs(bottom - state.viewportSizePt.height) < 0.01,
                "the last page touches the focus canvas at the bottom (\(bottom) vs \(state.viewportSizePt.height))")
    }

    @MainActor
    private static func focusModeEngine() -> RustEngine {
        do { return try RustEngine() }
        catch { fail("FAIL: the focus-mode checks need the Rust engine: \(error)") }
    }

    // MARK: - Source wiring

    @MainActor
    private static func focusModeSourceChecks(root: URL) throws {
        let appSource: String
        let windowSource: String
        do {
            appSource = try String(contentsOf: root.appendingPathComponent(
                "apps/macos/Sources/LyraReader/LyraReaderApp.swift"), encoding: .utf8)
            windowSource = try String(contentsOf: root.appendingPathComponent(
                "apps/macos/Sources/LyraReaderKit/ReaderWindow.swift"), encoding: .utf8)
        } catch {
            fail("FAIL: could not read the focus-mode sources: \(error)")
        }
        guard let viewGroup = appSource.range(of: "CommandGroup(after: .toolbar)"),
              let focusMenu = appSource.range(of: "FocusModeShortcut.menuTitle") else {
            fail("FAIL: the View command group does not carry the Focus Mode item")
        }
        require(viewGroup.lowerBound < focusMenu.lowerBound,
                "the Focus Mode command is in the View menu group")
        require(appSource.contains("keyboardShortcut(FocusModeShortcut.key"),
                "the View menu registers the focus-mode shortcut constant")
        require(appSource.contains("focusedState?.toggleFocusReadingMode()"),
                "the menu item calls the reader's own focus-mode toggle")
        require(appSource.contains("exitFocusReadingMode()"),
                "chrome-revealing menu commands leave Focus Mode before opening chrome")
        require(windowSource.contains("if state.focusReadingMode"),
                "the reader window switches its top chrome on the focus-mode flag")
        require(windowSource.contains("FocusModeEscapeHandler(isActive: state.focusReadingMode)"),
                "the reader window installs the Escape monitor only while focused")
        require(windowSource.contains(".accessibilityHidden(!state.effectiveSidebarVisible)"),
                "the hidden sidebar leaves the accessibility tree")
        require(windowSource.contains("if state.showsScrollIndicatorLane"),
                "the scroll lane is removed by Focus Mode")
        require(appSource.contains("Toggle(\"Show Focus Mode Border\""),
                "the View menu lets the reader switch between framed and borderless")
    }

    // MARK: - Hosted window

    @MainActor
    private static func focusModeWindowChecks(root: URL) async throws {
        let scratch = FileManager.default.temporaryDirectory
            .appendingPathComponent("lyra-focus-window-\(UUID())")
        try FileManager.default.createDirectory(at: scratch, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: scratch) }
        let first = scratch.appendingPathComponent("a.pdf")
        let second = scratch.appendingPathComponent("b.pdf")
        try FileManager.default.copyItem(
            at: root.appendingPathComponent("tests/fixtures/text-page.pdf"), to: first)
        try FileManager.default.copyItem(
            at: root.appendingPathComponent("tests/fixtures/multipage.pdf"), to: second)

        let state = AppState(engine: try RustEngine())
        let suite = "lyra-focus-mode-\(UUID())"
        let defaults = UserDefaults(suiteName: suite) ?? .standard
        defer { defaults.removePersistentDomain(forName: suite) }
        let model = AIAssistantModel(settings: AISettingsStore(
            defaults: defaults, keyStore: InMemoryAPIKeyStore(key: nil)))
        let harness = FocusModeHarness(state: state, model: model, defaults: defaults)
        defer { harness.close() }
        try await harness.mount()
        state.setDisplayCalibration(.uncalibratedDefault)
        require(state.newTab(url: first), "the focus-mode window fixture opens as a tab")
        try await eventually("the focus-mode fixture paints a page", {
            !state.canvasPageFrames.isEmpty
        })

        state.sidebarVisible = true
        state.sidebarTab = .outline
        state.searchSidebarVisible = false
        state.rightPanelVisible = true
        state.contentTextRecovery = "Focus draft"
        model.selectedTab = .chat
        state.scroll(toFraction: 0)
        // Record the baseline only after the drawer's opening animation has settled: its width
        // drives the canvas width the mode must not change.
        let expectedPanelWidth = ReaderSidePanelMetrics.totalWidth(
            contentWidth: state.rightPanelWidthPt)
        try await eventually("the assistant drawer settles at its open width", {
            abs(harness.panelTotalWidth - expectedPanelWidth) < 0.5
        })
        let expectedViewportWidth = harness.host.bounds.width
            - ReaderChrome.sidebarTotalWidthPt
            - expectedPanelWidth
        try await eventually("the canvas reports the settled drawer widths", {
            abs(state.viewportSizePt.width - expectedViewportWidth) < 2
        })
        let selection = try await selectFocusModeCharacters(state: state)
        state.zoomPercent = 120
        state.scroll(byScreenPoints: 140)
        let preset = FocusWindowLayout.recommended(paper: state.focusPaperSize!,
            display: harness.window.screen!.visibleFrame.size)
        let beforeZoom = state.zoomPercent
        let beforeScroll = state.scrollYPt
        let beforePage = state.currentPage
        let beforeViewport = state.viewportSizePt
        let beforeCanvas = harness.canvasRect
        let beforePanelWidth = harness.panelTotalWidth
        let presentation = NSApp.presentationOptions
        let beforeFrame = harness.window.frame
        let beforeMinSize = harness.window.contentMinSize
        func windowFitsPaper(bordered: Bool) -> Bool {
            harness.host.layoutSubtreeIfNeeded()
            let paper = state.document!.firstPageSize.width * state.zoomFactor
            let width = paper + (bordered ? 12 : 0)
            let available = harness.window.screen!.visibleFrame.width
            return abs(harness.window.frame.width - min(width, available)) < 1 &&
                abs(harness.canvasRect.width - min(paper, available - (bordered ? 12 : 0))) < 1 &&
                abs(harness.host.bounds.width - harness.window.frame.width) < 1
        }
        require(beforeViewport.width > 0 && beforeCanvas.width > 0,
                "the reading window has a measured canvas before Focus Mode")

        state.toggleFocusReadingMode()
        require(state.focusReadingMode, "the View menu's toggle enters Focus Mode")
        try await eventually("Focus Mode removes the tab strip and toolbar", {
            harness.host.layoutSubtreeIfNeeded()
            return harness.hoverArea != nil
                && windowFitsPaper(bordered: true)
                && harness.chromeView(.tabStrip) == nil
                && harness.chromeView(.toolbar) == nil
                && harness.chromeView(.scrollIndicatorLane) == nil
                && harness.chromeView(.pageHUD) == nil
                && abs(harness.panelTotalWidth) < 0.5
                && (harness.chromeRect(.sidebarSlot)?.width ?? 1) < 0.5
                && abs(state.viewportSizePt.width - (harness.host.bounds.width - 12)) < 2
        })
        let canvasRect = harness.canvasRect
        require(canvasRect == harness.host.bounds.insetBy(dx: 6, dy: 6),
                "a 6 pt frame surrounds all four sides (canvas \(canvasRect), host \(harness.host.bounds))")
        require(NSApp.presentationOptions == presentation,
                "Focus Mode leaves the system menu bar and Dock alone")
        guard let hover = harness.hoverArea, let dragArea = harness.dragAreaRect() else {
            fail("FAIL: missing focus hover area or drag edge")
        }
        require(dragArea.width == harness.host.bounds.width && dragArea.height == 24,
                "window dragging is confined to the top edge")
        func checkDragTargets() {
            let host = harness.host
            for x in [CGFloat(12), host.bounds.midX, host.bounds.maxX - 12] {
                let window = harness.window
                let point = host.convert(CGPoint(x: x, y: 16), to: nil)
                window.resetDrags()
                window.sendEvent(tabHitEvent(.leftMouseDown, at: point, in: window))
                window.sendEvent(tabHitEvent(.leftMouseUp, at: point, in: window))
                require(window.dragEvents == [point],
                        "pressing near the top edge starts a window drag at x=\(x)")
            }
            let below = host.convert(CGPoint(x: host.bounds.midX, y: 32), to: host.superview)
            require(host.hitTest(below) === harness.canvas, "the canvas receives presses below the drag strip")
        }
        checkDragTargets()
        let region = harness.host.convert(hover.bounds, from: hover)
        require(region.width <= 120 && region.height <= TabRowLayout.height,
                "the hover area is confined to the corner controls (\(region))")
        guard let hint = harness.chromeRect(.focusExitHint) else {
            fail("FAIL: missing Focus Mode exit hint")
        }
        require(abs(hint.midX - canvasRect.midX) < 1 && hint.maxY > canvasRect.maxY - 60,
                "the Escape hint is centered at the bottom")
        let hintPoint = harness.host.convert(CGPoint(x: hint.midX, y: hint.midY), to: harness.host.superview)
        require(harness.host.hitTest(hintPoint) === harness.canvas, "the hint passes clicks to the document")
        let buttons = [NSWindow.ButtonType.closeButton, .miniaturizeButton, .zoomButton]
            .compactMap { harness.window.standardWindowButton($0) }
        require(hover.trackingAreas.contains { $0.options.contains([.mouseEnteredAndExited, .inVisibleRect]) },
                "the corner tracks pointer entry and exit")
        hover.setHover(false)
        require(buttons.count == 3 && buttons.allSatisfy { $0.isHidden },
                "the native buttons are hidden away from the corner")
        require(hover.exitButton.isHidden, "the exit button starts hidden")
        hover.setHover(true)
        let exitRect = harness.host.convert(hover.exitButton.bounds, from: hover.exitButton)
        require(!hover.exitButton.isHidden && hover.exitButton.image != nil
                && exitRect.minX > TabRowLayout.trafficLightsTrailingEdge && region.contains(exitRect),
                "hover reveals the exit icon beside the native buttons")
        require(hover.exitButton.accessibilityLabel() == "Turn off Focus Mode",
                "the exit icon is labelled for VoiceOver")
        require(hover.exitButton.accessibilityHelp() == "Turn off Focus Mode (Esc)",
                "the exit icon explains the Escape shortcut to VoiceOver")
        require(hover.exitButton.accessibilityIdentifier() == "focusMode.exit",
                "the focus exit keeps a stable accessibility identifier")
        require(buttons.allSatisfy { !$0.isHidden && region.contains(harness.host.convert($0.bounds, from: $0)) },
                "hover reveals the three native buttons inside the tracking area")
        require(harness.canvasRect == canvasRect, "revealing controls does not shift the canvas")
        hover.setHover(false)
        require(hover.exitButton.isHidden && buttons.allSatisfy { $0.isHidden },
                "leaving the corner hides all four buttons")
        try await eventually("the hint fades without leaving Focus Mode", {
            harness.chromeView(.focusExitHint) == nil && state.focusReadingMode
        })
        defaults.set(false, forKey: FocusModeChrome.borderPreference)
        try await eventually("borderless mode gives the whole window to the canvas", {
            windowFitsPaper(bordered: false) && harness.canvasRect == harness.host.bounds
                && state.viewportSizePt == harness.host.bounds.size
        })
        checkDragTargets()
        defaults.set(true, forKey: FocusModeChrome.borderPreference)
        try await eventually("turning the border back on restores all four insets", {
            harness.canvasRect == canvasRect && state.viewportSizePt == canvasRect.size
        })
        require(canvasRect.height > beforeCanvas.height + 70,
                "the canvas gains the height of both top rows minus the frame")
        require(state.viewportSizePt.width > beforeViewport.width + 200,
                "hiding the sidebar and assistant gives their width to the document "
                    + "(\(beforeViewport.width) → \(state.viewportSizePt.width))")
        require(harness.canvasOwnsCentreHit(),
                "the canvas still receives a click at its centre while focused")
        require(harness.window.styleMask.contains(.resizable),
                "the focus window keeps its resizable style")
        require(harness.window.frame.height == beforeFrame.height &&
                abs(harness.window.frame.midX - beforeFrame.midX) < 1 && windowFitsPaper(bordered: true),
                "entering Focus Mode centers a paper-width window without changing height")

        require(state.zoomPercent == preset,
                "first entry uses the display preset even from a custom normal zoom")
        require(abs(state.scrollYPt - beforeScroll) < 0.01,
                "entering Focus Mode keeps the reading offset "
                    + "(\(state.scrollYPt) vs \(beforeScroll))")
        require(state.currentPage == beforePage, "entering Focus Mode keeps the current page")
        // Everything the reader was working on is still there, only hidden.
        require(state.selection?.range == selection,
                "the text selection survives entering Focus Mode")
        require(state.contentTextRecovery == "Focus draft",
                "the content draft survives entering Focus Mode")
        require(state.sidebarTab == .outline,
                "the sidebar's selected tab survives entering Focus Mode")
        require(state.sidebarVisible, "the sidebar's raw open flag survives Focus Mode")
        require(state.rightPanelVisible,
                "the assistant's raw open flag survives Focus Mode (it is hidden, not closed)")
        require(model.selectedTab == .chat,
                "the assistant keeps its workspace while its drawer is hidden")

        // Escape is the discoverable exit and goes through the real AppKit event monitor.
        try await escapeThroughInstalledMonitor(harness)
        try await eventually("Escape restores the reader chrome", {
            harness.host.layoutSubtreeIfNeeded()
            return !state.focusReadingMode
                && harness.chromeView(.tabStrip) != nil
                && harness.chromeView(.toolbar) != nil
                && harness.hoverArea == nil
                && harness.window.frame == beforeFrame && harness.window.contentMinSize == beforeMinSize
                && harness.chromeView(.scrollIndicatorLane) != nil
                && harness.chromeView(.pageHUD) != nil
                && (harness.chromeRect(.sidebarSlot)?.width ?? 0) > 250
                && abs(harness.panelTotalWidth - beforePanelWidth) < 0.5
                && abs(state.viewportSizePt.width - beforeViewport.width) < 2
        })
        require(buttons.allSatisfy { !$0.isHidden }, "Escape restores the native buttons")
        require(abs(state.viewportSizePt.width - beforeViewport.width) < 2,
                "leaving Focus Mode restores the canvas width")
        require(state.zoomPercent == beforeZoom && abs(state.scrollYPt - beforeScroll) < 0.01,
                "Escape leaves zoom and reading offset unchanged")
        require(state.selection?.range == selection,
                "Escape leaves the text selection intact")
        require(state.rightPanelVisible && state.sidebarVisible,
                "Escape restores the drawers that were open before Focus Mode")
        require(state.contentTextRecovery == "Focus draft",
                "Escape leaves the content draft intact")
        guard let tabStrip = harness.chromeRect(.tabStrip),
              let toolbar = harness.chromeRect(.toolbar),
              let lane = harness.chromeRect(.scrollIndicatorLane) else {
            fail("FAIL: the restored chrome has no measurable frames")
        }
        require(abs(tabStrip.height - TabRowLayout.height) < 0.5,
                "the restored tab strip has its own height")
        require(toolbar.height > 20, "the restored toolbar has its own height")
        require(abs(lane.width - ReaderChrome.scrollIndicatorLaneWidthPt) < 0.5
                && abs(lane.maxX - harness.canvasRect.maxX) < 0.5,
                "the restored indicator overlays the trailing edge of the viewport")

        // The draft has now been proven to survive Focus Mode and Escape. Resolve it before the
        // tab switches: an unresolved recovered draft deliberately blocks document changes.
        state.contentTextRecovery = nil

        state.zoomActual()
        state.enterFocusReadingMode()
        try await eventually("entry at actual size applies the display preset") {
            state.zoomPercent == preset && windowFitsPaper(bordered: true)
        }
        state.exitFocusReadingMode()
        try await eventually("leaving automatic focus restores the original zoom and frame") {
            state.zoomPercent == 100 && harness.window.frame == beforeFrame
        }
        state.zoomToPreset(beforeZoom)

        for bordered in [true, false] {
            defaults.set(bordered, forKey: FocusModeChrome.borderPreference)
            state.enterFocusReadingMode()
            try await eventually("re-entering Focus Mode shows the hint again", {
                harness.hoverArea != nil && harness.chromeView(.focusExitHint) != nil &&
                    windowFitsPaper(bordered: bordered)
            })
            require(state.zoomPercent == (bordered ? preset : 130),
                    "automatic entry is temporary and the manual zoom survives a border change")
            let base = harness.window.frame
            state.zoomOut()
            try await eventually("zoom out narrows the focus window") { windowFitsPaper(bordered: bordered) }
            let smaller = harness.window.frame
            require(smaller.height < base.height && abs(smaller.height - base.height * smaller.width / base.width) < 2,
                    "zooming out preserves the focus window aspect ratio")
            state.zoomIn()
            try await eventually("zoom in widens the focus window") { windowFitsPaper(bordered: bordered) }
            let pinchStart = state.scrollYPt
            _ = state.zoomByPinch(-0.13, anchorViewY: 0)
            try await eventually("trackpad zoom resizes the focus window") { windowFitsPaper(bordered: bordered) }
            _ = state.zoomByPinch(0.13, anchorViewY: 0)
            try await eventually("reversing the pinch restores the window and reading position") {
                windowFitsPaper(bordered: bordered) && abs(state.scrollYPt - pinchStart) < 0.01
            }
            // Catch a one-frame gap before the scroll view's async report
            // can correct it. Zoom from the bottom of the one-page fixture.
            guard let canvas = harness.canvas else { fail("missing zoom canvas") }
            let originalOffset = state.scrollYPt
            let originalZoom = state.zoomPercent
            state.zoomToPreset(80)
            try await eventually("the smaller focus window settles") { windowFitsPaper(bordered: bordered) }
            for _ in 0..<3 {
                state.scroll(byScreenPoints: 1e7)
                state.zoomByPinch(0.07, anchorViewY: canvas.bounds.height * 0.75)
                let height = canvas.bounds.height
                let bottom = (state.contentHeightPt - canvas.scrollYPt) * canvas.zoom
                require(abs(state.viewportSizePt.height - height) < 0.01 && canvas.lastAttemptViewportSize.height == height,
                        "the zoom commit and drawable use the resized viewport immediately")
                require(bottom >= min(height, state.contentHeightPt * canvas.zoom) - 0.01,
                        "the first zoom frame covers the bottom edge of the paper")
            }
            state.zoomToPreset(originalZoom)
            state.scroll(byScreenPoints: (originalOffset - state.scrollYPt) * state.zoomFactor)
            try await eventually("the original focus width returns") { windowFitsPaper(bordered: bordered) }
            try await checkFocusEdgeDrag(harness, bordered: bordered)
            state.zoomToPreset(bordered ? 130 : 100)
            try await eventually("preset zoom resizes the focus window") { windowFitsPaper(bordered: bordered) }
            guard let area = harness.hoverArea else { fail("FAIL: missing exit control") }
            area.setHover(true)
            let button = area.exitButton
            let hitPoint = button.convert(CGPoint(x: button.bounds.midX, y: button.bounds.midY),
                                          to: harness.host.superview)
            require(harness.host.hitTest(hitPoint) === button,
                    "the exit button receives hits above the drag strip")
            button.performClick(nil)
            try await eventually("clicking exit restores the toolbar and removes the hint", {
                !state.focusReadingMode && harness.chromeView(.toolbar) != nil
                    && harness.chromeView(.focusExitHint) == nil && harness.hoverArea == nil
                    && harness.window.frame == beforeFrame
            })
            require(buttons.allSatisfy { !$0.isHidden }, "clicking exit restores the native buttons")
            require(state.zoomPercent == beforeZoom, "manual focus zoom leaves the regular zoom intact")
        }
        defaults.set(true, forKey: FocusModeChrome.borderPreference)

        // A tab switch and a document switch keep the presentation state.
        require(state.newTab(url: second), "a second tab opens in the focus-mode window")
        try await eventually("the second tab's document loads", { state.document?.pageCount == 3 })
        state.selectTab(0)
        try await eventually("the first tab returns", { state.document?.pageCount == 1 })
        state.enterFocusReadingMode()
        try await eventually("focus mode is active before the tab switch", {
            harness.hoverArea != nil && harness.chromeView(.tabStrip) == nil
                && windowFitsPaper(bordered: true)
                && abs(state.viewportSizePt.height - harness.canvasRect.height) < 1
        })
        // Earlier edge drags and automatic fits can clamp a one-page
        // document. Measure this switch from a known, nonzero position
        // in the settled focus viewport on the current display.
        state.scroll(toFraction: 0.5)
        let switchOffset = state.scrollYPt
        require(switchOffset > 0, "the first tab has a reading position to restore")
        state.selectTab(1)
        try await eventually("switching tabs keeps Focus Mode and hides its chrome", {
            harness.host.layoutSubtreeIfNeeded()
            return state.focusReadingMode
                && state.document?.pageCount == 3
                && harness.hoverArea != nil
                && harness.chromeView(.tabStrip) == nil
                && harness.chromeView(.toolbar) == nil
        })
        require(harness.canvasOwnsCentreHit(),
                "the switched-to tab's canvas is usable while focused")
        state.selectTab(0)
        try await eventually("switching back keeps Focus Mode", {
            state.focusReadingMode && state.document?.pageCount == 1
                && harness.hoverArea != nil
        })
        require(abs(state.scrollYPt - switchOffset) < 1,
                "the first tab's reading offset survives the focus-mode tab switch "
                    + "(\(state.scrollYPt) vs \(switchOffset))")
        require(state.newTab(url: second), "a document switch can open while focused")
        try await eventually("opening a document while focused keeps the mode", {
            state.focusReadingMode && state.document?.pageCount == 3
                && harness.hoverArea != nil
        })
        try await escapeThroughInstalledMonitor(harness)
        try await eventually("Escape exits Focus Mode after a document switch", {
            !state.focusReadingMode && harness.chromeView(.tabStrip) != nil
        })
        require(state.tabs.count == 3, "the tabs opened during Focus Mode remain open")

        // A remembered 100% must override automatic sizing and leave the normal fit intact.
        state.selectTab(0)
        try await eventually("the fitted tab is active", { state.document?.pageCount == 1 })
        state.zoomFitPage()
        let focusedFitZoom = state.zoomPercent
        let focusedFitScroll = state.scrollYPt
        state.enterFocusReadingMode()
        try await eventually("the fitted document is in Focus Mode", {
            state.focusReadingMode && harness.hoverArea != nil && windowFitsPaper(bordered: true)
        })
        require(state.zoomPercent == 100, "manual 100% wins over the suggested display zoom")
        state.zoomToPreset(50)
        try await eventually("the whole page fits at low zoom without side gutters") {
            windowFitsPaper(bordered: true) && state.scrollYPt == 0
        }
        try await escapeThroughInstalledMonitor(harness)
        try await eventually("leaving the fitted document's Focus Mode", {
            !state.focusReadingMode && harness.chromeView(.tabStrip) != nil &&
                harness.window.frame == beforeFrame
        })
        require(state.zoomPercent == focusedFitZoom && state.hasFittedPageSpacing,
                "Escape restores the Fit Page percentage and spacing")
        require(abs(state.scrollYPt - focusedFitScroll) < 0.5,
                "leaving Focus Mode keeps a fitted document's offset")

        state.zoomToPreset(45)
        state.enterFocusReadingMode()
        try await eventually("the saved low focus zoom survives the change of viewport height") {
            state.zoomPercent == 50 && windowFitsPaper(bordered: true)
        }
        state.exitFocusReadingMode()
        try await eventually("a separate low normal zoom is restored even below Fit Page") {
            harness.window.frame == beforeFrame && state.zoomPercent == 45 && harness.hoverArea == nil
        }

        // Closing the window while focused must tear the monitor down, not trap the app in a
        // half-presented mode. The session owns no process-wide focus state, so the evidence is
        // that the close path runs after a focused close without a hung event monitor.
        state.contentTextRecovery = nil
        state.enterFocusReadingMode()
        try await eventually("the window is focused before it closes", {
            state.focusReadingMode && harness.hoverArea != nil && state.zoomPercent == 50 &&
                windowFitsPaper(bordered: true)
        })
        // A real window resize while focused: the native frame still changes.
        let focusedHeight = harness.canvasRect.height
        harness.window.setContentSize(CGSize(width: 960, height: 660))
        harness.window.contentView?.layoutSubtreeIfNeeded()
        try await eventually("the focused window still accepts a resize", {
            harness.host.layoutSubtreeIfNeeded()
            return state.focusReadingMode
                && harness.hoverArea != nil
                && abs(harness.canvasRect.height - focusedHeight) > 10
                && harness.window.frame.width >= 959
        })
        harness.window.close()
        try await eventually("focus mode clears when its window closes", {
            !state.focusReadingMode
        })
    }

    // MARK: Window helpers

    @MainActor
    private static func checkFocusEdgeDrag(_ harness: FocusModeHarness, bordered: Bool) async throws {
        let window = harness.window
        let state = harness.state
        let center = NotificationCenter.default
        let base = window.frame
        let margin: CGFloat = bordered ? 12 : 0
        for left in [false, true] {
            center.post(name: NSWindow.willStartLiveResizeNotification, object: window)
            let paper = state.focusPaperSize!.width
            let sizer = state.focusWindowSizer!
            require(sizer.constrainedDragWidth(1) == ceil(paper * CGFloat(AppState.minimumZoomPercent) / 100 + margin)
                    && sizer.constrainedDragWidth(100000) == floor(paper * CGFloat(AppState.maximumZoomPercent) / 100 + margin),
                    "the native drag stops at the document zoom limits")
            var frame = base
            for delta: CGFloat in [53, 71, 20] {
                frame.size.width = base.width - delta
                if left { frame.origin.x = base.minX + delta }
                window.setFrame(frame, display: true)
                let expected = frame.width - margin
                try await eventually("the PDF follows the dragged edge at sub-percent precision") {
                    harness.host.layoutSubtreeIfNeeded()
                    return abs(state.document!.firstPageSize.width * state.zoomFactor - expected) < 0.01 &&
                        abs(harness.canvasRect.width - expected) < 1
                }
            }
            center.post(name: NSWindow.didEndLiveResizeNotification, object: window)
            try await Task.sleep(for: .milliseconds(50))
            require(window.frame == frame, "the opposite edge stays fixed after mouse-up")
        }
        guard let sizer = state.focusWindowSizer else { fail("missing focus window sizer") }
        let zoom = state.effectiveZoomPercent
        let scroll = state.scrollYPt
        for _ in 0..<8 { _ = sizer.enqueue(0.18, anchor: 100) }
        try await eventually("pinch packets combine without losing fractional magnification") {
            abs(state.effectiveZoomPercent - zoom - 1.44) < 0.001 &&
            abs(window.frame.width - margin - state.document!.firstPageSize.width * state.zoomFactor) < 1
        }
        // Reverse at the same pointer location so the zoom anchor does not
        // intentionally advance the reading position before the tab-switch test.
        _ = sizer.enqueue(-1.44, anchor: 100)
        try await eventually("reversing the grouped gesture restores its page anchor") {
            abs(state.effectiveZoomPercent - zoom) < 0.001 && abs(state.scrollYPt - scroll) < 0.01
        }
        try await eventually("the focus gesture releases its refresh driver") { !sizer.interactive }
    }

    @MainActor
    private static func selectFocusModeCharacters(state: AppState) async throws -> ClosedRange<Int> {
        guard let engine = state.engine as? RustEngine else {
            fail("FAIL: the focus-mode selection check needs the Rust engine")
        }
        let text = try await engine.textPage(0)
        let characters = text.chars
        guard characters.count > 16 else {
            fail("FAIL: the focus-mode fixture needs a text layer")
        }
        guard let placement = state.canvasPageFrames.first(where: { $0.index == 0 }) else {
            fail("FAIL: the focus-mode fixture's first page is not visible")
        }
        let start = characters.firstIndex { $0.unicode > 32 } ?? 0
        let end = min(start + 10, characters.count - 1)
        func point(_ index: Int) -> CGPoint {
            let character = characters[index]
            return CGPoint(
                x: placement.leftPt + character.xPt + min(1, character.widthPt / 2),
                y: placement.topPt + character.yPt + max(1, character.heightPt / 2))
        }
        var attempts = 0
        while state.selection == nil && attempts < 100 {
            state.beginSelection(at: point(start))
            attempts += 1
            if state.selection == nil { try await Task.sleep(for: .milliseconds(20)) }
        }
        state.extendSelection(to: point(end))
        guard let selection = state.selection else {
            fail("FAIL: the focus-mode fixture produced no text selection")
        }
        return selection.range
    }

    /// Drives the Escape path through the local monitor the reader window actually installed.
    ///
    /// The event is not posted into the queue: this check process does not run
    /// `NSApplication.run()`, so pumping the application event loop here would hand the main
    /// task to AppKit's queue drain. Creating the key event and calling the installed monitor's
    /// own consume step exercises the same decision and the same exit closure the AppKit monitor
    /// invokes on a real key press.
    @MainActor
    private static func escapeThroughInstalledMonitor(_ harness: FocusModeHarness) async throws {
        harness.window.makeKey()
        harness.window.orderFrontRegardless()
        guard let monitor = harness.findEscapeMonitor() else {
            fail("FAIL: the reader window did not install the Escape monitor")
        }
        require(monitor.isMonitoring, "Focus Mode installs the local Escape monitor")
        guard let event = NSEvent.keyEvent(
            with: .keyDown, location: .zero, modifierFlags: [],
            timestamp: ProcessInfo.processInfo.systemUptime,
            windowNumber: harness.window.windowNumber, context: nil,
            characters: "\u{1B}", charactersIgnoringModifiers: "\u{1B}",
            isARepeat: false, keyCode: 53) else {
            fail("FAIL: could not create the Escape key event")
        }
        require(monitor.consume(event),
                "the installed Escape monitor consumes an unmodified Escape key")
        require(!harness.state.focusReadingMode,
                "Escape leaves Focus Mode through the installed monitor")
        try await eventually("the Escape monitor is removed once Focus Mode ends", {
            harness.findEscapeMonitor()?.isMonitoring != true
        })
    }
}
