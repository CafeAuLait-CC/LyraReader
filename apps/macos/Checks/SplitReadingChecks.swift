import AppKit
@testable import LyraReaderKit
import SwiftUI

/// Same-window split reading: balanced and resizable panes, the document
/// pane lifecycle, the full-height Lyra pane, screen clamping, active-pane command routing and
/// cleanup of both panes.
///
/// The layout assertions read the real AppKit frames of a hosted `ReaderSplitRoot` — the same view
/// tree the app puts in a reader window — rather than a mirror of its arithmetic. The screen widths
/// the clamp applies to are injected (`ReaderSession.splitScreenFrameOverride`) so the result does
/// not depend on the display the suite runs on.
extension ReaderChecks {
    @MainActor static func splitReadingChecks(root: URL) async throws {
        splitGeometryChecks()

        let scratch = FileManager.default.temporaryDirectory
            .appendingPathComponent("lyra-split-reading-\(UUID())")
        try FileManager.default.createDirectory(at: scratch, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: scratch) }
        let primary = scratch.appendingPathComponent("primary.pdf")
        let secondary = scratch.appendingPathComponent("secondary.pdf")
        try FileManager.default.copyItem(
            at: root.appendingPathComponent("tests/fixtures/text-page.pdf"), to: primary)
        try FileManager.default.copyItem(
            at: root.appendingPathComponent("tests/fixtures/multipage.pdf"), to: secondary)
        let invalid = scratch.appendingPathComponent("not-a-pdf.txt")
        try Data("this is not a PDF".utf8).write(to: invalid)

        let settingsSuite = "lyra-reader-split-reading-ai-\(UUID().uuidString)"
        let settingsDefaults = UserDefaults(suiteName: settingsSuite) ?? UserDefaults.standard
        settingsDefaults.removePersistentDomain(forName: settingsSuite)
        defer { settingsDefaults.removePersistentDomain(forName: settingsSuite) }
        let settings = AISettingsStore(
            defaults: settingsDefaults, keyStore: InMemoryAPIKeyStore(key: nil))

