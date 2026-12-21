import AppKit
import Foundation
import LyraReaderBindings
import LyraReaderKit

/// Equivalence and regression evidence for the thumbnail page-selection policy.
///
/// The policy used to live in `AppState.selectPage` and `AppState.selectedPageIndices`. It now
/// lives in `lyra-reader-session` and reaches the shell through typed UniFFI functions. This
/// suite freezes the pre-change behaviour captured from `7e2549a3` before the switch:
///
/// * plain click replaces and anchors; shift unions anchor…page both directions and keeps the
///   anchor; command toggles and always moves the anchor; shift without an anchor replaces;
///   clear empties the selection and its anchor;
/// * `selectedPageIndices` filters stale entries, sorted, and falls back to the clamped current
///   page (1-based) when nothing survives; a document with no pages has no targets;
/// * a tab switch restores the in-memory selection and anchor;
/// * delete/move/insert and their undo produce the frozen selection and anchor;
/// * direct FFI boundary inputs (zero pages, both ends, `clicked == page_count`, a stale anchor)
///   sanitize instead of refusing, and no page-count cap is applied.
///
/// One rule intentionally differs from the old shell: after a page-edit remap, the anchor is the
/// **lowest selected page**. Master used `Set.first`, whose value is Swift hash-seed dependent for
/// two or more pages; the freeze run on `7e2549a3` recorded `11` for the 12-page `0...11`
/// selection, while the shared rule returns `0`. Single-page and empty selections are unchanged.
extension ReaderChecks {
    @MainActor
    static func pageSelectionChecks(root: URL) async throws {
        let fileManager = FileManager.default
        let scratch = fileManager.temporaryDirectory
            .appendingPathComponent("lyra-page-selection-\(UUID())")
        try fileManager.createDirectory(at: scratch, withIntermediateDirectories: true)
        defer { try? fileManager.removeItem(at: scratch) }
        let previousCache = DocumentEditCache.rootOverride
        DocumentEditCache.rootOverride = scratch.appendingPathComponent("cache")
        defer { DocumentEditCache.rootOverride = previousCache }

        func copyFixture(_ name: String, to fileName: String) throws -> URL {
            let destination = scratch.appendingPathComponent(fileName)
            try fileManager.copyItem(
                at: root.appendingPathComponent("tests/fixtures/\(name)"), to: destination)
            return destination
        }
        func check(
            _ state: AppState, _ selection: [Int], _ anchor: Int?, _ message: String
        ) {
            require(state.pageSelection == Set(selection),
                    "\(message): selection is \(selection), got \(state.pageSelection.sorted())")
            require(state.pageSelectionAnchorForChecks == anchor,
                    "\(message): anchor is \(anchor.map(String.init) ?? "nil"), "
                    + "got \(state.pageSelectionAnchorForChecks.map(String.init) ?? "nil")")
        }
        func wait(
            _ message: String, _ condition: () -> Bool
        ) async throws {
            for _ in 0..<400 {
                if condition() { return }
                try await Task.sleep(for: .milliseconds(25))
            }
            fail("TIMEOUT: \(message)")
        }

        let three = try copyFixture("multipage.pdf", to: "three.pdf")
        let state = AppState(engine: try RustEngine())
        require(state.open(url: three), "page-selection fixture opens")
        require(state.document?.pageCount == 3, "page-selection fixture has three pages")

        state.pageOverviewVisible = true
        check(state, [0], 0, "overview starts with the current page selected")
        state.clearPageSelection()
        require(state.selectedPageIndices.isEmpty && !state.canEditPageTarget
                && !state.canDeletePageTarget && !state.canExtractPageTarget,
                "a cleared overview cannot act on the current page")
        state.pageOverviewVisible = false
        require(state.selectedPageIndices == [0], "reading commands retain their current-page fallback")

        // ── plain / shift / command transitions ───────────────────────────────
        state.clearPageSelection()
        check(state, [], nil, "clear empties the selection and the anchor")

        state.selectPage(1, extending: false, toggling: false)
        check(state, [1], 1, "a plain click replaces the selection and anchors on the page")

        state.selectPage(2, extending: true, toggling: false)
        check(state, [1, 2], 1, "a forward shift-click unions anchor…page and keeps the anchor")

        state.selectPage(0, extending: true, toggling: false)
        check(state, [0, 1, 2], 1, "a backward shift-click unions page…anchor and keeps the anchor")

        state.selectPage(2, extending: false, toggling: false)
        check(state, [2], 2, "a plain click after a range replaces it")

        state.selectPage(0, extending: true, toggling: false)
        check(state, [0, 1, 2], 2, "a shift-click from a plain-click anchor extends toward it")

        state.selectPage(0, extending: false, toggling: true)
        check(state, [1, 2], 0, "a command-click removes the page and moves the anchor to it")

        state.selectPage(2, extending: true, toggling: false)
        check(state, [0, 1, 2], 0,
              "a shift after command-remove extends from the removed page's anchor")

        state.selectPage(2, extending: false, toggling: true)
        check(state, [0, 1], 2, "removing the other end keeps that page as the anchor")

        state.selectPage(0, extending: true, toggling: false)
        check(state, [0, 1, 2], 2, "the removed end still anchors the next shift-click")

        state.clearPageSelection()
        state.selectPage(1, extending: true, toggling: false)
        check(state, [1], 1, "a shift-click without an anchor replaces the selection")

        state.selectPage(0, extending: false, toggling: true)
        check(state, [0, 1], 0, "a command-add inserts a non-contiguous page and moves the anchor")

        state.selectPage(1, extending: true, toggling: false)
        check(state, [0, 1], 0, "extending from the new anchor keeps the existing union")

        // Both modifier results forwarded at once keep the shell's `selectPage` precedence:
        // extend first when an anchor exists, otherwise toggle.
        state.clearPageSelection()
        state.selectPage(0, extending: true, toggling: true)
        check(state, [0], 0, "shift+command without an anchor falls through to toggle")
        state.selectPage(2, extending: true, toggling: true)
        check(state, [0, 1, 2], 0, "shift+command with an anchor extends")

        // ── the thumbnail entry point's modifier mapping ──────────────────────
        state.clearPageSelection()
        state.handleThumbnailClick(0, modifiers: [])
        check(state, [0], 0, "a plain thumbnail click selects and anchors the page")
        state.handleThumbnailClick(2, modifiers: [.shift])
        check(state, [0, 1, 2], 0, "a shift thumbnail click extends from the anchor")
        state.handleThumbnailClick(0, modifiers: [.shift, .command])
        check(state, [0, 1, 2], 0, "shift+command on a thumbnail keeps the shift branch")
        state.handleThumbnailClick(1, modifiers: [.command])
        check(state, [0, 2], 1, "a command thumbnail click toggles and moves the anchor")

        // ── filtered page targets and the clamped fallback ────────────────────
        state.clearPageSelection()
        state.currentPage = 1
        require(state.selectedPageIndices == [0], "no selection falls back to the current page")
        state.currentPage = 3
        require(state.selectedPageIndices == [2], "the fallback is the current page's 0-based index")
        state.currentPage = 9
        require(state.selectedPageIndices == [2], "an out-of-range current page clamps to the last page")
        state.currentPage = 0
        require(state.selectedPageIndices == [0], "a current page below one clamps to the first page")
        state.currentPage = 1
        state.selectPage(0, extending: false, toggling: false)
        state.selectPage(2, extending: true, toggling: false)
        require(state.selectedPageIndices == [0, 1, 2],
                "a selection overrides the current-page fallback")

        let documentless = AppState(engine: try RustEngine())
        require(documentless.selectedPageIndices.isEmpty,
                "a documentless state has no page targets")

        // The policy's own stale/fallback cases, called at the boundary the shell uses.
        require(LyraReaderBindings.selectedPageIndices(
                    pageCount: 0, currentPage: 1, selection: []) == [],
                "a zero-page document has no targets")
        require(LyraReaderBindings.selectedPageIndices(
                    pageCount: 3, currentPage: 0, selection: [9]) == [0],
                "a zero current page clamps into the document")
        require(LyraReaderBindings.selectedPageIndices(
                    pageCount: 3, currentPage: 2, selection: [2, 0, 2, 9]) == [0, 2],
                "stale and duplicate pages are filtered, sorted and kept")

        // ── tab snapshot/restore keeps the published shape ────────────────────
        let tabA = try copyFixture("multipage.pdf", to: "tab-a.pdf")
        let tabB = try copyFixture("text-page.pdf", to: "tab-b.pdf")
        let tabs = AppState(engine: try RustEngine())
        require(tabs.newTab(url: tabA), "the first tab opens")
        tabs.selectPage(1, extending: false, toggling: false)
        tabs.selectPage(2, extending: true, toggling: false)
        check(tabs, [1, 2], 1, "the first tab's selection is set")
        require(tabs.newTab(url: tabB), "the second tab opens")
        check(tabs, [], nil, "a newly opened tab starts with no selection")
        tabs.selectTab(0)
        check(tabs, [1, 2], 1, "switching back restores the selection and anchor")
        tabs.selectTab(1)
        check(tabs, [], nil, "switching away again restores the empty selection")
        tabs.selectTab(0)
        check(tabs, [1, 2], 1, "the snapshot round-trips through a second switch")
        tabs.closeTab(1)
        tabs.closeTab(0)

        // ── page-edit remap freeze (captured from 7e2549a3) ──────────────────
        let edits = AppState(engine: try RustEngine())
        let edited = try copyFixture("multipage.pdf", to: "edited.pdf")
        require(edits.open(url: edited), "the page-edit fixture opens")
        require(edits.document?.pageCount == 3, "the page-edit fixture has three pages")

        func settle(_ message: String) async throws {
            try await wait(message) { !edits.pageEditBusy }
        }
        func settleUndo(_ message: String) async throws {
            try await wait(message) {
                !edits.pageEditBusy && edits.pageEditPendingOperations.isEmpty
            }
        }
        func restoreOriginal(_ message: String) async throws {
            edits.discardPageEdits()
            try await wait(message) {
                !edits.pageEditBusy && edits.document?.pageCount == 3
            }
        }

        edits.selectPage(0, extending: false, toggling: false)
        let deleted = await edits.applyPageEditOperation(
            .delete(pages: [0]), label: "Delete page 1")
        require(deleted,
                "deleting the selected page stages a revision")
        try await settle("the delete settles")
        check(edits, [], nil, "a deleted selected page disappears and leaves no anchor")
        require(edits.selectedPageIndices == [0],
                "after deleting the only selected page, the fallback is the current page")
        edits.undoPageEdit()
        try await settleUndo("the delete undo settles")
        check(edits, [0], 0, "undo restores the deleted page's selection and anchor")
        try await restoreOriginal("the delete fixture returns to three pages")

        edits.selectPage(1, extending: false, toggling: false)
        let moved = await edits.applyPageEditOperation(
            .move(pages: [1], destination: 0), label: "Move page 2 to the front")
        require(moved,
                "moving the selected page stages a revision")
        try await settle("the move settles")
        check(edits, [0], 0, "moving page 2 to the front remaps the selection to its landing page")
        edits.undoPageEdit()
        try await settleUndo("the move undo settles")
        check(edits, [1], 1, "undo restores the moved page's selection and anchor")
        try await restoreOriginal("the move fixture returns to three pages")

        edits.selectPage(0, extending: false, toggling: false)
        let inserted = await edits.applyPageEditOperation(
            .insertBlank(index: 1), label: "Insert a blank page before page 2")
        require(inserted,
                "inserting a blank page stages a revision")
        try await settle("the insert settles")
        check(edits, [1], 1, "an inserted blank page becomes the selection and anchor")
        edits.undoPageEdit()
        try await settleUndo("the insert undo settles")
        check(edits, [0], 0, "undo restores the selection and anchor from before the insert")
        try await restoreOriginal("the insert fixture returns to three pages")

        // ── the intentional deterministic multi-page remap anchor ────────────
        let twelveURL = try await makeTwelvePageFixture(root: root, scratch: scratch)
        let twelve = AppState(engine: try RustEngine())
        require(twelve.open(url: twelveURL), "the twelve-page fixture opens")
        require(twelve.document?.pageCount == 12, "the twelve-page fixture has twelve pages")
        twelve.selectPage(0, extending: false, toggling: false)
        twelve.selectPage(11, extending: true, toggling: false)
        require(twelve.pageSelection.count == 12 && twelve.pageSelectionAnchorForChecks == 0,
                "the twelve-page selection starts anchored at page 1")
        let rotated = await twelve.applyPageEditOperation(
            .rotate(pages: [0], quarterTurns: 1), label: "Rotate page 1")
        require(rotated,
                "the twelve-page rotation stages a revision")
        try await wait("the twelve-page rotation settles") { !twelve.pageEditBusy }
        require(twelve.pageSelection.count == 12,
                "the rotation keeps every selected page")
        require(twelve.pageSelectionAnchorForChecks == 0,
                "a multi-page remap anchors at the lowest selected page, not Set.first")
        require(twelve.selectedPageIndices.first == 0,
                "the remapped page targets still start at the lowest selected page")
        twelve.discardPageEdits()

        // ── direct FFI boundary cases sanitize rather than refuse ────────────
        let empty = updatePageSelection(
            pageCount: 0, clickedPage: 0,
            selection: PageSelectionRecord(pages: [0, 1], anchor: 0),
            extend: false, toggle: false)
        require(empty.pages.isEmpty && empty.anchor == nil,
                "zero pages returns an empty selection without refusing the click")

        let first = updatePageSelection(
            pageCount: 3, clickedPage: 0,
            selection: PageSelectionRecord(pages: [], anchor: nil),
            extend: false, toggle: false)
        require(first.pages == [0] && first.anchor == 0, "page 0 is a valid click target")
        let last = updatePageSelection(
            pageCount: 3, clickedPage: 2,
            selection: PageSelectionRecord(pages: [], anchor: nil),
            extend: false, toggle: false)
        require(last.pages == [2] && last.anchor == 2, "page_count - 1 is a valid click target")

        let atEnd = updatePageSelection(
            pageCount: 3, clickedPage: 3,
            selection: PageSelectionRecord(pages: [0, 3], anchor: 3),
            extend: true, toggle: true)
        require(atEnd.pages == [0] && atEnd.anchor == nil,
                "clicked == page_count changes no membership and sanitizes stale state")
        let pastEnd = updatePageSelection(
            pageCount: 3, clickedPage: UInt32.max,
            selection: PageSelectionRecord(pages: [1], anchor: 1),
            extend: true, toggle: false)
        require(pastEnd.pages == [1] && pastEnd.anchor == 1,
                "a clicked page past the end is a sanitized no-op, not an error")

        let staleAnchor = updatePageSelection(
            pageCount: 3, clickedPage: 1,
            selection: PageSelectionRecord(pages: [0, 2], anchor: 99),
            extend: true, toggle: false)
        require(staleAnchor.pages == [1] && staleAnchor.anchor == 1,
                "a stale anchor cannot extend; the click replaces like a shift without an anchor")

        let maxPage = updatePageSelection(
            pageCount: UInt32.max, clickedPage: UInt32.max - 1,
            selection: PageSelectionRecord(pages: [], anchor: nil),
            extend: false, toggle: false)
        require(maxPage.pages == [UInt32.max - 1] && maxPage.anchor == UInt32.max - 1,
                "the only page-count bound is the u32 type")

        require(postPageEditAnchor(selection: []) == nil,
                "an empty remapped selection has no anchor")
        require(postPageEditAnchor(selection: [3]) == 3,
                "a single-page remap keeps its page as the anchor")
        require(postPageEditAnchor(selection: [4, 0, 2]) == 0,
                "a multi-page remap anchors at the lowest selected page")
        require(postPageEditAnchor(selection: Array(0..<5)) == 0,
                "the lowest page, not hash order, anchors a 0..<5 selection")
    }

    /// Builds a 12-page fixture by appending blank pages through the engine, so the multi-page
    /// anchor check has a selection large enough for `Set.first` to be visibly hash-ordered.
    @MainActor
    private static func makeTwelvePageFixture(root: URL, scratch: URL) async throws -> URL {
        var current = scratch.appendingPathComponent("twelve-2.pdf")
        try FileManager.default.copyItem(
            at: root.appendingPathComponent("tests/fixtures/multipage.pdf"), to: current)
        for index in 3..<12 {
            let next = scratch.appendingPathComponent("twelve-\(index).pdf")
            let engine = try RustEngine()
            _ = try engine.openDocument(at: current)
            _ = try await engine.applyPageOperation(.insertBlank(index: index), to: next)
            current = next
        }
        return current
    }
}
