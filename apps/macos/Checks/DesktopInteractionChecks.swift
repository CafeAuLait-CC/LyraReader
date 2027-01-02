import AppKit
@testable import LyraReaderKit
import Foundation

private final class DefinitionProbe: NSView {
    var term: String?
    var baseline: NSPoint?

    override func showDefinition(for attrString: NSAttributedString?, at textBaselineOrigin: NSPoint) {
        term = attrString?.string
        baseline = textBaselineOrigin
    }
}

extension ReaderChecks {
    // MARK: - Desktop interaction: context menus and the sidebar's new-window drop (T2.12)

    /// The parts of T2.12 that were still missing after the document-open work landed:
    ///
    /// * a right-click menu on the page canvas,
    /// * a right-click menu on a sidebar thumbnail (open in this/new window, page commands),
    /// * a file dropped on the **sidebar** opening a new window through `ReaderWindowRegistry`,
    ///   while the canvas keeps opening a tab in the current window.
    ///
    /// The existing drop and Dock paths are asserted too, at the level that matters: the file
    /// list becomes tabs, a refused file changes nothing and says why, and the sidebar's drop
    /// routes through the registry rather than through pixels.
    @MainActor static func desktopInteractionChecks(a: URL, b: URL, linkFixture: URL) async throws {
        try await recentSubmenuChecks()
        try await tabContextMenuChecks(fixture: b)
        try await canvasContextMenuChecks(a: a)
        try await annotationClipboardChecks(fixture: b)
        try await linkContextMenuChecks(path: linkFixture)
        try await thumbnailContextMenuChecks(b: b)
        try await sidebarNewWindowDropChecks(a: a, b: b)
        try await existingDropHardeningChecks(a: a, b: b)
    }

    @MainActor private static func recentSubmenuChecks() async throws {
        _ = NSApplication.shared
        let presenter = LyraReaderMenuPresenter.shared
        let screen = NSScreen.main!.visibleFrame
        let window = NSWindow(contentRect: NSRect(x: screen.minX + 20, y: screen.midY, width: 300, height: 100),
                              styleMask: .titled, backing: .buffered, defer: false)
        let owner = NSView()
        window.contentView = owner
        window.orderFront(nil)
        defer { presenter.dismiss(owner: owner); window.orderOut(nil) }
        var opened = false
        let files = [LyraReaderMenuItem("Paper.pdf", icon: "doc") { opened = true }]
        let items = [LyraReaderMenuItem("Open File…", icon: "folder") {},
                     LyraReaderMenuItem("Open Recent", icon: "clock", submenu: files)]
        require(!LyraReaderMenuItem("Open Recent", icon: "clock", submenu: []).enabled,
                "an empty recent list disables the submenu")
        presenter.show(items: items, below: window.frame, in: window, owner: owner, leading: true, dismiss: {})
        guard let menu = window.childWindows?.first else { fail("main menu did not open") }
        let frame = menu.frame
        func click(_ panel: NSWindow, y: CGFloat) {
            for type: NSEvent.EventType in [.leftMouseDown, .leftMouseUp] {
                let event = NSEvent.mouseEvent(with: type, location: NSPoint(x: 50, y: panel.frame.height - y),
                    modifierFlags: [], timestamp: ProcessInfo.processInfo.systemUptime,
                    windowNumber: panel.windowNumber, context: nil, eventNumber: 1, clickCount: 1, pressure: 1)!
                NSApp.sendEvent(event)
            }
        }
        menu.contentView?.layoutSubtreeIfNeeded()
        await Task.yield()
        click(menu, y: 52)
        try await eventually("Open Recent presents a child panel") { menu.childWindows?.first?.isVisible == true }
        guard let child = menu.childWindows?.first else { fail("recent menu missing") }
        require(menu.isVisible && menu.frame == frame && child.frame.minX >= frame.maxX
                && abs(child.frame.maxY - (frame.maxY - 32)) < 1,
                "the main menu stays open and the first file aligns with Open Recent")
        let edge = NSRect(x: screen.maxX - 170, y: screen.minY + 10, width: 160, height: 100)
        let flipped = LyraReaderMenuPresenter.submenuFrame(parent: edge, rowTop: 37, visible: screen,
                                                          size: NSSize(width: 300, height: 490))
        require(flipped.maxX <= edge.minX && screen.contains(flipped),
                "the submenu opens left and stays visible at the lower right corner")
        child.contentView?.layoutSubtreeIfNeeded()
        click(child, y: 20)
        try await eventually("a file click runs its action and closes both menus") {
            opened && !menu.isVisible && !child.isVisible
        }
    }

