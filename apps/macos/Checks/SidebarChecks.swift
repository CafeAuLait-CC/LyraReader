@testable import LyraReaderKit
import Foundation

extension ReaderChecks {
    /// Read real PDF hierarchy, then exercise disclosure without inventing chapter numbers.
    @MainActor static func outlineNavigationChecks(url: URL) async throws {
        let state = AppState(engine: try RustEngine())
        state.setViewportSize(CGSize(width: 700, height: 260))
        require(state.open(url: url), "the outline fixture opens")
        try await eventually("the three-level outline is read", { state.outline.count == 8 })
        let rows = OutlineNavigation.rows(for: state.outline)
        require(rows.map(\.depth) == [0, 1, 2, 0, 1, 2, 1, 0], "PDF outline nesting survives the backend")
        require(rows.map(\.entry.title) == ["Chapter One", "Background", "Prior work", "Chapter Two",
                                               "Method", "Detail", "Setup", "Chapter Three"],
                "outline titles remain exactly as supplied by the PDF")
        require(rows[3].entry.page == nil && rows[4].parentID == 3,
                "a heading without a page keeps its children")
        require(OutlineNavigation.visibleRows(rows, expanded: []).map(\.id) == [0, 3, 7],
                "the default outline shows only first-level headings")
        require(OutlineNavigation.visibleRows(rows, expanded: [0]).map(\.id) == [0, 1, 3, 7],
                "expanding a root shows its immediate children only")
        require(OutlineNavigation.visibleRows(rows, expanded: [0, 1]).map(\.id) == [0, 1, 2, 3, 7],
                "a second disclosure expands the next level independently")
        require(OutlineNavigation.visibleRows(rows, expanded: [1]).map(\.id) == [0, 3, 7],
                "collapsing a parent hides every descendant")
        require(OutlineNavigation.visibleActiveRow(2, rows: rows,
                    visible: OutlineNavigation.visibleRows(rows, expanded: [])) == 0,
                "a hidden current subsection highlights its visible root without expanding it")
        require(OutlineNavigation.visibleActiveRow(2, rows: rows,
                    visible: OutlineNavigation.visibleRows(rows, expanded: [0])) == 1,
                "current-section feedback uses the nearest visible ancestor")

        let positioned = url.deletingLastPathComponent().appendingPathComponent("outline-positions.pdf")
        require(state.open(url: positioned), "the positioned outline fixture opens")
        try await eventually("positioned destinations reach the shell", { state.outline.count == 6 })
        let positionedRows = OutlineNavigation.rows(for: state.outline)
        require(OutlineNavigation.activeRow(in: positionedRows, page: 0, yPt: 0) == 0,
                "the first section is highlighted before its heading reaches the viewport edge")
        require(state.outline[1].title == "1 Introduction" && state.outline[1].yPt == 192,
                "original chapter numbering and /XYZ page-local height are preserved")
        require(state.outline[2].yPt == 342 && state.outline[3].yPt == 492,
                "nested headings on one page retain distinct destinations")
        require(state.outline.last?.yPt == nil, "page-only destinations have no invented height")
        func active() -> Int? {
            let point = state.outlineReadingPosition
            return OutlineNavigation.activeRow(in: positionedRows, page: point.page, yPt: point.yPt)
        }
        state.scroll(byScreenPoints: 210 * state.zoomFactor)
        require(active() == 1, "PDF scrolling highlights Introduction at its actual page position")
        state.scroll(byScreenPoints: 160 * state.zoomFactor)
        require(active() == 2, "scrolling within the same page advances to Motivation")
        state.scroll(byScreenPoints: 160 * state.zoomFactor)
        require(active() == 3, "scrolling further advances to the third-level heading")
        state.scroll(byScreenPoints: -330 * state.zoomFactor)
        require(active() == 1, "scrolling backwards restores the earlier section highlight")
        require(OutlineNavigation.visibleRows(positionedRows, expanded: []).count == 3,
                "tracking reading progress never expands a collapsed branch")
        state.gotoOutlineEntry(state.outline[2])
        require(abs(state.outlineReadingPosition.yPt - state.documentInsetPt - 342) < 3,
                "clicking an outline target lands at the heading, not just the page top")
        print("Outline hierarchy and live-position checks passed")
    }

