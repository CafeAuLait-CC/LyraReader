import AppKit
@testable import LyraReaderKit

extension ReaderChecks {
    @MainActor static func readerKeyboardChecks(root: URL) async throws {
        try pagingChecks(root: root)
        let suite = "reader-keyboard-\(UUID())"
        let defaults = UserDefaults(suiteName: suite) ?? .standard
        defer { defaults.removePersistentDomain(forName: suite) }
        let settings = AISettingsStore(defaults: defaults, keyStore: InMemoryAPIKeyStore(key: nil))
        let h = SplitReadingHarness(engine: try RustEngine(), settings: settings)
        defer { h.teardown() }
        try await h.mount()
        try await h.openPrimary(root.appendingPathComponent("tests/fixtures/multipage.pdf"))
        let reader = h.state
        let window = h.window
        window.makeKeyAndOrderFront(nil)
        let escape = NSEvent.keyEvent(with: .keyDown, location: .zero, modifierFlags: [],
            timestamp: ProcessInfo.processInfo.systemUptime, windowNumber: window.windowNumber,
            context: nil, characters: "\u{1B}", charactersIgnoringModifiers: "\u{1B}",
            isARepeat: false, keyCode: 53)!
        let board = NSPasteboard.withUniqueName()
        defer { board.releaseGlobally() }
        func command(_ letter: String, code: UInt16) -> Bool {
            let event = NSEvent.keyEvent(with: .keyDown, location: .zero, modifierFlags: .command,
                timestamp: ProcessInfo.processInfo.systemUptime, windowNumber: window.windowNumber,
                context: nil, characters: letter, charactersIgnoringModifiers: letter,
                isARepeat: false, keyCode: code)!
            return h.session.consumeReaderKey(event, pasteboard: board)
        }
        reader.enterFocusReadingMode()
        reader.searchQuery = "existing"
        require(command("f", code: 3), "Command-F targets this document")
        try await h.waitForLayout("Find exits focus mode, mounts the field and selects the query") {
            guard let text = window.firstResponder as? NSTextView else { return false }
            return !reader.focusReadingMode && text.string == "existing" && text.selectedRange().length == 8
        }
        require(!command("c", code: 8) && !command("v", code: 9),
                "the search field keeps its text clipboard shortcuts")
        reader.runSearch()
        window.sendEvent(escape)
        try await h.waitForLayout("Escape in Find clears results, cancels pending work and returns to the canvas") {
            reader.searchQuery.isEmpty && !reader.searchSidebarVisible && !reader.isSearching
                && window.firstResponder === reader.attachedCanvas
        }
        reader.searchQuery = "unsubmitted"
        require(h.session.consumeReaderEscape(escape) && reader.searchQuery.isEmpty,
                "Escape clears unsubmitted text after the field loses focus")
        reader.toggleRightPanel()
        reader.searchQuery = "page"
        reader.runSearch()
        require(h.session.consumeReaderEscape(escape) && !reader.searchSidebarVisible
                && reader.rightPanelVisible, "search above Lyra closes first")
        require(h.session.consumeReaderEscape(escape) && !reader.rightPanelVisible
                && reader.aiToolsVisible, "the drawer closes separately from its toolbar")
        require(h.session.consumeReaderEscape(escape) && !reader.aiToolsVisible, "the Lyra row closes last")
        reader.searchSidebarVisible = true
        reader.toggleAnnotationTools()
        reader.toggleExport()
        reader.pageOverviewVisible = true
        try await h.waitForLayout("the overview grid covers the empty space under the toolbar") {
            h.allViews(ThumbnailDragHostView.self).contains { $0.bounds.width > 500 && !$0.frames.isEmpty }
        }
        guard let grid = h.allViews(ThumbnailDragHostView.self).first(where: { $0.bounds.width > 500 }) else {
            fail("the overview grid is present")
        }
        let blank = grid.convert(CGPoint(x: 8, y: 60), to: nil)
        let click = NSEvent.mouseEvent(with: .leftMouseDown, location: blank, modifierFlags: [],
            timestamp: 0, windowNumber: window.windowNumber, context: nil, eventNumber: 0, clickCount: 1, pressure: 1)!
        grid.mouseDown(with: click)
        require(reader.pageOverviewVisible && reader.selectedPageIndices.isEmpty,
                "clicking the grid margin clears the selection and keeps overview open")
        require(h.session.consumeReaderEscape(escape) && !reader.pageOverviewVisible
                && reader.exportVisible, "overview returns to the previously visible row")
        require(h.session.consumeReaderEscape(escape) && !reader.exportVisible
                && reader.searchSidebarVisible, "the replacement row closes before the earlier search")
        require(h.session.consumeReaderEscape(escape) && !reader.searchSidebarVisible,
                "a replaced toolbar leaves no stale Escape step")
        require(!h.session.consumeReaderEscape(escape), "an empty stack leaves Escape unhandled")
        let source = reader.activeTabID
        let sample = FileManager.default.temporaryDirectory.appendingPathComponent("keyboard-\(UUID()).pdf")
        try FileManager.default.copyItem(at: root.appendingPathComponent("tests/fixtures/text-page.pdf"), to: sample)
        defer { try? FileManager.default.removeItem(at: sample) }
        require(reader.newTab(url: sample), "a scratch document opens for keyboard markup")
        try await previewEscapeChecks(h)
        require(reader.addStampAnnotation(page: 0, style: .approved, center: CGPoint(x: 150, y: 150)),
                "a movable stamp is selected for keyboard copy")
        window.makeFirstResponder(reader.attachedCanvas)
        require(command("c", code: 8), "Command-C copies the selected object")
        reader.selectTab(0)
        let before = reader.annotations
        require(reader.activeTabID == source && command("v", code: 9)
                && reader.annotations.count == before.count + 1 && reader.annotations.last?.kind == .stamp,
                "Command-V pastes the stamp into a different document")
        reader.undo()
        require(reader.annotations == before, "keyboard paste is one undo step")
        reader.closeTab(1)
        reader.discardContentAndClose()
        require(reader.newTab(url: root.appendingPathComponent("tests/fixtures/text-page.pdf")),
                "the keyboard harness opens a second document")
        require(command("w", code: 13), "Command-W targets this window")
        require(reader.tabs.count == 1 && window.isVisible, "Close Tab leaves the first document visible")
        require(command("w", code: 13), "Command-W targets this window")
        require(reader.tabs.isEmpty && window.isVisible, "closing the last tab leaves the home window")
        require(command("w", code: 13), "Command-W targets this window")
        try await eventually("Close Window releases the empty reader", { !window.isVisible })
        require(!LyraReaderAppDelegate(registry: h.registry).applicationShouldTerminateAfterLastWindowClosed(NSApp),
                "closing the last window keeps the application running")
    }