        try await splitDocumentChecks(primary: primary, secondary: secondary, settings: settings)
        try await splitLyraChecks(primary: primary, settings: settings)
        try await splitClampChecks(primary: primary, secondary: secondary, settings: settings)
        try await splitFailureChecks(primary: primary, secondary: secondary, invalid: invalid,
                                     settings: settings)
        try await splitWindowCloseChecks(primary: primary, secondary: secondary, settings: settings)
        print("Split-reading checks passed")
    }

    // MARK: - The width rule (pure, modelled screens)

    @MainActor
    private static func splitGeometryChecks() {
        func plan(_ outcome: ReaderSplitGeometry.Outcome) -> ReaderSplitGeometry.Plan? {
            if case .opened(let plan) = outcome { return plan }
            return nil
        }
        func refused(_ outcome: ReaderSplitGeometry.Outcome) -> Bool {
            if case .refused = outcome { return true }
            return false
        }

        // A wide screen fits two equal documents: the window grows by the second pane, and the
        // primary keeps exactly the width it captured.
        if let wide = plan(ReaderSplitGeometry.resolve(
            mode: .document, primaryWidth: 1200, availableWidth: 2560)) {
            require(wide.primaryWidth == 1200, "the wide plan keeps the 1200 pt primary")
            require(wide.secondaryWidth == 1200,
                    "a document split asks for a second pane as wide as the primary")
            require(wide.dividerWidth == ReaderSplitGeometry.dividerWidth,
                    "the window growth includes the divider")
            require(wide.totalContentWidth == 2401,
                    "the wide plan is primary + divider + second pane "
                        + "(measured \(wide.totalContentWidth))")
            require(!wide.wasClamped, "a 2560 pt screen does not clamp a 2401 pt split")
        } else {
            fail("the 2560 pt screen must fit a 1200 pt document split")
        }

        for original in [900.0, 1200.0] {
            guard let normal = plan(ReaderSplitGeometry.resolve(
                mode: .document, primaryWidth: original, availableWidth: 1440)) else {
                fail("the screen fits two equal reading columns")
            }
            require(normal.originalWidth == original && normal.wasClamped,
                    "the pre-split width is retained for closing")
            require(normal.primaryWidth == 720 && normal.secondaryWidth == 719,
                    "documents share the available space around a single point divider")
            require(normal.primaryWidth(in: 1440, fraction: 0) == 360 &&
                    normal.primaryWidth(in: 1440, fraction: 1) == 1079,
                    "dragging stops before either document becomes unreadable")
        }
        require(refused(ReaderSplitGeometry.resolve(
            mode: .document, primaryWidth: 0, availableWidth: 1440)),
                "a window with no measurable width is refused")
        require(refused(ReaderSplitGeometry.resolve(
            mode: .lyra, primaryWidth: 1200, availableWidth: 1080)),
                "Lyra needs space for both the toolbar and the assistant")
        guard let narrow = plan(ReaderSplitGeometry.resolve(
            mode: .lyra, primaryWidth: 1200, availableWidth: 1440)) else {
            fail("a laptop screen can open the Lyra workspace")
        }
        require(narrow.primaryWidth == 935 && narrow.secondaryWidth == 504,
                "Lyra gets about a third of the screen")
        require(narrow.primaryWidth(in: 1440, fraction: 0) == 720 &&
                narrow.primaryWidth(in: 1440, fraction: 1) == 1079,
                "Lyra resizing respects both minimums")

        // No screen (headless): no clamp, the preferred width is used.
        if let unbounded = plan(ReaderSplitGeometry.resolve(
            mode: .document, primaryWidth: 900, availableWidth: nil)) {
            require(unbounded.secondaryWidth == 900 && !unbounded.wasClamped,
                    "without a screen the preferred second width is used unclamped")
            require(unbounded.totalContentWidth == 1801,
                    "the unbounded plan still counts the divider")
        } else {
            fail("a split without a screen must still plan")
        }

        // The Lyra pane is a 480...640 pt reading column, not half of a huge window.
        if let lyra = plan(ReaderSplitGeometry.resolve(
            mode: .lyra, primaryWidth: 1200, availableWidth: 1920)) {
            require(lyra.secondaryWidth == 600,
                    "a 1200 pt primary asks for a 600 pt Lyra pane "
                        + "(measured \(lyra.secondaryWidth))")
            require(lyra.totalContentWidth == 1801, "the Lyra plan keeps the primary width too")
            require(!lyra.wasClamped, "the 1920 pt screen fits the 600 pt Lyra pane")
        } else {
            fail("the Lyra plan must open at 1200 + 600 + divider on a 1920 pt screen")
        }
        require(ReaderSplitGeometry.preferredLyraPaneWidth(primaryWidth: 600) == 480,
                "a small window still gives Lyra its 480 pt minimum")
        require(ReaderSplitGeometry.preferredLyraPaneWidth(primaryWidth: 4000) == 640,
                "a very large window does not stretch Lyra past 640 pt")

        // Several modelled screens: whatever opens, the columns start equal, the
        // second pane is at least its minimum, and the window does not exceed the screen.
        for screenWidth in [1440.0, 1920.0, 2560.0] {
            let outcome = ReaderSplitGeometry.resolve(
                mode: .document, primaryWidth: 900, availableWidth: screenWidth)
            guard let opened = plan(outcome) else {
                fail("a 900 pt primary must split on a \(Int(screenWidth)) pt screen")
            }
            require(abs(opened.primaryWidth - opened.secondaryWidth) <= 1,
                    "screen \(Int(screenWidth)): the panes are balanced")
            require(opened.secondaryWidth >= ReaderSplitGeometry.minimumDocumentPaneWidth,
                    "screen \(Int(screenWidth)): the second pane is not a sliver")
            require(opened.totalContentWidth <= screenWidth + 0.5,
                    "screen \(Int(screenWidth)): the window is clamped to the screen")
            require(opened.totalContentWidth
                        == opened.primaryWidth + opened.dividerWidth + opened.secondaryWidth,
                    "screen \(Int(screenWidth)): the total is primary + divider + second")
        }
    }

    // MARK: - Document split

    @MainActor
    private static func splitDocumentChecks(primary: URL, secondary: URL,
                                            settings: AISettingsStore) async throws {
        let harness = SplitReadingHarness(engine: try RustEngine(), settings: settings)
        defer { harness.teardown() }
        try await harness.mount()
        try await harness.openPrimary(primary)
        // Model a wide desktop so the first split is not clamped: the window can grow by a full
        // second document. The clamp path is exercised separately below.
        harness.session.splitScreenFrameOverride = CGRect(x: 0, y: 79, width: 1920, height: 976)

        let primaryWidthBefore = harness.windowContentWidth
        let canvasWidthBefore = try await harness.stablePrimaryCanvasWidth()
        let initialZoom = harness.state.zoomPercent
        require(primaryWidthBefore >= 900,
                "the hosted window is at least the readers' 900 pt minimum "
                    + "(measured \(primaryWidthBefore))")

        require(harness.session.splitWithDocument(secondary),
                "Split with Document opens the second fixture")
        guard let split = harness.session.split else {
            fail("the split state exists after a successful document split")
        }
        require(split.mode == .document, "the split reports document mode")
        require(harness.session.commandState === harness.state,
                "the primary pane is the active pane when a split opens")
        require(harness.session.windowCloseStates.count == 2,
                "both panes' documents are part of the window close contract")
        require(split.secondaryState !== harness.state,
                "the second document has its own state and engine")
        require(split.secondaryState?.document?.url?.standardizedFileURL
                    == secondary.standardizedFileURL,
                "the second document opened through the ordinary open path")

        let plan = split.plan
        require(abs(plan.primaryWidth - primaryWidthBefore) < 0.5,
                "the plan captured the window's content width "
                    + "(\(plan.primaryWidth) vs \(primaryWidthBefore))")
        require(abs(plan.secondaryWidth - primaryWidthBefore) < 0.5,
                "the document split asks for a pane as wide as the primary")
        require(!plan.wasClamped,
                "the modelled 1920 pt screen fits two \(Int(primaryWidthBefore)) pt panes")

        try await harness.waitForLayout("the window grows by the second pane and the divider") {
            abs(harness.windowContentWidth - plan.totalContentWidth) < 0.5
                && abs((harness.paneFrame(.primary)?.width ?? 0) - primaryWidthBefore) < 0.5
                && abs((harness.paneFrame(.secondary)?.width ?? 0) - plan.secondaryWidth) < 0.5
        }
        require(harness.paneFrame(.secondary) != nil,
                "the second reading pane is in the hierarchy")
        if let divider = harness.allViews(ReaderSplitDividerMarkerView.self).first {
            require(abs(divider.bounds.width - ReaderSplitGeometry.dividerWidth) < 0.5,
                    "the divider lane is \(Int(ReaderSplitGeometry.dividerWidth)) pt wide")
        } else {
            fail("the split divider marker exists between the panes")
        }
        require(abs(harness.window.contentMinSize.width - plan.minimumContentWidth) < 0.5,
                "the window cannot be dragged below the minimum split width "
                    + "(min \(harness.window.contentMinSize.width), expected \(plan.minimumContentWidth))")
        require(harness.window.frame.minX >= -0.5 && harness.window.frame.maxX <= 1920.5,
                "the grown window stays inside the modelled screen "
                    + "(x \(harness.window.frame.minX)..\(harness.window.frame.maxX))")

        _ = try await harness.stablePrimaryCanvasWidth()
        require(!harness.state.sidebarVisible && split.secondaryState?.sidebarVisible == false,
                "both panes begin with their outlines closed")
        guard let rule = harness.allViews(ReaderSplitDividerMarkerView.self).first else { fail("missing divider") }
        harness.window.makeKeyAndOrderFront(nil)
        let line = rule.convert(rule.bounds, to: nil)
        guard let handle = harness.host.hitTest(CGPoint(x: line.midX + 3, y: line.midY)) else {
            fail("the transparent divider region accepts hits")
        }
        for type in [NSEvent.EventType.leftMouseDown, .leftMouseDragged, .leftMouseUp] {
            let point = CGPoint(x: type == .leftMouseDown ? line.midX + 3 : 643.5, y: line.midY)
            let event = NSEvent.mouseEvent(with: type, location: point,
                modifierFlags: [], timestamp: ProcessInfo.processInfo.systemUptime,
                windowNumber: harness.window.windowNumber, context: nil, eventNumber: 1,
                clickCount: 1, pressure: type == .leftMouseUp ? 0 : 1)!
            if type == .leftMouseDown { handle.mouseDown(with: event) }
            else if type == .leftMouseDragged { handle.mouseDragged(with: event) }
            else { handle.mouseUp(with: event) }
        }
        try await harness.waitForLayout("the divider moves without resizing the window") {
            abs((harness.paneFrame(.primary)?.width ?? 0) - 640) < 0.5 &&
                abs(harness.windowContentWidth - plan.totalContentWidth) < 0.5
        }
        harness.session.resetSplitRatio()
        try await harness.waitForLayout("reset restores equal widths") {
            abs((harness.paneFrame(.primary)?.width ?? 0) - primaryWidthBefore) < 0.5
        }

        guard let primaryPane = harness.paneFrame(.primary),
              let secondaryPane = harness.paneFrame(.secondary) else {
            fail("both document pane markers have frames")
        }
        _ = try await harness.stablePrimaryCanvasWidth()

        let primaryCanvases = harness.views(MetalCanvasView.self, inside: primaryPane)
        let secondaryCanvases = harness.views(MetalCanvasView.self, inside: secondaryPane)
        require(primaryCanvases.count == 1, "the primary pane hosts exactly one canvas")
        require(secondaryCanvases.count == 1, "the second pane hosts exactly one canvas")
        if let primaryCanvas = primaryCanvases.first, let secondaryCanvas = secondaryCanvases.first {
            let primaryTop = primaryCanvas.convert(primaryCanvas.bounds, to: nil).maxY
            let secondaryTop = secondaryCanvas.convert(secondaryCanvas.bounds, to: nil).maxY
            require(abs(primaryTop - secondaryTop) < 0.5,
                    "the shared toolbar keeps both canvases on one line "
                        + "(\(primaryTop) vs \(secondaryTop))")
        }
        require(harness.allViews(ReaderChromeMarkerView.self).filter { $0.kind == .toolbar }.count == 1,
                "both panes share one toolbar")

        // The second document is independent: scrolling and zooming it changes neither the
        // primary document's position nor its zoom.
        guard let second = split.secondaryState else { fail("the second state exists") }
        // Settle the second pane's canvas before touching its zoom. Its first real viewport
        // height can legitimately adopt a Fit Page percentage (the fit depends on the display
        // calibration), so the pane may not start at 100% on a different machine. Reading the
        // pane's own settled value makes the step assertion independent of that display.
        _ = try await harness.stableCanvasWidth(second)
        let primaryScroll = harness.state.scrollYPt
        second.gotoPage(1)
        require(second.scrollYPt > 0, "the second document scrolls to its second page")
        require(harness.state.scrollYPt == primaryScroll,
                "scrolling the second pane leaves the primary pane's position alone")

        let primaryZoomBefore = try await harness.stableZoom(harness.state)
        let secondaryZoomBefore = try await harness.stableZoom(second)
        require(secondaryZoomBefore < AppState.maximumZoomPercent,
                "the second pane starts below the maximum zoom "
                    + "(settled at \(secondaryZoomBefore)%)")
        second.zoomIn()
        let secondaryZoomAfter = try await harness.stableZoom(second)
        let expectedSecondaryZoom = min(AppState.maximumZoomPercent, secondaryZoomBefore + 10)
        require(secondaryZoomAfter == expectedSecondaryZoom,
                "zooming the second pane changes its own zoom "
                    + "(\(secondaryZoomBefore)% → \(secondaryZoomAfter)%, "
                    + "expected \(expectedSecondaryZoom)%)")
        require(harness.state.zoomPercent == primaryZoomBefore,
                "zooming the second pane leaves the primary pane's zoom alone "
                    + "(\(harness.state.zoomPercent)% vs \(primaryZoomBefore)%)")

        // Swap is an arrangement change: both documents and their widths stay put.
        require(harness.session.canSwapSplitPanes, "a document split can swap its panes")
        if let before = harness.paneFrame(.primary), let other = harness.paneFrame(.secondary) {
            require(before.minX < other.minX, "the primary pane starts on the left")
        }
        harness.session.swapSplitPanes()
        try await harness.waitForLayout("the two panes swap sides") {
            guard let left = harness.paneFrame(.secondary),
                  let right = harness.paneFrame(.primary) else { return false }
            return left.minX < right.minX
        }
        require(harness.session.splitPanesSwapped, "the session records the swapped arrangement")
        require(abs((harness.paneFrame(.primary)?.width ?? 0) - primaryWidthBefore) < 0.5,
                "swapping does not change the primary pane's width")
        harness.session.swapSplitPanes()
        try await harness.waitForLayout("the panes swap back") {
            guard let left = harness.paneFrame(.primary),
                  let right = harness.paneFrame(.secondary) else { return false }
            return left.minX < right.minX
        }

        // A click in the second pane makes its document the command target, without moving focus.
        if let secondaryMarker = harness.paneMarker(.secondary) {
            secondaryMarker.onActivate?()
            require(harness.session.commandState === second,
                    "a click in the second pane routes the reading commands to it")
        } else {
            fail("the second pane's activation marker exists")
        }
        harness.session.activateSplitPane(.primary)
        require(harness.session.commandState === harness.state,
                "activating the primary pane routes commands back")

        // Focus Mode and the split coexist: the mode is per document state, so entering it in
        // the primary pane must leave the second document, the split state and both canvases
        // intact, and leaving it must restore the split's normal chrome.
        harness.session.activateSplitPane(.primary)
        harness.state.toggleFocusReadingMode()
        try await harness.waitForLayout("Focus Mode leaves the split and the second document intact") {
            harness.state.focusReadingMode
                && harness.session.split != nil
                && split.secondaryState?.document != nil
                && harness.paneFrame(.primary) != nil
                && harness.paneFrame(.secondary) != nil
        }
        try await harness.waitForLayout("Focus Mode hides the shared document header") {
            harness.allViews(ReaderChromeMarkerView.self).allSatisfy {
                $0.kind != .tabStrip && $0.kind != .toolbar
            }
        }
        harness.state.exitFocusReadingMode()
        try await harness.waitForLayout("leaving Focus Mode restores the split's normal chrome") {
            !harness.state.focusReadingMode && harness.session.split != nil
                && harness.allViews(ReaderChromeMarkerView.self).contains { $0.kind == .tabStrip }
        }

        // Closing the split restores the single pane and the pre-split window range.
        harness.session.closeSplit()
        try await harness.waitForLayout("closing the split restores the primary window width") {
            abs(harness.windowContentWidth - primaryWidthBefore) < 0.5
        }
        require(harness.session.split == nil, "the split state is gone after closing")
        require(harness.state.zoomPercent == initialZoom, "closing restores the original document zoom")
        require(harness.session.commandState === harness.state,
                "closing the split returns command routing to the primary document")
        try await harness.waitForLayout("no second-pane view remains after closing") {
            harness.paneMarker(.secondary) == nil && harness.paneMarker(.lyra) == nil
        }
        try await harness.waitForLayout("closing the split restores the single-window minimum") {
            abs(harness.window.contentMinSize.width - 900) < 0.5
        }
        try await harness.waitForLayout("the primary canvas is unchanged after closing the split") {
            abs(harness.state.canvasViewportWidthPt - canvasWidthBefore) < 1
        }
    }

    // MARK: - Lyra pane

    @MainActor
    private static func splitLyraChecks(primary: URL, settings: AISettingsStore) async throws {
        let harness = SplitReadingHarness(engine: try RustEngine(), settings: settings)
        defer { harness.teardown() }
        try await harness.mount()
        try await harness.openPrimary(primary)
        harness.session.splitScreenFrameOverride = CGRect(x: 0, y: 79, width: 1920, height: 976)
        harness.setWindowContent(width: 1000, height: 700)
        try await harness.waitForLayout("the Lyra harness window is 1000 pt wide") {
            abs(harness.windowContentWidth - 1000) < 0.5
        }

        // The reader had the assistant drawer open before splitting.
        harness.state.rightPanelVisible = true
        try await harness.waitForLayout("the assistant drawer opens before the split") {
            harness.sidePanelWidth > 1
        }
        let windowWidthBefore = harness.windowContentWidth
        let drawerCanvasWidth = try await harness.stablePrimaryCanvasWidth()

        let model = harness.model
        model.selectedTab = .chat
        model.question = "kept selection question"
        model.chatQuestion = "kept chat draft"
        model.targetLanguage = "French"

        require(harness.session.splitWithLyra(), "Split with Lyra opens the full-height pane")
        guard let split = harness.session.split, split.mode == .lyra else {
            fail("the session reports a Lyra split")
        }
        require(split.secondaryState == nil,
                "the Lyra split does not create a second document engine")
        let plan = split.plan
        require(plan.primaryWidth == windowWidthBefore,
                "the Lyra split keeps the primary window width")
        require(plan.secondaryWidth >= 480 && plan.secondaryWidth <= 640,
                "the Lyra pane is a 480...640 pt reading column "
                    + "(measured \(plan.secondaryWidth))")

        try await harness.waitForLayout("the window grows by the Lyra pane") {
            abs(harness.windowContentWidth - plan.totalContentWidth) < 0.5
                && abs((harness.paneFrame(.lyra)?.width ?? 0) - plan.secondaryWidth) < 0.5
                && abs((harness.paneFrame(.primary)?.width ?? 0) - windowWidthBefore) < 0.5
        }
        require(harness.state.rightPanelVisible,
                "the primary assistant drawer's visibility state is preserved")
        require(harness.sidePanelWidth < 0.5,
                "the narrow assistant drawer is not also drawn beside the full-height pane")
        try await harness.waitForLayout("the document keeps or grows its drawer-open canvas width") {
            harness.state.canvasViewportWidthPt >= drawerCanvasWidth - 1
        }

        // The pane's content is the existing assistant, and it follows the existing workspace
        // model through chat, summary, translation and reading notes.
        guard let lyraFrame = harness.paneFrame(.lyra) else {
            fail("the Lyra pane marker has a frame")
        }
        require(harness.workspaceMarker(inside: lyraFrame) != nil,
                "the Lyra pane hosts the assistant's workspace content")
        for tab in AIAssistantTab.allCases {
            model.selectedTab = tab
            try await harness.waitForLayout("the Lyra pane shows the \(tab.rawValue) workspace") {
                harness.workspaceMarker(inside: lyraFrame)?.workspace == tab.rawValue
            }
        }
        try await splitHistoryChecks(harness)
        require(model.question == "kept selection question",
                "the primary AI selection question survives opening the pane")
        require(model.chatQuestion == "kept chat draft",
                "the primary chat draft survives opening the pane")
        require(model.targetLanguage == "French",
                "the primary target language survives opening the pane")

        harness.session.closeSplit()
        try await harness.waitForLayout("the drawer returns when the Lyra split closes") {
            harness.sidePanelWidth > 1
        }
        try await harness.waitForLayout("the window returns to its single-pane width") {
            abs(harness.windowContentWidth - windowWidthBefore) < 0.5
        }
        require(harness.session.split == nil, "the Lyra split state is gone")
        require(model.question == "kept selection question"
                    && model.chatQuestion == "kept chat draft"
                    && model.targetLanguage == "French",
                "closing the Lyra split does not discard the primary AI state")
        try await harness.waitForLayout("the primary canvas returns to its drawer-open width") {
            abs(harness.state.canvasViewportWidthPt - drawerCanvasWidth) < 1
        }
    }

    @MainActor
    private static func splitHistoryChecks(_ harness: SplitReadingHarness) async throws {
        NSApp.activate(ignoringOtherApps: true)
        harness.window.makeKeyAndOrderFront(nil)
        let model = harness.model
        let reading = model.readingWorkspace
        func control(_ id: String) -> AITranslationControlMarker? {
            guard let pane = harness.paneFrame(.lyra) else { return nil }
            return harness.views(AITranslationControlMarker.self, inside: pane).first { $0.id == id }
        }
        func click(_ id: String) {
            guard let marker = control(id) else { fail("missing split control: \(id)") }
            let frame = marker.convert(marker.bounds, to: nil)
            for type in [NSEvent.EventType.leftMouseDown, .leftMouseUp] {
                harness.window.sendEvent(NSEvent.mouseEvent(with: type, location: CGPoint(x: frame.midX, y: frame.midY),
                    modifierFlags: [], timestamp: ProcessInfo.processInfo.systemUptime,
                    windowNumber: harness.window.windowNumber, context: nil, eventNumber: 1,
                    clickCount: 1, pressure: type == .leftMouseUp ? 0 : 1)!)
            }
        }

        model.selectedTab = .chat
        try await harness.waitForLayout("narrow chat starts with its sidebar hidden") {
            control("sidebar-toggle") != nil && control("history-list") == nil && reading.store.isAvailable
        }
        require(harness.allViews(AIDocumentChatComposerMarkerView.self).count == 1,
                "only the split assistant has a mounted composer")
        let original = reading.sessionID
        reading.chat.chatQuestion = "First draft"
        reading.newSession(pageCount: 1)
        reading.chat.chatQuestion = "Second draft"
        click("sidebar-toggle")
        try await harness.waitForLayout("the chat overlay lists previous conversations") {
            control(original) != nil
        }
        try await Task.sleep(for: .milliseconds(220))
        click(original)
        try await harness.waitForLayout("selecting a draft restores it and dismisses the overlay") {
            reading.sessionID == original && reading.chat.chatQuestion == "First draft" && control("history-list") == nil
        }
        harness.session.resizeSplit(primaryWidth: 850, windowWidth: harness.windowContentWidth)
        try await harness.waitForLayout("a wide chat has a pinned conversation list beside the editor") {
            guard let list = control("history-list"),
                  let editor = harness.allViews(AIDocumentChatComposerMarkerView.self).first(where: { $0.bounds.width > 1 })
            else { return false }
            return list.convert(list.bounds, to: nil).maxX <= editor.convert(editor.bounds, to: nil).minX + 1
        }
        click("sidebar-toggle")
        try await harness.waitForLayout("the pinned list can collapse without losing the draft") {
            control("history-list") == nil && reading.chat.chatQuestion == "First draft"
        }
        model.selectedTab = .summary
        try await harness.waitForLayout("the summary workspace has a separate sidebar") {
            control("summary-detail") != nil && control("sidebar-toggle") != nil
        }
        click("sidebar-toggle")
        try await harness.waitForLayout("the summary list opens alongside its current task") {
            control("history-list") != nil && control("summary-detail") != nil
        }
        model.selectedTab = .translation
        try await harness.waitForLayout("translations stay inline without a session sidebar") {
            control("generate") != nil && control("sidebar-toggle") == nil && control("history-list") == nil
        }
    }

    // MARK: - Screen clamp and refusal

    @MainActor
    private static func splitClampChecks(primary: URL, secondary: URL,
                                         settings: AISettingsStore) async throws {
        let harness = SplitReadingHarness(engine: try RustEngine(), settings: settings)
        defer { harness.teardown() }
        try await harness.mount()
        try await harness.openPrimary(primary)

        harness.session.splitScreenFrameOverride = CGRect(x: 0, y: 79, width: 1440, height: 976)
        harness.setWindowContent(width: 990, height: 700)
        try await harness.waitForLayout("the clamp harness is 990 pt wide") {
            abs(harness.windowContentWidth - 990) < 0.5
        }
        _ = try await harness.stablePrimaryCanvasWidth()
        require(harness.session.splitWithDocument(secondary),
                "a 1440 pt screen can still hold a 990 pt primary plus a usable pane")
        guard let split = harness.session.split else {
            fail("the clamped split has a state")
        }
        let plan = split.plan
        require(plan.wasClamped, "the narrow screen reports that the split was clamped")
        require(harness.session.splitNotice != nil,
                "the clamp is reported in a sentence, not silently applied")
        require(plan.primaryWidth == 720 && plan.secondaryWidth == 719,
                "screen clamping preserves equal reading widths")
        try await harness.waitForLayout("the clamped window fills, but does not exceed, the screen") {
            abs(harness.windowContentWidth - 1440) < 0.5
                && abs((harness.paneFrame(.primary)?.width ?? 0) - 720) < 0.5
                && abs((harness.paneFrame(.secondary)?.width ?? 0) - 719) < 0.5
        }
        require(harness.window.frame.minX >= -0.5 && harness.window.frame.maxX <= 1440.5,
                "the clamped window stays on the modelled 1440 pt screen")
        harness.session.closeSplit()
        try await harness.waitForLayout("the window returns to 990 pt after the clamp is closed") {
            abs(harness.windowContentWidth - 990) < 0.5
        }
        require(harness.session.splitNotice == nil, "the clamp notice clears with the split")

        // A screen that cannot fit a minimum second pane refuses instead of opening a sliver.
        harness.session.splitScreenFrameOverride = CGRect(x: 0, y: 79, width: 800, height: 976)
        harness.setWindowContent(width: 900, height: 700)
        try await harness.waitForLayout("the refusal harness is 900 pt wide") {
            abs(harness.windowContentWidth - 900) < 0.5
        }
        let canvasBeforeRefusal = try await harness.stablePrimaryCanvasWidth()
        require(!harness.session.splitWithDocument(secondary),
                "an 800 pt screen refuses a split with no room for the second pane")
        require(harness.session.split == nil, "the refused split leaves no split state")
        require(harness.state.lastError?.localizedCaseInsensitiveContains("room") == true,
                "the refusal names the screen room, not a silent failure")
        require(abs(harness.windowContentWidth - 900) < 0.5,
                "the refused split leaves the window width alone")
        require(abs(harness.state.canvasViewportWidthPt - canvasBeforeRefusal) < 1,
                "the refused split leaves the primary canvas width alone")
        harness.state.lastError = nil

        // Full screen has no spare width to grow into; refusing is coherent instead of failing
        // in an unreachable frame.
        harness.session.splitFullScreenOverride = true
        require(!harness.session.splitWithLyra(),
                "a split is refused in full screen rather than trying to widen the screen")
        require(harness.state.lastError?.localizedCaseInsensitiveContains("full screen") == true,
                "the full-screen refusal says what to do")
        harness.session.splitFullScreenOverride = nil
        harness.state.lastError = nil
    }

    // MARK: - Open-path failures and cancelling

    @MainActor
    private static func splitFailureChecks(primary: URL, secondary: URL, invalid: URL,
                                           settings: AISettingsStore) async throws {
        let harness = SplitReadingHarness(engine: try RustEngine(), settings: settings)
        defer { harness.teardown() }
        try await harness.mount()
        try await harness.openPrimary(primary)
        harness.session.splitScreenFrameOverride = CGRect(x: 0, y: 79, width: 1920, height: 976)

        // The chooser ends at the same policy every open uses: a refused file leaves the primary
        // window untouched and reports the policy's own message.
        guard let refusal = FileOpenPolicy.refusal(for: invalid) else {
            fail("the non-PDF fixture is refused by the ordinary open policy")
        }
        require(!harness.session.splitWithDocument(invalid),
                "a non-PDF is refused by Split with Document")
        require(harness.session.split == nil, "the refused file opens no second pane")
        require(harness.state.lastError == refusal.message(for: invalid),
                "the refusal is the same sentence the open path shows")
        harness.state.lastError = nil

        require(harness.session.splitWithDocument(secondary),
                "a valid second document opens after the refused one")
        guard let split = harness.session.split else { fail("the valid split has a state") }
        require(!harness.session.splitWithLyra(),
                "a second split is refused while one is open")
        require(harness.session.split?.plan == split.plan,
                "the refused second split leaves the open split unchanged")
        require(harness.state.lastError?.localizedCaseInsensitiveContains("already open") == true,
                "the already-open refusal is explicit")
        harness.state.lastError = nil
        harness.session.closeSplit()
        require(harness.session.split == nil, "the valid split closes")
    }

    // MARK: - Window close owns both panes

    @MainActor
    private static func splitWindowCloseChecks(primary: URL, secondary: URL,
                                               settings: AISettingsStore) async throws {
        let harness = SplitReadingHarness(engine: try RustEngine(), settings: settings)
        defer { harness.teardown() }
        try await harness.mount()
        try await harness.openPrimary(primary)
        harness.session.splitScreenFrameOverride = CGRect(x: 0, y: 79, width: 1920, height: 976)
        require(harness.session.splitWithDocument(secondary), "the close-path split opens")
        require(harness.session.windowCloseStates.count == 2,
                "closing the window asks both panes about their drafts")

        // The red close path (windowShouldClose → willClose) must release the split too.
        harness.window.performClose(nil)
        try await ReaderChecks.eventually("closing the window unregisters the session", {
            harness.session.window == nil
        })
        require(harness.session.split == nil,
                "closing the window releases the split state")
        require(harness.session.windowCloseStates.count == 1,
                "the closed window has only its primary state left")
        require(harness.registry.sessions.isEmpty,
                "the closed window leaves the registry")
        // A late close command is a no-op, not a crash or a resurrection.
        harness.session.closeSplit()
        require(harness.session.split == nil, "closeSplit after the window closed is a no-op")
    }
}
