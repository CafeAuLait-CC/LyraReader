import AppKit
@testable import LyraReaderKit
import SwiftUI

/// Hosted AppKit measurements of the shared header and independently rendered panes.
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
        try await splitTabCloseChecks(primary: primary, secondary: secondary, settings: settings)
        try await splitLyraChecks(primary: primary, settings: settings)
        try await splitResizeChecks(primary: primary, secondary: secondary, settings: settings)
        try await splitFailureChecks(primary: primary, secondary: secondary, invalid: invalid,
                                     settings: settings)
        try await splitWindowCloseChecks(primary: primary, secondary: secondary, settings: settings)
        print("Split-reading checks passed")
    }

    @MainActor
    private static func splitGeometryChecks() {
        for width: CGFloat in [900, 991, 1200, 1440, 2560] {
            for mode in ReaderSplitMode.allCases {
                guard let plan = ReaderSplitGeometry.plan(mode: mode, windowWidth: width) else {
                    fail("a regular reader window can split")
                }
                require(plan.totalContentWidth == width, "both panes and divider fit the existing window")
                if mode == .document {
                    require(abs(plan.primaryWidth - plan.secondaryWidth) <= 1, "document widths match")
                } else {
                    require((360...640).contains(plan.secondaryWidth) && plan.primaryWidth > plan.secondaryWidth,
                            "Lyra keeps a readable width and leaves the larger side to the PDF")
                }
                require(plan.primaryWidth(in: width, fraction: 0) == 360 &&
                        plan.primaryWidth(in: width, fraction: 1) == width - 361,
                        "both edges retain their minimum width")
            }
        }
        require(ReaderSplitGeometry.plan(mode: .document, windowWidth: 0) == nil,
                "an unmeasured window cannot split")
    }

    // MARK: - Document split

    @MainActor
    private static func splitDocumentChecks(primary: URL, secondary: URL,
                                            settings: AISettingsStore) async throws {
        let harness = SplitReadingHarness(engine: try RustEngine(), settings: settings)
        defer { harness.teardown() }
        try await harness.mount()
        try await harness.openPrimary(primary)
        _ = try await harness.stablePrimaryCanvasWidth()
        harness.state.zoomActual()
        let paper = harness.state.document!.firstPageSize.width * harness.state.zoomFactor
        let paperColumn = ceil(paper + 2 * AppState.zoomPresetInsetPt)
        let original = max(900, paperColumn + ReaderChrome.sidebarTotalWidthPt)
        // Keep the single-page fixture scrollable after fitting the narrower column.
        harness.setWindowContent(width: original, height: 650)
        let canvasWidthBefore = try await harness.stablePrimaryCanvasWidth()
        let primaryWidthBefore = harness.windowContentWidth
        // At 38 logical dpi a 100% A4 page is only 314 pt wide. Exercise
        // shrinking on that display too, without changing the screen calibration.
        let oversizedZoom = Int(ceil(100 * primaryWidthBefore * 0.65 / paper))
        harness.state.zoomToPreset(max(100, oversizedZoom))
        require(harness.state.document!.firstPageSize.width * harness.state.zoomFactor > primaryWidthBefore / 2,
                "the fixture starts wider than one split column")
        let initialZoom = harness.state.zoomPercent
        let originalFrame = harness.window.frame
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

        for size in [16, 64] {
            harness.registry.applyCacheBudgetSetting(environment: ["LYRA_READER_CACHE_BUDGET_MB": String(size)])
            require(harness.session.windowCloseStates.allSatisfy { $0.tileCacheBudgetBytes == size * 1024 * 1024 },
                    "both document panes adopt a live cache change to \(size) MiB")
        }
        harness.registry.applyCacheBudgetSetting()
        let plan = split.plan
        require(plan.totalContentWidth == primaryWidthBefore && abs(plan.primaryWidth - plan.secondaryWidth) <= 1,
                "the opening window width is divided equally between documents")
        try await harness.waitForLayout("the split fits within the existing frame") {
            abs(harness.windowContentWidth - plan.totalContentWidth) < 0.5
                && abs((harness.paneFrame(.primary)?.width ?? 0) - plan.primaryWidth) < 0.5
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
        require(harness.window.frame == originalFrame, "entering split leaves the entire window frame alone")
        try await harness.waitForLayout("the PDF fits its narrower column") {
            harness.state.zoomPercent < initialZoom &&
                harness.state.document!.firstPageSize.width * harness.state.zoomFactor <= plan.primaryWidth
        }
        let splitCanvas = try await harness.stablePrimaryCanvasWidth()
        require(abs(splitCanvas - plan.primaryWidth) < 1, "the scroll overlay takes no column width")
        require(!harness.state.sidebarVisible && split.secondaryState?.sidebarVisible == false,
                "both panes begin with their outlines closed")
        guard let rule = harness.allViews(ReaderSplitDividerMarkerView.self).first else { fail("missing divider") }
        harness.window.makeKeyAndOrderFront(nil)
        let line = rule.convert(rule.bounds, to: nil)
        guard let handle = harness.host.hitTest(CGPoint(x: line.midX + 3, y: line.midY)) else {
            fail("the transparent divider region accepts hits")
        }
        let dragTarget = max(370, plan.primaryWidth - 90)
        let thumbEdge = CGPoint(x: line.minX - 3, y: line.midY)
        require(harness.host.hitTest(thumbEdge) !== handle, "the divider leaves the scroll thumb draggable")
        let thumbPoint = CGPoint(x: line.minX - 6, y: line.maxY - 20)
        guard let lane = harness.host.hitTest(thumbPoint) else { fail("missing overlay scroll thumb") }
        let initialFraction = harness.session.splitFraction
        let otherOffset = split.secondaryState?.scrollYPt
        for type in [NSEvent.EventType.leftMouseDown, .leftMouseDragged, .leftMouseUp] {
            let point = type == .leftMouseDown ? thumbPoint : CGPoint(x: line.maxX + 5, y: thumbPoint.y - 80)
            let event = NSEvent.mouseEvent(with: type, location: point, modifierFlags: [],
                timestamp: ProcessInfo.processInfo.systemUptime, windowNumber: harness.window.windowNumber,
                context: nil, eventNumber: 1, clickCount: 1, pressure: type == .leftMouseUp ? 0 : 1)!
            if type == .leftMouseDown { lane.mouseDown(with: event) }
            else if type == .leftMouseDragged { lane.mouseDragged(with: event) }
            else { lane.mouseUp(with: event) }
        }
        require(harness.state.scrollYPt > 0 && !harness.state.isDraggingScrollIndicator &&
                otherOffset == split.secondaryState?.scrollYPt && harness.session.splitFraction == initialFraction,
                "dragging the overlay thumb across the divider scrolls only the first pane")
        harness.state.scroll(toFraction: 0)
        for type in [NSEvent.EventType.leftMouseDown, .leftMouseDragged, .leftMouseUp] {
            let point = CGPoint(x: type == .leftMouseDown ? line.midX + 3 : dragTarget + 3.5, y: line.midY)
            let event = NSEvent.mouseEvent(with: type, location: point,
                modifierFlags: [], timestamp: ProcessInfo.processInfo.systemUptime,
                windowNumber: harness.window.windowNumber, context: nil, eventNumber: 1,
                clickCount: 1, pressure: type == .leftMouseUp ? 0 : 1)!
            if type == .leftMouseDown { handle.mouseDown(with: event) }
            else if type == .leftMouseDragged { handle.mouseDragged(with: event) }
            else { handle.mouseUp(with: event) }
        }
        try await harness.waitForLayout("the divider moves without resizing the window") {
            abs((harness.paneFrame(.primary)?.width ?? 0) - dragTarget) < 0.5 &&
                abs(harness.windowContentWidth - plan.totalContentWidth) < 0.5
        }
        harness.session.resetSplitRatio()
        try await harness.waitForLayout("reset restores equal widths") {
            abs((harness.paneFrame(.primary)?.width ?? 0) - plan.primaryWidth) < 0.5
        }

        guard let primaryPane = harness.paneFrame(.primary),
              let secondaryPane = harness.paneFrame(.secondary) else {
            fail("both document pane markers have frames")
        }
        _ = try await harness.stablePrimaryCanvasWidth()

        for pane in [primaryPane, secondaryPane] {
            let lanes = harness.views(ReaderChromeMarkerView.self, inside: pane).filter { $0.kind == .scrollIndicatorLane }
            guard lanes.count == 1, let lane = lanes.first else { fail("one scroll indicator per document") }
            let frame = lane.convert(lane.bounds, to: nil)
            require(abs(frame.maxX - pane.maxX) < 1 && abs(frame.width - ReaderChrome.scrollIndicatorLaneWidthPt) < 1,
                    "each scroll indicator follows its own trailing edge")
        }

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

        for width: CGFloat in [900, 1050, 1440, plan.totalContentWidth] {
            let frames = ReaderToolbarProbe.toolbarFrames(state: harness.state, width: width, centersInWindow: true)
            guard let tools = frames["toolbar.categories"], let zoom = frames["toolbar.zoomDivider"],
                  let search = frames["toolbar.search"] else { fail("missing split toolbar measurements") }
            require(abs(tools.midX - width / 2) <= 0.5 && tools.minX > zoom.maxX && tools.maxX < search.minX,
                    "shared tools center in the \(width) pt window without overlapping zoom or search")
        }

        try await checkLinkedTools(harness, rule: rule)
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
        require(abs((harness.paneFrame(.primary)?.width ?? 0) - plan.primaryWidth) < 0.5,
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
        require(harness.state.tabs.map(\.url) == [primary, secondary] &&
                harness.state.tabs[1].id == second.activeTabID && harness.state.activeTabIndex == 0,
                "unsplitting keeps both original tabs in order with the focused PDF selected")
        let movedID = harness.state.tabs[1].id
        harness.state.selectTab(1)
        require(harness.state.document?.url == secondary && harness.state.currentPage == second.currentPage,
                "the second document remains selectable at its reading position")

        require(harness.session.moveToNewSplit(tabID: movedID), "move a tab into a new split")
        require(harness.state.tabs.count == 1 && harness.state.document?.url == primary
                && harness.session.commandState.activeTabID == movedID
                && harness.session.commandState.document?.url == secondary,
                "the split receives the original tab and takes command focus without duplicating it")
        guard let partner = harness.session.split?.secondaryState else { fail("missing moved document") }
        try await harness.waitForLayout("the linked tabs are ready to receive a click") {
            harness.allViews(TabDragInputView.self).count == 2
        }
        require(partner.addInkAnnotation(page: 0, points: [CGPoint(x: 42, y: 42), CGPoint(x: 82, y: 77)]),
                "the second document has a pending ink stroke")
        let mark = partner.annotations.last?.id
        try await chooseSplitCommand(harness, row: 0)
        try await harness.waitForLayout("the link menu swaps the two panes") {
            harness.session.splitPanesSwapped
        }
        try await chooseSplitCommand(harness, row: 1)
        try await harness.waitForLayout("Unsplit keeps both PDFs without a save or discard prompt") {
            harness.session.split == nil && harness.state.tabs.count == 2
        }
        require(harness.state.tabs.map(\.url) == [secondary, primary] &&
                harness.state.activeTabID == movedID && harness.state.tabHasUnsavedChanges(0) &&
                harness.state.annotations.last?.id == mark,
                "the swapped order, focused tab, and unsaved stroke survive unsplitting")
        harness.state.selectTab(1)
        require(harness.state.document?.url == primary && !harness.state.tabHasUnsavedChanges(1),
                "the other PDF remains independent")
        harness.state.selectTab(0)
        require(harness.state.annotations.last?.id == mark, "the merged tab still owns its annotation")
        harness.state.undo()
        require(!harness.state.annotations.contains { $0.id == mark }, "undo still works in the merged tab")
    }

    @MainActor
    private static func splitTabCloseChecks(primary: URL, secondary: URL,
                                            settings: AISettingsStore) async throws {
        let harness = SplitReadingHarness(engine: try RustEngine(), settings: settings)
        defer { harness.teardown() }
        try await harness.mount()
        try await harness.openPrimary(primary)
        harness.state.sidebarVisible = false
        let fullWidth = try await harness.stablePrimaryCanvasWidth()
        let frame = harness.window.frame
        let original = harness.state.activeTabID

        func clickClose(_ owner: AppState) async throws {
            harness.window.makeKeyAndOrderFront(nil)
            try await harness.waitForLayout("the linked tabs are mounted") {
                harness.allViews(TabDragInputView.self).contains { $0.tabID == owner.activeTabID && $0.bounds.width > 0 }
                    && harness.paneMarker(.secondary) != nil
            }
            guard let input = harness.allViews(TabDragInputView.self).first(where: { $0.tabID == owner.activeTabID })
                else { fail("missing linked tab") }
            let x = input.bounds.width - input.closeInset - TabRowLayout.closeButtonTrailingInset
                - TabRowLayout.closeButtonWidth / 2
            clickSplitControl(harness.window, input.convert(CGPoint(x: x, y: input.bounds.midY), to: nil))
            try await harness.waitForLayout("closing a paired tab restores a single full-width reader") {
                !harness.session.isSplit && harness.paneMarker(.secondary) == nil &&
                    abs(harness.state.canvasViewportWidthPt - fullWidth) < 1 && harness.window.frame == frame
            }
        }

        require(harness.session.splitWithDocument(secondary), "open a pair for closing the second tab")
        guard let second = harness.session.split?.secondaryState else { fail("missing second PDF") }
        try await clickClose(second)
        require(harness.state.tabs.count == 1 && harness.state.activeTabID == original &&
                harness.state.document?.url == primary, "closing the second tab keeps the first PDF")

        let extra = primary.deletingLastPathComponent().appendingPathComponent("close-pair.pdf")
        try FileManager.default.copyItem(at: primary, to: extra)
        require(harness.state.newTab(url: extra) && harness.session.splitWithDocument(secondary),
                "open a pair with another tab in the background")
        guard let partner = harness.session.split?.secondaryState else { fail("missing partner") }
        let survivor = partner.activeTabID
        require(partner.addInkAnnotation(page: 0, points: [CGPoint(x: 42, y: 42), CGPoint(x: 82, y: 77)]),
                "mark the surviving PDF")
        let mark = partner.annotations.last?.id
        try await clickClose(harness.state)
        require(harness.state.tabs.map(\.url) == [secondary, primary] &&
                harness.state.activeTabID == survivor && harness.state.document?.url == secondary &&
                harness.state.annotations.last?.id == mark && harness.state.hasUnsavedDocumentChanges,
                "the partner, including its draft, wins over the background tab")
        require(harness.session.moveToNewSplit(tabID: original!), "pair again to check confirmation")
        harness.session.swapSplitPanes()
        harness.session.activateSplitPane(.primary)
        harness.session.closeCurrentTabOrWindow()
        require(harness.state.contentCloseRequested && harness.session.isSplit, "ask before closing a dirty tab")
        harness.state.cancelContentClose()
        require(harness.session.isSplit && harness.state.annotations.last?.id == mark, "cancel preserves the pair")
        harness.session.closeCurrentTabOrWindow()
        harness.state.discardContentAndClose()
        require(!harness.session.isSplit && harness.state.activeTabID == original &&
                harness.state.tabs.count == 1, "confirmed close after swapping keeps the other document")
    }

    @MainActor
    private static func clickSplitControl(_ window: NSWindow, _ point: CGPoint) {
        for type in [NSEvent.EventType.leftMouseDown, .leftMouseUp] {
            window.sendEvent(NSEvent.mouseEvent(with: type, location: point, modifierFlags: [],
                timestamp: ProcessInfo.processInfo.systemUptime, windowNumber: window.windowNumber,
                context: nil, eventNumber: 1, clickCount: 1, pressure: type == .leftMouseUp ? 0 : 1)!)
        }
    }

    @MainActor
    private static func chooseSplitCommand(_ harness: SplitReadingHarness, row: Int) async throws {
        harness.window.makeKeyAndOrderFront(nil)
        harness.layout()
        let frames = harness.allViews(TabDragInputView.self).map { $0.convert($0.bounds, to: nil) }
            .sorted { $0.minX < $1.minX }
        guard frames.count == 2 else { fail("expected a linked pair") }
        clickSplitControl(harness.window, CGPoint(x: (frames[0].maxX + frames[1].minX) / 2, y: frames[0].midY))
        func menu() -> NSWindow? {
            harness.window.childWindows?.first { $0.accessibilityLabel() == "Toolbar commands" }
        }
        try await harness.waitForLayout("the tab link opens the Lyra split menu") { menu() != nil }
        guard let panel = menu() else { fail("missing split menu") }
        panel.contentView?.layoutSubtreeIfNeeded()
        clickSplitControl(panel, CGPoint(x: 45, y: panel.frame.height - 20 - CGFloat(row) * 32))
    }

    @MainActor
    private static func checkLinkedTools(_ harness: SplitReadingHarness, rule: NSView) async throws {
        let left = harness.state
        guard let right = harness.session.split?.secondaryState else { fail("missing partner") }
        func tabs() -> [TabDragInputView] {
            harness.allViews(TabDragInputView.self).sorted {
                $0.convert($0.bounds, to: nil).minX < $1.convert($1.bounds, to: nil).minX
            }
        }
        let inputs = tabs()
        require(inputs.count == 2 && inputs[0].state === left && inputs[1].state === right,
                "both displayed documents lead one shared strip")
        let a = inputs[0].convert(inputs[0].bounds, to: nil)
        let b = inputs[1].convert(inputs[1].bounds, to: nil)
        require(abs(b.minX - a.maxX - TabRowLayout.tabSpacing) < 1 && a.minY == b.minY,
                "linked tabs touch the same gap regardless of divider position")
        left.toggleAnnotationTools()
        left.toggleAnnotationTool(.pen)
        left.annotationColor = AppState.annotationPalette[1].color
        try await harness.waitForLayout("one full-width tools row sits above the divider and arms both PDFs") {
            let slots = harness.allViews(ReaderChromeMarkerView.self).filter { $0.kind == .secondaryRowSlot }
            guard slots.count == 1, let slot = slots.first else { return false }
            let frame = slot.convert(slot.bounds, to: nil)
            let divider = rule.convert(rule.bounds, to: nil)
            return abs(frame.minY - divider.maxY) < 1 && abs(frame.width - harness.windowContentWidth) < 1 &&
                abs(frame.height - ReaderChrome.secondaryToolbarHeightPt) < 1 &&
                right.annotationToolsVisible && right.annotationTool == .pen && right.annotationColor == left.annotationColor
        }
        harness.session.activateSplitPane(.secondary)
        require(harness.session.commandState === right && right.annotationTool == .pen, "the shared pen survives focus changes")
        right.toggleAnnotationTool(.highlight)
        try await harness.waitForLayout("tool changes propagate in either direction") {
            left.annotationTool == .highlight
        }
        right.toggleFillAndSign()
        right.selectFillSignTool(.date)
        try await harness.waitForLayout("Fill & Sign replaces Annotate on both sides") {
            left.openSecondaryRows == [.fillAndSign] && left.armedFillSignTool == .date && left.hasPendingFillSignPlacement
        }
        try await harness.waitForLayout("a single shared inspector stays against the window edge") {
            let slots = harness.allViews(ReaderChromeMarkerView.self).filter { $0.kind == .fillSignInspectorSlot }
            guard slots.count == 1, let slot = slots.first else { return false }
            let frame = slot.convert(slot.bounds, to: nil)
            return abs(frame.maxX - harness.windowContentWidth) < 1 && frame.width > 200
        }
        right.toggleExport()
        try await harness.waitForLayout("Export clears pending tools in both documents") {
            left.exportVisible && !left.hasPendingFillSignPlacement && left.armedFillSignTool == nil
        }
        right.toggleExport()
        try await harness.waitForLayout("closing the row frees the shared slot") {
            left.openSecondaryRows.isEmpty && harness.allViews(ReaderChromeMarkerView.self)
                .filter { $0.kind == .secondaryRowSlot }.allSatisfy { $0.bounds.height < 1 }
        }
        harness.session.activateSplitPane(.primary)
    }

    // MARK: - Lyra pane

    @MainActor
    private static func splitLyraChecks(primary: URL, settings: AISettingsStore) async throws {
        let harness = SplitReadingHarness(engine: try RustEngine(), settings: settings)
        defer { harness.teardown() }
        try await harness.mount()
        try await harness.openPrimary(primary)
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
        require(plan.totalContentWidth == windowWidthBefore && plan.secondaryWidth == 360,
                "the Lyra pane uses part of the existing 1000 pt window")
        try await harness.waitForLayout("the window keeps its size with Lyra open") {
            abs(harness.windowContentWidth - plan.totalContentWidth) < 0.5
                && abs((harness.paneFrame(.lyra)?.width ?? 0) - plan.secondaryWidth) < 0.5
                && abs((harness.paneFrame(.primary)?.width ?? 0) - plan.primaryWidth) < 0.5
        }
        require(harness.state.rightPanelVisible,
                "the primary assistant drawer's visibility state is preserved")
        try await harness.waitForLayout("the narrow assistant drawer is not also drawn beside the full-height pane") {
            harness.sidePanelWidth < 0.5
        }
        try await harness.waitForLayout("the PDF fills its remaining width beside Lyra") {
            abs(harness.state.canvasViewportWidthPt - plan.primaryWidth) < 1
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
        try await harness.waitForLayout("the manual resize from the chat test persists after closing") {
            abs(harness.windowContentWidth - 1501) < 0.5
        }
        require(harness.session.split == nil, "the Lyra split state is gone")
        require(model.question == "kept selection question"
                    && model.chatQuestion == "kept chat draft"
                    && model.targetLanguage == "French",
                "closing the Lyra split does not discard the primary AI state")
        harness.setWindowContent(width: windowWidthBefore, height: 700)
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
        harness.setWindowContent(width: 1501, height: 700)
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

    // MARK: - Manual window resizing

    @MainActor
    private static func splitResizeChecks(primary: URL, secondary: URL,
                                         settings: AISettingsStore) async throws {
        let harness = SplitReadingHarness(engine: try RustEngine(), settings: settings)
        defer { harness.teardown() }
        try await harness.mount()
        try await harness.openPrimary(primary)

        let before = harness.window.frame
        require(harness.session.splitWithDocument(secondary), "a minimum-width window still splits")
        try await harness.waitForLayout("the minimum-width split fits") {
            harness.paneMarker(.secondary) != nil && harness.window.frame == before
        }
        harness.setWindowContent(width: 1030, height: 680)
        try await harness.waitForLayout("a manual resize distributes space between both panes") {
            abs((harness.paneFrame(.primary)?.width ?? 0) - 515) < 1
        }
        let resized = harness.window.frame
        harness.session.closeSplit()
        try await harness.waitForLayout("closing preserves the manually resized frame") {
            harness.paneMarker(.secondary) == nil && harness.window.frame == resized
        }
    }

    // MARK: - Open-path failures and cancelling

    @MainActor
    private static func splitFailureChecks(primary: URL, secondary: URL, invalid: URL,
                                           settings: AISettingsStore) async throws {
        let harness = SplitReadingHarness(engine: try RustEngine(), settings: settings)
        defer { harness.teardown() }
        try await harness.mount()
        try await harness.openPrimary(primary)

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
        require(harness.session.splitWithDocument(secondary), "the close-path split opens")
        require(harness.session.windowCloseStates.count == 2,
                "closing the window asks both panes about their drafts")

        // Emptying one pane must not close the window containing the other document.
        guard let right = harness.session.split?.secondaryState else { fail("missing second pane") }
        let coordinator = TabDragCoordinator.shared
        harness.session.installTabDragActions()
        defer { coordinator.tearOff = nil; coordinator.closeEmptiedSource = nil }
        func destination() -> CGPoint {
            guard let input = harness.allViews(TabDragInputView.self).first(where: { $0.state === right })
            else { return .zero }
            return harness.window.convertPoint(toScreen: input.convert(CGPoint(x: 32, y: 22), to: nil))
        }
        try await eventually("the linked second tab accepts drops into its pane") {
            harness.layout()
            return coordinator.target(atScreenPoint: destination())?.state === right
        }
        coordinator.beginDrag()
        let outcome = coordinator.finishDrag(source: harness.state, sourceIndex: 0,
                                               localInsertionIndex: 0, screenPoint: destination())
        require(outcome == .moved && harness.state.tabs.isEmpty && right.tabs.count == 2 &&
                harness.window.isVisible && harness.session.commandState === right,
                "emptying the first pane keeps the window open and activates the receiving pane")

        // A third tab in the first pane must leave the two visible documents together,
        // even though the active document of the right pane is last in its local order.
        let extra = primary.deletingLastPathComponent().appendingPathComponent("extra.pdf")
        try FileManager.default.copyItem(at: primary, to: extra)
        require(harness.state.newTab(url: extra), "the empty side can reopen a document")
        func tabOrder() -> [UUID] {
            harness.allViews(TabDragInputView.self)
                .sorted { $0.convert($0.bounds, to: nil).minX < $1.convert($1.bounds, to: nil).minX }
                .compactMap(\.tabID)
        }
        let pair = [harness.state.tabs[0].id, right.tabs[0].id]
        let inactive = right.tabs[1].id
        try await harness.waitForLayout("additional tabs follow the linked pair") {
            tabOrder() == pair + [inactive]
        }
        harness.session.swapSplitPanes()
        try await harness.waitForLayout("swapping panes also swaps just the paired tabs") {
            tabOrder() == [pair[1], pair[0], inactive]
        }
        right.selectTab(1)
        try await harness.waitForLayout("switching the second document updates its linked tab") {
            tabOrder() == [inactive, pair[0], pair[1]]
        }
        right.closeTab(0)
        try await harness.waitForLayout("a background close preserves both linked documents") {
            tabOrder() == [inactive, pair[0]] && harness.state.activeTabID == pair[0]
        }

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