    @MainActor private static func previewEscapeChecks(_ h: SplitReadingHarness) async throws {
        let reader = h.state
        let window = h.window
        let panels = h.session.previewPanels
        func openPreview() async throws {
            reader.openReferencePreview(page: 0, title: "Example", from: 0, kind: .reference,
                                        entries: [.init(label: "1", text: "Example reference.")])
            try await h.waitForLayout("the floating preview is attached to the reader") {
                panels.panel?.parent === window && panels.panel?.isVisible == true
            }
        }
        func escape(_ target: NSWindow) {
            let event = NSEvent.keyEvent(with: .keyDown, location: .zero, modifierFlags: [],
                timestamp: ProcessInfo.processInfo.systemUptime, windowNumber: target.windowNumber,
                context: nil, characters: "\u{1B}", charactersIgnoringModifiers: "\u{1B}",
                isARepeat: false, keyCode: 53)!
            NSApp.sendEvent(event)
        }
        try await openPreview()
        reader.toggleAnnotationTools()
        reader.toggleTextMarkupTool(.highlight)
        window.makeKeyAndOrderFront(nil)
        window.makeFirstResponder(reader.attachedCanvas)
        try await h.waitForLayout("the canvas can highlight text under an open preview") {
            reader.hasTextLayer(0) && reader.canvasPageFrames.first?.index == 0
        }
        let page = try await reader.engine.textPage(0)
        let line = page.selectionRects(in: 0...10)[0]
        let frame = reader.canvasPageFrames[0]
        let start = CGPoint(x: frame.leftPt + line.minX + 1, y: frame.topPt + line.midY)
        let end = CGPoint(x: frame.leftPt + line.maxX - 1, y: start.y)
        reader.beginSelection(at: start)
        reader.extendSelection(to: end)
        reader.endPointerInteraction(at: end, wasClick: false)
        require(reader.annotations.last?.kind == .highlight, "a real highlight commits before Escape")
        reader.setReferencePreviewViewport(CGSize(width: 375, height: 250))
        escape(window)
        require(reader.annotationTool == .select && reader.annotationToolsVisible
                && reader.referencePreview != nil && reader.annotations.last?.kind == .highlight,
                "Escape leaves the tool first and preserves the earlier preview and committed mark")
        escape(window)
        require(!reader.annotationToolsVisible && reader.referencePreview != nil,
                "the next Escape closes the newer annotation row")
        escape(window)
        try await h.waitForLayout("the third Escape closes the original preview") {
            reader.referencePreview == nil && panels.panel == nil
        }
        reader.toggleAnnotationTools()
        try await openPreview()
        reader.beginSelection(at: start)
        reader.endPointerInteraction(at: start, wasClick: true)
        require(reader.selectedAnnotationID != nil, "the existing highlight is selected above the preview")
        escape(panels.panel!)
        require(reader.selectedAnnotationID == nil && reader.referencePreview != nil && reader.annotationToolsVisible,
                "Escape folds the highlight palette before closing an older preview")
        reader.undo()
        reader.toggleTextMarkupTool(.highlight)
        escape(panels.panel!)
        require(reader.annotationTool == .select && reader.referencePreview != nil,
                "a tool armed after a preview closes first even if the panel still has focus")
        escape(panels.panel!)
        require(reader.referencePreview == nil && reader.annotationToolsVisible,
                "a preview opened after the toolbar closes before the toolbar")
        window.makeKeyAndOrderFront(nil)
        window.makeFirstResponder(reader.attachedCanvas)
        reader.toggleTextMarkupTool(.highlight)
        try await openPreview()
        window.makeKeyAndOrderFront(nil)
        window.makeFirstResponder(reader.attachedCanvas)
        escape(window)
        require(reader.referencePreview == nil && reader.annotationTool == .highlight,
                "a newer preview closes before an already active highlight tool")
        reader.annotationToolsVisible = false
        require(reader.dismissals.layers.isEmpty, "manual dismissal leaves no stale Escape steps")
    }

