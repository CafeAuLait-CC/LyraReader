import AppKit
@testable import LyraReaderKit

extension ReaderChecks {
    @MainActor static func readerKeyboardChecks(root: URL) async throws {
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
        require(reader.newTab(url: sample)
                && reader.addStampAnnotation(page: 0, style: .approved, center: CGPoint(x: 150, y: 150)),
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
}