    /// `/IRT` replies on a committed fixture: nesting, cross-page replies, a hidden parent, an
    /// empty reply and a malformed cycle. The model is the same one the sidebar renders.
    @MainActor static func annotationReplyChecks(url: URL) async throws {
        guard FileManager.default.fileExists(atPath: url.path) else {
            print("INFO: skipping reply checks (no reply fixture at \(url.path))")
            return
        }
        let state = AppState(engine: try RustEngine())
        state.setViewportSize(CGSize(width: 700, height: 500))
        state.open(url: url)
        try await eventually("the reply fixture's annotations are read", {
            state.documentAnnotations.count == 11 || state.documentAnnotationsError != nil
        })
        require(state.documentAnnotationsError == nil, "reading /IRT annotations does not fail")
        require(state.documentAnnotations.filter(\.isReply).count == 8,
                "all eight /IRT annotations carry isReply")

        let panel = AnnotationPanelModel.build(from: state.documentAnnotations)
        require(panel.sections.count == 2, "one disclosure group per page with a thread")
        require(panel.replyCount == 8 && panel.nestedReplyCount == 4
                    && panel.orphanedReplyCount == 4,
                "eight replies: four nested, four orphaned ("
                    + "\(panel.nestedReplyCount) nested, \(panel.orphanedReplyCount) orphaned)")

        let first = panel.sections[0]
        require(first.page == 0 && first.annotationCount == 5,
                "page 1 has the parent, three replies and the cross-page reply")
        require(first.title == "Page 1 · 5 annotations", "the group label carries the count")
        require(first.rows.map(\.annotation.id) == [
            "nm:parent-highlight", "nm:reply-one", "nm:reply-two", "nm:reply-empty",
            "nm:reply-cross-page",
        ], "replies are nested directly under their parent, in document order")
        require(first.rows.map(\.depth) == [0, 1, 2, 1, 1],
                "a reply to a reply is one level deeper, got \(first.rows.map(\.depth))")
        require(first.rows[2].annotation.author == "Reviewer C",
                "a reply carries its author")
        require(first.rows[2].replyDate == "2024-01-02 03:20",
                "a reply carries its formatted /M date, got \(first.rows[2].replyDate ?? "nil")")
        require(first.rows[2].annotation.contents == "Second-level reply, answering the first reply.",
                "a reply carries its own text")
        require(first.rows[3].annotation.contents == nil,
                "a hidden reply with no text is still part of the thread")
        require(first.rows[4].annotation.page == 1 && first.rows[4].showsPage,
                "a cross-page reply stays in its parent's group and says which page it is on")

        let second = panel.sections[1]
        require(second.page == 1 && second.annotationCount == 5,
                "page 2 has its own note and the replies that could not be nested")
        require(second.rows.map(\.annotation.id) == [
            "nm:parent-note", "nm:reply-to-hidden", "nm:cycle-a", "nm:cycle-b",
            "nm:reply-to-link",
        ], "orphaned replies are shown, not dropped")
        require(second.rows[1].orphanReason == .parentHidden(page: 1),
                "a reply under a hidden parent says the parent is hidden")
        require(second.rows[2].orphanReason == .cycle && second.rows[3].orphanReason == .cycle,
                "a two-annotation cycle is broken and both replies stay visible")
        require(second.rows[4].orphanReason == .parentMissing,
                "a reply to a skipped /Link says its parent is not in the list")

        // The existing row action is still the way a reply opens its page.
        let crossPage = first.rows[4].annotation
        state.jump(toDocumentAnnotation: crossPage)
        require(state.selectedDocumentAnnotationID == "nm:reply-cross-page",
                "clicking a reply row selects that reply")
    }

    /// The sidebar's raster request must burn in the PDF's annotations; the canvas's plain
    /// request must not. The appearance-stream fixture carries a yellow highlight, which the
    /// page's black text and blue border cannot produce.
    @MainActor static func thumbnailAnnotationChecks(url: URL) async throws {
        guard FileManager.default.fileExists(atPath: url.path) else {
            print("INFO: skipping annotated thumbnail check (no fixture at \(url.path))")
            return
        }
        let state = AppState(engine: try RustEngine())
        state.setViewportSize(CGSize(width: 700, height: 500))
        state.open(url: url)
        try await eventually("the annotated thumbnail is rasterized", {
            state.thumbnails[0] != nil
        })
        guard let thumbnail = state.thumbnails[0] else {
            fatalError("FAIL: the thumbnail left the frame it was just seen in")
        }
        let width = thumbnail.pixelWidth
        var yellow = 0
        for offset in stride(from: 0, to: thumbnail.bgra.count, by: 4) {
            let blue = thumbnail.bgra[offset]
            let green = thumbnail.bgra[offset + 1]
            let red = thumbnail.bgra[offset + 2]
            if red > 180 && green > 180 && blue < 150 {
                yellow += 1
            }
        }
        require(width > 0 && yellow > 50,
                "the thumbnail carries the file's yellow highlight (\(yellow) px of \(width) wide)")

        // The canvas path is deliberately unchanged: a plain page raster has no yellow mark.
        let plain = try await state.engine.renderPage(0, scale: CGFloat(width) / 595.0)
        var plainYellow = 0
        for offset in stride(from: 0, to: plain.bgra.count, by: 4) {
            let blue = plain.bgra[offset]
            let green = plain.bgra[offset + 1]
            let red = plain.bgra[offset + 2]
            if red > 180 && green > 180 && blue < 150 {
                plainYellow += 1
            }
        }
        require(plainYellow < yellow / 4,
                "the canvas raster stays annotation-free (\(plainYellow) yellow px)")
    }
}
