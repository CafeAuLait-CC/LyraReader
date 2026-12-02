import AppKit
@testable import LyraReaderKit

extension ReaderChecks {
    @MainActor static func pdfPointerChecks(root: URL) async throws {
        func opened(_ name: String) throws -> (AppState, RustEngine) {
            let engine = try RustEngine()
            let state = AppState(engine: engine, preferFullPageRasters: false)
            state.setViewportSize(CGSize(width: 1200, height: 1600))
            require(state.open(url: root.appendingPathComponent("tests/fixtures/\(name).pdf")),
                    "\(name) pointer fixture opens")
            return (state, engine)
        }
        func target(_ box: CGRect, page: Int, state: AppState, label: String) async throws -> CGRect {
            state.gotoPage(page)
            guard let placement = state.canvasPageSegments.first(where: { $0.index == page }) else {
                fail("FAIL: \(label) has no visible page")
            }
            let content = box.offsetBy(dx: placement.leftPt, dy: placement.topPt - placement.sourceTopPt)
            try await eventually("\(label) registers its cached pointing-hand target", {
                state.pdfClickTargetRects.contains { $0.contains(CGPoint(x: content.midX, y: content.midY)) }
            })
            require(state.referencePreview == nil && state.openDocumentNoteID == nil && state.selection == nil,
                    "hover target discovery has no preview, navigation or selection side effects")
            return content
        }
        let (citations, citationEngine) = try opened("numeric-citations")
        let citation = try await citationEngine.citations(0).first!
        let citationRect = try await target(CGRect(x: citation.xPt, y: citation.yPt,
                                                   width: citation.widthPt, height: citation.heightPt),
                                            page: 0, state: citations, label: "citation")
        let canvas = MetalCanvasView(frame: CGRect(x: 0, y: 0, width: 1200, height: 600))
        canvas.configurePageBookmarks(state: citations)
        canvas.contentWidthPt = citations.contentWidthPt
        canvas.zoom = 1.5
        canvas.scrollYPt = citationRect.midY - 150
        let x = max(0, (1200 - canvas.contentWidthPt * 1.5) / 2) + citationRect.midX * 1.5
        let y = 600 - 150 * 1.5
        require(canvas.pointingHandRects.contains { $0.contains(CGPoint(x: x, y: y)) },
                "pointing-hand geometry follows zoom, horizontal centering and scroll")
        require(!canvas.pointingHandRects.contains { $0.contains(CGPoint(x: 2, y: 2)) },
                "blank canvas space retains its normal cursor")
        canvas.annotationTool = .pen
        require(canvas.pointingHandRects.isEmpty, "drawing mode does not advertise citation clicks")
        canvas.annotationTool = .select
        canvas.regionSelectionArmed = true
        require(canvas.pointingHandRects.isEmpty, "region selection retains its crosshair")
        canvas.regionSelectionArmed = false
        canvas.fillSignPlacementPending = true
        require(canvas.pointingHandRects.isEmpty, "Fill & Sign placement owns its pointer")
        canvas.fillSignPlacementPending = false
        canvas.scrollYPt = 100_000
        require(canvas.pointingHandRects.isEmpty, "scrolling away removes offscreen cursor rectangles")
        citations.contentEditEnabled = true
        require(citations.pdfClickTargetRects.isEmpty, "content editing suppresses reading click targets")

        let (linked, linkEngine) = try opened("link-borders")
        let links = try await linkEngine.links(0)
        require(!links.isEmpty, "link fixture contains clickable PDF links")
        for link in links {
            _ = try await target(CGRect(x: link.xPt, y: link.yPt, width: link.widthPt, height: link.heightPt),
                                 page: 0, state: linked, label: "PDF link")
        }
        let (mentions, mentionEngine) = try opened("cross-references")
        let found = try await mentionEngine.captionMentions(page: 0)
        require(!found.isEmpty, "mention fixture contains figure or table references")
        for mention in found {
            _ = try await target(CGRect(x: mention.xPt, y: mention.yPt, width: mention.widthPt, height: mention.heightPt),
                                 page: 0, state: mentions, label: mention.title)
        }
        let (notes, _) = try opened("annotated-notes")
        try await eventually("note marker geometry loads", {
            notes.documentAnnotations.contains { $0.drawing == .noteIcon && $0.visible }
        })
        let note = notes.documentAnnotations.first { $0.drawing == .noteIcon && $0.visible }!
        let box = note.boxes.first!
        _ = try await target(CGRect(x: box.xPt, y: box.yPt, width: box.widthPt, height: box.heightPt),
                             page: note.page, state: notes, label: "note icon")
        print("PDF clickable-target and cursor geometry checks passed")
    }
}