    @MainActor private static func tabContextMenuChecks(fixture: URL) async throws {
        let directory = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        try FileManager.default.createDirectory(at: directory, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: directory) }
        let urls = try (0..<4).map { index in
            let url = directory.appendingPathComponent("tab-\(index).pdf")
            try FileManager.default.copyItem(at: fixture, to: url)
            return url
        }
        let state = AppState(engine: try RustEngine())
        require(state.openDocuments(urls) == 4, "tab menu fixtures open")
        let ids = state.tabs.map(\.id)
        var revealed: URL?
        let renameSource = directory.appendingPathComponent("Source.PDF")
        try FileManager.default.copyItem(at: fixture, to: renameSource)
        let rename = AppState(engine: try RustEngine())
        require(rename.newTab(url: renameSource), "rename fixture opens")
        let renameID = rename.tabs[0].id
        let renamed = directory.appendingPathComponent("New Name.PDF")
        let bytes = try Data(contentsOf: renameSource)
        try Data("existing".utf8).write(to: renamed)
        for invalid in ["New Name", "../escape", "", ".hidden", "folder/file"] {
            do {
                try rename.renameTab(id: renameID, source: renameSource, name: invalid)
                fail("invalid or conflicting name accepted")
            } catch {}
        }
        let untouched = try Data(contentsOf: renamed)
        require(untouched == Data("existing".utf8) && rename.document?.url == renameSource,
                "rename never overwrites an existing file or changes the active URL on failure")
        try FileManager.default.removeItem(at: renamed)
        let cacheEntry = "document-knowledge-v1.json"
        let cacheData = Data("{}".utf8)
        try cacheData.write(to: DocumentEditCache.directory(for: renameSource).appendingPathComponent(cacheEntry))
        rename.zoomToPreset(125)
        try rename.renameTab(id: renameID, source: renameSource, name: "New Name.pdf")
        let moved = try Data(contentsOf: renamed)
        let savedData = try Data(contentsOf: DocumentEditCache.directory(for: renamed).appendingPathComponent(cacheEntry))
        require(savedData == cacheData, "rename carries reading data to the new document identity")
        require(moved == bytes && !FileManager.default.fileExists(atPath: renameSource.path),
                "rename moves the original bytes, preserving the extension")
        require(rename.activeTabID == renameID && rename.tabs[0].url == renamed
                && rename.document?.url == renamed && rename.zoomPercent == 125,
                "rename keeps the tab and binds the engine to the new name")
        require(rename.newTab(url: urls[0]), "switch away after renaming")
        rename.selectTab(0)
        require(rename.activeTabID == renameID && rename.document?.url == renamed,
                "the renamed tab can be reactivated")
        let menu = TabContextMenu.items(state: state, id: ids[1]) { revealed = $0 }
        let excluded = ["Rename", "Rename…", "Print…", "Copy BibTeX", "Export BibTeX…", "Move to New Window", "Move to Window",
                        "Reload from Disk…", "Split with Lyra", "Split with Document…"]
        let more = menu.first { $0.title == "More" }?.submenu ?? []
        let commands = ["Save", "Save As…", "Save as Flattened…", "Reduce File Size…", "Export Annotations…"]
        require(menu.filter { !$0.isSeparator }.suffix(3).map(\.title) == ["More", "Close Tab", "Close Other Tabs"],
                "More precedes the close commands")
        require(more.filter { !$0.isSeparator }.prefix(commands.count).map(\.title) == commands
                && !menu.contains { commands.contains($0.title) },
                "file commands appear only inside More in their original order")
        require(!(menu + more).contains(where: { excluded.contains($0.title) }), "tab menu omits redundant commands")
        menu.first { $0.title == "Show in Finder" }?.action()
        require(revealed == urls[1] && state.activeTabID == ids[3],
                "Show in Finder targets the background tab without selecting it")
        menu.first { $0.title == "Document Information…" }?.action()
        require(state.showDocumentInformation && state.activeTabID == ids[1],
                "document information uses the clicked tab")
        state.showDocumentInformation = false
        state.selectTab(3)
        state.closeTab(0)
        menu.first { $0.title == "Close Tab" }?.action()
        require(state.tabs.map(\.id) == Array(ids.suffix(2)) && state.activeTabID == ids[3],
                "Close Tab follows the clicked tab even when indices shift")
        require(state.addBookmarkAtCurrentPage() && state.newTab(url: urls[0])
                    && state.addBookmarkAtCurrentPage() && state.newTab(url: urls[1]),
                "two dirty tabs and a clean tab surround the survivor")
        let keep = TabContextMenu.items(state: state, id: ids[2])
        keep.first { $0.title == "Close Other Tabs" }?.action()
        require(state.contentCloseRequested && state.activeTabID == ids[3],
                "Close Other Tabs asks before closing an unsaved background tab")
        state.cancelContentClose()
        require(state.tabs.count == 4 && state.hasUnsavedDocumentChanges,
                "cancelling keeps pending tabs and edits")
        keep.first { $0.title == "Close Other Tabs" }?.action()
        state.discardContentAndClose()
        try await eventually("the next dirty tab gets its own confirmation") {
            state.contentCloseRequested && state.document?.url == urls[0]
        }
        state.saveContentAndClose()
        try await eventually("saving completes the batch and activates only the clicked tab") {
            state.tabs.map(\.id) == [ids[2]] && state.activeTabID == ids[2]
        }
        require(TabContextMenu.items(state: state, id: ids[2]).last?.enabled == false,
                "Close Other Tabs is disabled for a single tab")
    }

    @MainActor private static func annotationClipboardChecks(fixture: URL) async throws {
        let board = NSPasteboard.withUniqueName()
        defer { board.releaseGlobally() }
        let state = AppState(engine: try RustEngine())
        let url = FileManager.default.temporaryDirectory.appendingPathComponent("objects-\(UUID()).pdf")
        try FileManager.default.copyItem(at: fixture, to: url)
        defer { try? FileManager.default.removeItem(at: url) }
        state.setViewportSize(CGSize(width: 700, height: 2000))
        require(state.open(url: url), "object clipboard fixture opens")
        guard let page = state.canvasPageFrames.first(where: { $0.index == 1 }),
              let image = TypedSignatureRenderer.pngData(name: "Test") else {
            fail("missing clipboard fixture page or test image")
        }
        let center = CGPoint(x: 250, y: 300)
        let target = CGPoint(x: page.leftPt + center.x, y: page.topPt + center.y)
        require(state.placeStickyNote(page: 0, at: center), "clipboard note is placed")
        state.updateEditingText("Sticky")
        require(state.commitTextEditing() && state.placeTextBox(page: 0, at: center),
                "clipboard text box is placed")
        state.updateEditingText("Text")
        let drawn = DrawnSignature(strokes: [[.zero, CGPoint(x: 1, y: 0.5)]], aspect: 4)
        require(state.commitTextEditing()
                && state.addDrawnSignature(drawn, page: 0, center: center)
                && state.addStampAnnotation(page: 0, style: .approved, center: center)
                && state.addSignatureAnnotation(page: 0, imageData: image, center: center)
                && state.addPictureAnnotation(page: 0, imageData: image, center: center)
                && state.addGeometryAnnotation(kind: .arrow, page: 0, lineStart: center,
                                               lineEnd: CGPoint(x: 300, y: 320)),
                "clipboard fixtures cover drawn signatures, stamps, images and lines")
        let originals = state.annotations
        for object in originals {
            state.selectAnnotation(object.id)
            require(state.copyAnnotation(to: board) && state.pasteAnnotation(at: target, from: board),
                    "paste \(object.kind) on another page")
            let copy = state.annotations.last!
            require(copy.id != object.id && copy.fileIdentity == nil && copy.page == 1
                    && state.selectedAnnotationID == copy.id && copy.kind == object.kind
                    && copy.note == object.note && copy.color == object.color
                    && copy.fontSize == object.fontSize && copy.stampStyle == object.stampStyle
                    && copy.imageData == object.imageData && copy.strokeWidth == object.strokeWidth
                    && copy.geometryBounds?.size == object.geometryBounds?.size,
                    "the new independent object preserves appearance and contents")
            state.undo()
            require(state.annotations == originals, "one undo removes only the pasted object")
        }
        let stamp = originals.first { $0.kind == .stamp }!
        state.selectAnnotation(stamp.id)
        require(state.copyAnnotation(to: board)
                && state.pasteAnnotationFromKeyboard(pointer: target, from: board)
                && state.pasteAnnotationFromKeyboard(pointer: target, from: board)
                && state.annotations.last?.shapeRect?.midX == center.x + 12,
                "repeated keyboard paste offsets identical stamps")
        state.undo()
        let output = url.deletingPathExtension().appendingPathExtension("saved.pdf")
        defer { try? FileManager.default.removeItem(at: output) }
        let saved = await state.saveAnnotatedCopy(to: output)
        require(saved, "the pasted stamp is writable alongside its source")
        let reopened = AppState(engine: try RustEngine())
        reopened.setViewportSize(CGSize(width: 700, height: 2000))
        require(reopened.open(url: output), "the annotated copy reopens")
        try await eventually("both independent stamps survive saving and reopening") {
            Set(reopened.documentAnnotations.filter { $0.stampStyle == "approved" }.map(\.page)) == [0, 1]
        }
        require(reopened.copyAnnotation(at: target, to: board) && reopened.annotations.isEmpty
                && !reopened.hasUnsavedDocumentChanges,
                "copying a PDF-owned object does not adopt or dirty it")
        require(reopened.pasteAnnotation(at: target, from: board)
                && reopened.annotations.count == 1 && reopened.annotations[0].fileIdentity == nil,
                "pasting a saved object never edits its PDF source")
        board.clearContents()
        board.setString("plain text", forType: .string)
        require(!state.pasteAnnotation(at: target, from: board),
                "a new system copy supersedes the reader clipboard")
    }

    // MARK: Canvas context menu

    @MainActor private static func canvasContextMenuChecks(a: URL) async throws {
        let engine = try RustEngine()
        let state = AppState(engine: engine)
        state.setViewportSize(CGSize(width: 700, height: 800))
        require(state.open(url: a), "the canvas-menu fixture opens")

        guard let text = try? await engine.textPage(0),
              let placement = state.canvasPageFrames.first(where: { $0.index == 0 })
        else { fatalError("FAIL: the canvas-menu fixture has no first page") }
        guard let firstVisible = text.chars.indices.first(where: {
            text.chars[$0].unicode != 32 && text.chars[$0].widthPt > 1
                && text.chars[$0].heightPt > 1
        }) else { fatalError("FAIL: the canvas-menu fixture has no visible character") }
        func canvasPoint(for index: Int) -> CGPoint {
            let character = text.chars[index]
            return CGPoint(
                x: placement.leftPt + character.xPt + character.widthPt / 2,
                y: placement.topPt + character.yPt + character.heightPt / 2)
        }
        var index = firstVisible
        var point = canvasPoint(for: index)

        // The app's layout pass is asynchronous; the menu is built from its result.
        try await eventually("the page layout is ready for a context menu", {
            state.pageIndex(at: point) != nil
        })
        try await eventually("the canvas-menu text layer is ready", { state.hasTextLayer(0) })
        // Earlier suites share this fixture and can leave a cached highlight on its first
        // characters. The menu correctly offers Remove instead of Highlight there, so pick
        // the first visible character that is not already under any text markup.
        if !state.contextText(at: point).marks.isEmpty {
            guard let uncovered = text.chars.indices.first(where: {
                text.chars[$0].unicode != 32 && text.chars[$0].widthPt > 1
                    && text.chars[$0].heightPt > 1
                    && state.contextText(at: canvasPoint(for: $0)).marks.isEmpty
            }) else { fatalError("FAIL: the canvas-menu fixture has no uncovered text") }
            index = uncovered
            point = canvasPoint(for: index)
        }

        // 1. No selection: the text commands are *absent*, not disabled. A page command is
        //    present because the pointer is over a page.
        let noSelection = CanvasContextMenu.items(state: state, at: point)
        let textActions: [CanvasContextMenuAction] = [
            .copySelection, .lookUpSelection, .findSelection, .highlightSelection, .underlineSelection,
            .strikeoutSelection, .addNoteToSelection, .translateSelection,
        ]
        require(!noSelection.contains { textActions.contains($0.action) },
                "a canvas menu with no selection offers no copy/highlight/note item")
        require(!noSelection.isEmpty && noSelection.allSatisfy(\.isEnabled),
                "the canvas menu still offers the page commands, and none are dead")
        require(noSelection.contains { item in
            if case .rotatePage(0, _) = item.action { return true }
            return false
        }, "a right-click on a page offers the page rotation command")
        require(noSelection.contains { item in
            if case .extractPage(0) = item.action { return true }
            return false
        }, "a right-click on a page offers page extraction")

        let blank = CGPoint(x: placement.leftPt + 100, y: placement.topPt + 400)
        let gutter = CGPoint(x: placement.leftPt - 8, y: blank.y)
        let offPage = CanvasContextMenu.items(state: state, at: gutter).map(\.action)
        require(offPage == [.stickyNote, .textBox, .pen, .find, .fitWidth, .fitPage, .focusMode],
                "gutters offer tools and reading controls without page operations")
        for (action, tool) in [(CanvasContextMenuAction.stickyNote, AnnotationTool.note),
                               (.textBox, .textBox), (.pen, .pen)] {
            require(CanvasContextMenu.perform(action, state: state, at: gutter)
                    && state.annotationTool == tool && state.annotationToolsVisible,
                    "off-page tool arms without placing a mark")
        }
        let count = state.annotations.count
        for (action, kind) in [(CanvasContextMenuAction.stickyNote, AppState.Annotation.Kind.stickyNote),
                               (.textBox, .textBox)] {
            require(CanvasContextMenu.perform(action, state: state, at: blank)
                    && state.editingAnnotation?.kind == kind
                    && state.editingAnnotation?.shapeRect?.contains(CGPoint(x: 100, y: 400)) == true,
                    "on-page tool opens the editor at the pointer")
            state.cancelTextEditing()
            require(state.annotations.count == count, "cancelling leaves no blank mark")
        }
        require(CanvasContextMenu.perform(.bookmark, state: state, at: blank)
                && state.bookmarks.contains { $0.page == 0 && $0.yPt == 400 },
                "Add Bookmark Here uses the clicked page position")
        require(CanvasContextMenu.perform(.focusMode, state: state, at: gutter)
                && state.focusReadingMode && CanvasContextMenu.perform(.find, state: state, at: gutter)
                && !state.focusReadingMode && state.searchFocusRequested,
                "Find from a blank margin reveals the search field in focus mode")

        // 2. A selection: the text commands are there and enabled.
        //
        // A drag, not a bare press: the first character of the fixture may sit under a mark
        // left by an earlier check in the full suite, and a plain press on a mark is a pending
        // mark click now. Extending once is exactly what a hand does when it means to select
        // text, and it is what makes the selection independent of what is drawn over it.
        var attempts = 0
        let dragEnd = CGPoint(x: point.x + 1, y: point.y)
        while state.selection == nil && attempts < 100 {
            state.beginSelection(at: point)
            state.extendSelection(to: dragEnd)
            attempts += 1
            if state.selection == nil { try await Task.sleep(for: .milliseconds(20)) }
        }
        guard state.selection != nil else {
            fatalError("FAIL: the canvas-menu check could not select the fixture's text")
        }
        let withSelection = CanvasContextMenu.items(state: state, at: point)
        require(!withSelection.contains(where: {
                    $0.title.localizedCaseInsensitiveContains("redact")
                }), "the canvas menu offers no redaction command; redaction lives in Edit")
        for action in textActions {
            guard let item = withSelection.first(where: { $0.action == action }) else {
                fatalError("FAIL: a canvas menu with a selection is missing \(action)")
            }
            require(item.isEnabled, "\(item.title) is enabled when there is a selection")
        }

        let probe = DefinitionProbe(frame: NSRect(x: 0, y: 0, width: 700, height: 800))
        let selection = state.selection
        guard let term = state.selectedPassageText,
              let line = state.selectionLine(at: point),
              CanvasContextMenu.lookUpSelection(state: state, at: point, in: probe),
              let baseline = probe.baseline else { fail("the selection reaches macOS Look Up") }
        require(withSelection.contains { $0.title == "Look Up “\(term)”" }
                && probe.term == term && state.selection == selection,
                "Look Up sends the selected word to AppKit and keeps it selected")
        require(abs(baseline.x - line.minX) < 0.01
                && (line.minY...line.maxY).contains(probe.bounds.height - baseline.y),
                "the definition baseline is on the clicked line in AppKit coordinates")
        let outside = CanvasContextMenu.items(state: state, at: blank).map(\.action)
        require(outside.contains(.stickyNote) && !outside.contains(.copySelection)
                && !outside.contains(.lookUpSelection),
                "an existing selection does not obscure the blank-area tools")
        state.annotationColor = AppState.annotationPalette[3].color
        require(CanvasContextMenu.perform(.underlineSelection, state: state, at: point)
                && state.annotations.last?.kind == .underline
                && state.annotations.last?.color == state.annotationColor
                && CanvasContextMenu.perform(.strikeoutSelection, state: state, at: point)
                && state.annotations.last?.kind == .strikeout
                && state.annotations.last?.color == state.annotationColor,
                "the additional text markup commands use the selection and current colour")
        state.annotationColor = AppState.annotationPalette[0].color

        // 3. The commands are the existing ones: a highlight and a note land in the same
        //    `AppState.annotations` the toolbar writes, with the reader's note text.
        let highlightsBefore = state.annotations.count
        require(CanvasContextMenu.perform(.highlightSelection, state: state, at: point),
                "the menu's highlight command runs")
        require(state.annotations.count == highlightsBefore + 1,
                "highlighting from the menu adds one annotation")
        let afterHighlight = CanvasContextMenu.items(state: state, at: point).map(\.action)
        require(afterHighlight.contains(.removeHighlight) && !afterHighlight.contains(.highlightSelection),
                "the selection still covering a new highlight offers removal instead of a duplicate")
        let copiedBefore = NSPasteboard.general.string(forType: .string)
        defer {
            NSPasteboard.general.clearContents()
            if let copiedBefore { NSPasteboard.general.setString(copiedBefore, forType: .string) }
        }
        require(CanvasContextMenu.perform(.copySelection, state: state, at: point),
                "the menu's copy command runs")
        require(NSPasteboard.general.string(forType: .string)?.isEmpty == false,
                "the menu's copy command puts the selected text on the pasteboard")

        // 4. The AppKit menu is built from the same items, disables AppKit's auto-enabling, and
        //    has no dead entries.
        guard let menu = CanvasContextMenu.menu(
            state: state, at: point
        ) else { fatalError("FAIL: the canvas menu is missing where the page is") }
        require(!menu.autoenablesItems, "the canvas menu keeps the states it built")
        require(menu.items.filter { !$0.isSeparatorItem }.allSatisfy(\.isEnabled),
                "every item in the canvas menu is usable")
        require(menu.items.contains { $0.title == "Copy Selection" },
                "the built menu carries the selection commands")
        let query = state.selectedPassageText
        require(CanvasContextMenu.perform(.findSelection, state: state, at: point)
                && state.searchQuery == query && state.searchSidebarVisible,
                "Find Selection searches the current document")
        state.clearSearch()
        require(CanvasContextMenu.menu(state: state, at: gutter) != nil,
                "the canvas builds a menu even outside the paper")

        state.clearSelection()
        let highlightedID = state.annotations.last?.id
        let actions = CanvasContextMenu.items(state: state, at: point).map(\.action)
        require(actions == [.copySelection, .lookUpSelection, .findSelection, .translateSelection,
                            .removeHighlight, .removeUnderline, .removeStrikeout, .addNoteToSelection],
                "overlapping markup has three independent removal commands and no page commands")
        func commands() -> [CanvasContextMenuAction] {
            CanvasContextMenu.items(state: state, at: point).map(\.action)
        }
        require(!CanvasContextMenu.perform(.underlineSelection, state: state, at: point)
                && !CanvasContextMenu.perform(.strikeoutSelection, state: state, at: point),
                "a stale add command cannot duplicate a mark")
        require(CanvasContextMenu.perform(.removeStrikeout, state: state, at: point)
                && commands().contains(.removeHighlight) && commands().contains(.removeUnderline)
                && commands().contains(.strikeoutSelection) && !commands().contains(.removeStrikeout),
                "removing strikethrough leaves both highlight and underline removal available")
        require(CanvasContextMenu.perform(.removeHighlight, state: state, at: point)
                && commands().contains(.highlightSelection) && commands().contains(.removeUnderline)
                && commands().contains(.copySelection) && !commands().contains(.fitPage),
                "an underline alone offers text commands and can be highlighted")
        require(CanvasContextMenu.perform(.highlightSelection, state: state, at: point)
                && state.annotations.last?.start == selection?.range.lowerBound
                && state.annotations.last?.end == selection?.range.upperBound,
                "adding a highlight uses the existing underline range without a drag")
        state.undo()
        state.undo()
        state.undo()
        require(commands() == actions, "undo restores each overlapping markup independently")
        require(state.selection == nil && CanvasContextMenu.perform(.copySelection, state: state, at: point)
                && NSPasteboard.general.string(forType: .string) == query && state.selection == nil,
                "Copy reads the clicked highlight without selecting it")
        guard let other = text.chars.indices.last(where: { text.chars[$0].widthPt > 1 && text.chars[$0].heightPt > 1 }),
              let firstBox = text.selectionRects(in: index...index).first,
              let lastBox = text.selectionRects(in: other...other).last,
              let markedRecord = try engine.markedSelection(page: 0, boxes: [lastBox, firstBox]),
              let marked = AppState.selection(from: markedRecord)
        else { fail("the fixture has two disjoint markup quads") }
        require(marked.fragments.first?.textRuns.count == 2
                && state.selectionText(marked)?.contains("quick") == false,
                "a PDF highlight skips the unmarked text between its quads")
        state.selectTranslationRange(page: 0, range: other...other)
        let elsewhere = state.selection
        require(CanvasContextMenu.perform(.copySelection, state: state, at: point)
                && NSPasteboard.general.string(forType: .string) == query && state.selection == elsewhere,
                "an unrelated selection neither supplies nor loses its text on highlight copy")
        require(CanvasContextMenu.perform(.removeUnderline, state: state, at: point)
                && commands().contains(.underlineSelection) && !commands().contains(.removeUnderline)
                && state.selection == elsewhere, "remove the clicked underline without touching another selection")
        require(CanvasContextMenu.perform(.underlineSelection, state: state, at: point)
                && state.annotations.last?.start == selection?.range.lowerBound
                && state.annotations.last?.end == selection?.range.upperBound && state.selection == elsewhere,
                "underline acts on the clicked highlight and leaves a distant selection alone")
        state.undo()
        state.undo()
        state.clearSelection()
        require(CanvasContextMenu.perform(.removeHighlight, state: state, at: point)
                && state.annotations.count == highlightsBefore && !commands().contains(.removeHighlight),
                "Remove Highlight leaves other marks over the same text intact")
        require(CanvasContextMenu.perform(.removeUnderline, state: state, at: point)
                && commands().contains(.removeStrikeout) && commands().contains(.highlightSelection)
                && commands().contains(.underlineSelection) && !commands().contains(.strikeoutSelection)
                && !commands().contains(.stickyNote),
                "a strikethrough alone offers removal and both other markup styles")
        state.undo()
        state.undo()
        require(state.annotations.last?.id == highlightedID, "undo restores the original highlight")
        state.annotationColor = AppState.annotationPalette[3].color
        require(CanvasContextMenu.perform(.addNoteToSelection, state: state, at: point, note: "menu note")
                && state.annotations.count == highlightsBefore + 1
                && state.annotations.last?.id == highlightedID
                && state.annotations.last?.color == AppState.annotationPalette[0].color
                && state.annotations.last?.note == "menu note",
                "the note reuses the existing highlight and its original colour")
        require(CanvasContextMenu.perform(.removeUnderline, state: state, at: point)
                && state.annotations.contains { $0.id == highlightedID && $0.note == "menu note" }
                && commands().contains(.removeHighlight) && commands().contains(.removeStrikeout),
                "removing an underline preserves the overlapping highlight, its note and the strike")
        state.undo()
        require(!state.removeMarkup(.highlight, at: point, confirmNoteRemoval: { false })
                && state.annotations.contains { $0.id == highlightedID && $0.note == "menu note" },
                "cancelling protects the attached comment")
        require(state.removeMarkup(.highlight, at: point, confirmNoteRemoval: { true }), "confirmed removal succeeds")
        state.undo()
        require(state.annotations.last?.id == highlightedID && state.annotations.last?.note == "menu note",
                "undo restores the highlight and its attached comment together")
        require(CanvasContextMenu.perform(.stickyNote, state: state, at: blank)
                && state.editingAnnotation?.color == .defaultNote, "a blank-area note uses the default note colour")
        state.cancelTextEditing()

        require(state.placeStickyNote(page: 0, at: CGPoint(x: 100, y: 400))
                && state.commitTextEditing(), "a sticky note is available for object copy")
        let destination = CGPoint(x: blank.x + 100, y: blank.y + 100)
        require(CanvasContextMenu.items(state: state, at: blank).contains { $0.action == .copyAnnotation }
                && CanvasContextMenu.perform(.copyAnnotation, state: state, at: blank)
                && CanvasContextMenu.items(state: state, at: destination).contains { $0.action == .pasteAnnotation }
                && CanvasContextMenu.perform(.pasteAnnotation, state: state, at: destination)
                && state.annotations.last?.shapeRect?.midX == 200
                && state.annotations.last?.shapeRect?.midY == 500,
                "the context menu copies the hit object and pastes at the new page point")

        // 5. No document: no page command at all.
        let emptyState = AppState(engine: try RustEngine())
        require(CanvasContextMenu.items(state: emptyState, at: point).isEmpty,
                "a canvas with no document offers no context menu items")
    }

    // MARK: Link item

    @MainActor private static func linkContextMenuChecks(path: URL) async throws {
        let engine = try RustEngine()
        let state = AppState(engine: engine)
        state.setViewportSize(CGSize(width: 700, height: 800))
        require(state.open(url: path), "the link fixture opens")

        let links = try await engine.links(0)
        guard let placement = state.canvasPageFrames.first(where: { $0.index == 0 }),
            let link = links.first(where: { $0.uri != nil })
        else { fatalError("FAIL: the link fixture has no link on page 1") }

        let linkBox = CGRect(x: link.xPt, y: link.yPt, width: link.widthPt, height: link.heightPt)
        let linkPoint = CGPoint(
            x: placement.leftPt + linkBox.midX,
            y: placement.topPt + linkBox.midY
        )
        // Links are fetched per visible page in the background, so the menu must not be asked
        // before the same cache a click uses has them.
        try await eventually("the link under the pointer is known", {
            state.link(at: linkPoint) != nil
        })

        let overLink = CanvasContextMenu.items(state: state, at: linkPoint)
        require(overLink.contains { $0.action == .openLink && $0.isEnabled },
                "the link item appears when the pointer is over a link")

        require(overLink.map(\.action) == [.openLink, .copyLink],
                "external links offer only link actions")

        // Find a point on the same page outside every link box.
        var freePoint: CGPoint?
        outer: for y in stride(from: 4.0, to: placement.heightPt - 4, by: 8) {
            for x in stride(from: 4.0, to: placement.widthPt - 4, by: 8) {
                let local = CGPoint(x: x, y: y)
                let insideALink = links.contains { candidate in
                    CGRect(
                        x: candidate.xPt, y: candidate.yPt,
                        width: candidate.widthPt, height: candidate.heightPt
                    ).contains(local)
                }
                if !insideALink {
                    freePoint = CGPoint(x: placement.leftPt + x, y: placement.topPt + y)
                    break outer
                }
            }
        }
        guard let freePoint, state.pageIndex(at: freePoint) != nil else {
            fatalError("FAIL: the link fixture has no point outside its links")
        }
        let awayFromLinks = CanvasContextMenu.items(state: state, at: freePoint)
        require(!awayFromLinks.contains { $0.action == .openLink },
                "no link item is offered where the pointer is not over a link")
    }

    // MARK: Thumbnail context menu

    @MainActor private static func thumbnailContextMenuChecks(b: URL) async throws {
        let state = AppState(engine: try RustEngine())
        state.setViewportSize(CGSize(width: 700, height: 500))
        require(state.open(url: b), "the thumbnail-menu fixture opens")
        require(state.document?.pageCount == 3, "the thumbnail-menu fixture has three pages")

        let sections = PageContextMenu.sections(state: state, page: 0, canOpenNewWindow: true)
        let items = sections.flatMap { $0 }
        let expected: [PageContextMenuAction] = [
            .openInCurrentWindow(0), .openInNewWindow(0),
            .rotate(0, clockwise: true), .deletePage(0), .extractPage(0),
        ]
        for action in expected {
            require(items.contains { $0.action == action },
                    "a thumbnail menu offers \(action)")
        }
        require(items.allSatisfy(\.isEnabled),
                "every thumbnail command is enabled for a normal three-page document")

        // Open in this window is the existing page command.
        require(PageContextMenu.perform(
            .openInCurrentWindow(1), state: state, newWindow: { _, _ in false }
        ), "the thumbnail's 'Open in Current Window' runs")
        require(state.currentPage == 2 && state.scrollYPt > 0,
                "it navigates this window to the clicked thumbnail's page")

        // Open in a new window is the registry path; the thumbnail passes the document and page.
        var requested: (url: URL, page: Int)?
        require(PageContextMenu.perform(
            .openInNewWindow(2), state: state,
            newWindow: { url, page in requested = (url, page); return true }
        ), "the thumbnail's 'Open in New Window' runs")
        require(requested?.url.path == b.path && requested?.page == 2,
                "it asks the window path for this document at the thumbnail's page")

        // Rotate is staged in the page-edit session, not written to the file.
        let bytesBefore = try Data(contentsOf: b)
        require(PageContextMenu.perform(
            .rotate(0, clockwise: true), state: state, newWindow: { _, _ in false }
        ), "the thumbnail's rotate command runs")
        // `pageEditSessionActive` becomes true when the working copy is prepared, before the
        // rotation has been written into a revision. Waiting for that flag alone can therefore
        // observe the interval where nothing is pending yet (it did on the CI runner). Wait for
        // the change itself, then assert what the interface must say: one page change pending,
        // and the file on disk unchanged.
        try await eventually("the thumbnail rotation is pending", {
            state.pageEditHasPendingChanges
        })
        require(state.pageEditPendingOperations.count == 1,
                "the rotation stages exactly one pending page change")
        let summary = state.pageEditPendingSummary
        require(summary?.hasPrefix("1 page change pending") == true,
                "the pending summary names exactly one page change: \(summary ?? "nil")")
        require(summary?.contains("file on disk is unchanged") == true,
                "the interface says the file on disk is unchanged: \(summary ?? "nil")")
        let bytesAfter = try Data(contentsOf: b)
        require(bytesAfter == bytesBefore,
                "a context-menu rotation leaves the original file byte-identical")

        // Leave the fixture clean before the rest of the suite opens it again. The staged
        // session is durable and keyed by this path; when this AppState has been deallocated by
        // the next check, the new-window drop below would restore the working revision and show
        // that revision's URL instead of `b`. Whether it was still alive (and therefore made the
        // live-owner guard skip the restore) used to depend on ARC, which is what made "the new
        // window opens the dropped document" intermittent. Discarding here removes the session
        // the check itself created instead of relying on the old state's lifetime.
        state.discardPageEdits()
        require(!state.pageEditSessionActive && !state.pageEditHasPendingChanges,
                "discarding the staged rotation leaves no page-edit session for later checks")
        require(state.document?.url?.path == b.path,
                "discarding the staged rotation reopens the original document")

        // A document-less state offers nothing: the menu never appears dead.
        let empty = AppState(engine: try RustEngine())
        require(PageContextMenu.sections(state: empty, page: 0, canOpenNewWindow: true).isEmpty,
                "a thumbnail menu with no document offers nothing")
    }

    // MARK: Sidebar drop -> new window

    @MainActor private static func sidebarNewWindowDropChecks(a: URL, b: URL) async throws {
        let registry = ReaderWindowRegistry()
        registry.markReady()
        let sourceState = AppState(engine: try RustEngine())
        sourceState.setViewportSize(CGSize(width: 700, height: 500))
        let source = ReaderSession(state: sourceState, registry: registry)
        registry.register(source)
        source.noteFocused()
        require(source.opener.openDocuments([a]) == 1, "the source window has one document")

        // The real app installs `openWindow`; the check substitutes a closure that registers a
        // session, which is exactly what SwiftUI does for the new window's `ReaderWindowRoot`.
        let created = CreatedReaderSessions()
        registry.newWindow = {
            let state = AppState(engine: try! RustEngine())
            state.setViewportSize(CGSize(width: 700, height: 500))
            let session = ReaderSession(state: state, registry: registry)
            created.sessions.append(session)
            registry.register(session)
        }

        require(source.opener.canOpenInNewWindow,
                "the sidebar target can create a reader window when the registry can")
        let preview = source.opener.previewNewWindowDrop([b])
        require(preview.kind == .acceptable && preview.message.contains("new window"),
                "a drag over the sidebar says it opens a new window: \(preview.message)")
        require(source.opener.newWindowDropHint != nil && source.opener.dropHint == nil,
                "the sidebar highlight is the sidebar's, not the canvas's")
        source.opener.endNewWindowDropPreview()
        require(source.opener.newWindowDropHint == nil,
                "leaving the sidebar cancels the new-window highlight")

        // The report's evidence: the drop is routed by the registry, and the new session has the
        // document while the window it was dropped on keeps exactly what it had.
        let tabsBefore = source.state.tabs.count
        require(source.opener.acceptNewWindowDrop([b]),
                "a file dropped on the sidebar opens in a new window")
        require(registry.newWindowRequestCount == 1,
                "the drop asked the registry for exactly one new window")
        require(registry.sessions.count == 2 && created.sessions.count == 1,
                "the registry holds the new window's session")
        guard let opened = created.sessions.first else {
            fatalError("FAIL: the sidebar drop created no session")
        }
        require(opened.state.tabs.count == 1 && opened.state.document?.url?.path == b.path,
                "the new window opens the dropped document (tabs: \(opened.state.tabs.count), "
                    + "document: \(opened.state.document?.url?.path ?? "nil"), "
                    + "expected: \(b.path), page-edit session: "
                    + "\(opened.state.pageEditSessionActive))")
        require(source.state.tabs.count == tabsBefore
                && source.state.document?.url?.path == a.path,
                "the window the file was dropped on is not replaced by the drop")
        require(source.opener.newWindowDropHint == nil,
                "the drop cancels the sidebar highlight")
        require(registry.pendingNewWindowCount == 0 && registry.pendingCount == 0,
                "nothing is left waiting for a window")

        // Several files in one drop all arrive, in order.
        let second = CreatedReaderSessions()
        registry.newWindow = {
            let state = AppState(engine: try! RustEngine())
            state.setViewportSize(CGSize(width: 700, height: 500))
            let session = ReaderSession(state: state, registry: registry)
            second.sessions.append(session)
            registry.register(session)
        }
        require(source.opener.acceptNewWindowDrop([a, b]),
                "a plural sidebar drop asks for a new window")
        guard let plural = second.sessions.first else {
            fatalError("FAIL: the plural sidebar drop created no session")
        }
        require(plural.state.tabs.count == 2 && plural.state.document?.url?.path == b.path,
                "each file in a plural sidebar drop gets a tab in the new window")

        // A non-PDF is refused with a reason, no window is made, and the source is untouched.
        let notes = a.deletingLastPathComponent().appendingPathComponent("sidebar-notes.txt")
        try Data("Just some notes, not a PDF.\n".utf8).write(to: notes)
        let windowsBefore = registry.sessions.count
        let tabsOnSource = source.state.tabs.count
        require(!source.opener.acceptNewWindowDrop([notes]),
                "a non-PDF dropped on the sidebar is refused")
        require(registry.sessions.count == windowsBefore && source.state.tabs.count == tabsOnSource,
                "a refused sidebar drop creates no window and changes nothing")
        require(source.state.lastError?.contains("PDF") == true,
                "the sidebar refusal says why: \(source.state.lastError ?? "no error")")
        source.state.lastError = nil

        // The canvas keeps its old meaning: the same drag on the canvas opens a tab here.
        let canvasState = AppState(engine: try RustEngine())
        canvasState.setViewportSize(CGSize(width: 700, height: 500))
        let canvasOpener = DocumentOpenCoordinator(state: canvasState)
        let canvas = MetalCanvasView(frame: NSRect(x: 0, y: 0, width: 700, height: 500))
        canvasOpener.connect(canvas)
        let drag = CheckDraggingInfo(pasteboard: CheckPasteboard.files([a, b]))
        require(canvas.draggingEntered(drag) == .copy, "the canvas still accepts a file drag")
        require(canvas.performDragOperation(drag), "the canvas still handles the drop")
        try await eventually("a canvas drop still opens one tab per document in the current window") {
            canvasState.tabs.count == 2 && canvasState.document?.url?.path == b.path
        }
        require(canvasOpener.dropHint == nil && canvasOpener.newWindowDropHint == nil,
                "the canvas drop leaves no highlight behind")
    }

    // MARK: Existing drop hardening (kept, not reimplemented)

    @MainActor private static func existingDropHardeningChecks(a: URL, b: URL) async throws {
        // The checks that already covered this path live in `DocumentOpeningChecks`; these two
        // assert the properties the task calls out, so a regression is caught even if the older
        // suite is edited.
        let state = AppState(engine: try RustEngine())
        state.setViewportSize(CGSize(width: 700, height: 500))
        let opener = DocumentOpenCoordinator(state: state)
        let canvas = MetalCanvasView(frame: NSRect(x: 0, y: 0, width: 700, height: 500))
        opener.connect(canvas)

        let twoPDFs = CheckDraggingInfo(pasteboard: CheckPasteboard.files([a, b]))
        require(canvas.draggingEntered(twoPDFs) == .copy,
                "a drag carrying two PDFs hovers as acceptable")
        require(opener.dropHint?.kind == .acceptable,
                "the hover hint promises the two documents")
        require(canvas.performDragOperation(twoPDFs), "the two-file drop is handled")
        try await eventually("a dropped file list of two PDFs opens two tabs; the last is on screen") {
            state.tabs.count == 2 && state.document?.url?.path == b.path
        }

        let notes = a.deletingLastPathComponent().appendingPathComponent("drop-notes.txt")
        try Data("Not a PDF.\n".utf8).write(to: notes)
        let tabsBefore = state.tabs.count
        let documentBefore = state.document?.id
        let openRequestsBefore = state.openRequestCount
        require(!canvas.performDragOperation(
            CheckDraggingInfo(pasteboard: CheckPasteboard.files([notes]))
        ), "a dropped non-PDF is refused")
        require(state.tabs.count == tabsBefore && state.document?.id == documentBefore,
                "a refused drop changes nothing")
        require(state.lastError?.contains("PDF") == true,
                "the refusal is readable: \(state.lastError ?? "no error")")
        require(state.openRequestCount == openRequestsBefore,
                "a refused drop never reaches the engine")
    }
}

/// Collects sessions a check's injected `newWindow` closure registers.
@MainActor
private final class CreatedReaderSessions {
    var sessions: [ReaderSession] = []
}