    @MainActor private static func pagingChecks(root: URL) throws {
        let state = AppState(engine: try RustEngine())
        state.setViewportSize(CGSize(width: 1200, height: 850))
        require(state.newTab(url: root.appendingPathComponent("tests/fixtures/multipage.pdf")), "paging fixture opens")
        state.gotoPage(0)
        state.zoomToPreset(50)
        require(state.continuousScrolling, "ordinary reading starts continuous")
        state.scrollByWheelStep(50)
        state.setContinuousScrolling(false)
        require(state.scrollYPt < 0.01, "entering paged mode reveals the entire short page")
        require(state.visiblePagePlacements.map(\.index) == [0], "low zoom displays just one page")
        state.scrollByWheelStep(30)
        require(state.currentPage == 2 && state.visiblePagePlacements.map(\.index) == [1],
                "a wheel notch advances one page")
        state.scrollByKeyboardStep(40)
        require(state.currentPage == 3, "the last page remains reachable at low zoom")
        state.scrollByWheelStep(30)
        require(state.currentPage == 3, "paging stops at the end")
        state.setLayoutMode(.facing)
        state.gotoPage(0)
        state.scrollByWheelStep(30)
        require(!state.continuousScrolling && state.visiblePagePlacements.map(\.index) == [1, 2],
                "paging keeps the two halves of a spread together")
        state.scrollByWheelStep(-30)
        require(state.currentPage == 1, "paging back lands on the cover")
        state.setLayoutMode(.continuous)
        state.zoomToPreset(200)
        state.gotoPage(0)
        state.scrollByKeyboardStep(40)
        require(state.currentPage == 1 && state.scrollYPt > 0, "a zoomed page advances by screen")
        state.scroll(toFraction: 1)
        require(state.currentPage == 3 && state.visiblePagePlacements.map(\.index) == [2],
                "dragging to the bottom reaches the last screen")
        state.gotoPage(0)
        state.setContinuousScrolling(true)
        let offset = state.scrollYPt
        state.scrollByWheelStep(10)
        require(abs(state.scrollYPt - offset - 10 / state.zoomFactor) < 0.01,
                "turning continuous back on restores native wheel distances")

        var gesture = PagingGesture()
        require(gesture.direction(delta: 3, phase: .began, momentum: [], precise: true, timestamp: 1) == nil
                && gesture.direction(delta: 14, phase: .changed, momentum: [], precise: true, timestamp: 1.01) == true
                && gesture.direction(delta: 70, phase: .changed, momentum: [], precise: true, timestamp: 1.02) == nil
                && gesture.direction(delta: 70, phase: [], momentum: .began, precise: true, timestamp: 1.03) == nil
                && gesture.direction(delta: -24, phase: .began, momentum: [], precise: true, timestamp: 1.1) == false,
                "one swipe turns once, skips momentum and allows a new swipe")
    }
}
