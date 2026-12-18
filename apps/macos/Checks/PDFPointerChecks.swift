import AppKit
@testable import LyraReaderKit

extension ReaderChecks {
    @MainActor private static func wordBoundaryChecks() {
        let string = "📚 cafe\u{301},中文 don't"
        let chars = string.unicodeScalars.enumerated().map { index, scalar in
            TextChar(unicode: scalar.value, xPt: CGFloat(index * 10), yPt: 0, widthPt: 10, heightPt: 12)
        }
        let page = TextPage(page: 0, chars: chars, text: string, hasUnicodeMapError: false)
        func word(_ index: Int) -> String? {
            page.wordRange(at: CGPoint(x: index * 10 + 5, y: 6)).map { page.string(in: $0) }
        }
        require(word(3) == "café" && word(6) == "café", "accented words preserve PDF scalar offsets")
        require(word(8) == "中" && word(9) == "文", "double-click selects one Han character")
        require(word(13) == "don't", "an internal apostrophe belongs to its word")
        require(word(1) == nil && word(60) == nil, "spaces and margins do not snap to words")
    }

    @MainActor static func pdfPointerChecks(root: URL) async throws {
        wordBoundaryChecks()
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
        let (reader, engine) = try opened("text-page")
        let page = try await engine.textPage(0)
        let frame = reader.canvasPageSegments.first!
        let glyph = page.chars.first { $0.unicode == 113 }! // q in "quick"
        let point = CGPoint(x: frame.leftPt + glyph.xPt + glyph.widthPt / 2,
                            y: frame.topPt + glyph.yPt + glyph.heightPt / 2)
        let canvas = MetalCanvasView(frame: CGRect(x: 0, y: 0, width: 700, height: 600))
        canvas.configurePageBookmarks(state: reader)
        canvas.contentWidthPt = reader.contentWidthPt
        canvas.zoom = 1.25
        canvas.scrollYPt = point.y - 100
        canvas.onTextDoubleClick = { reader.selectWord(at: $0) }
        canvas.onAnnotationDoubleClick = { reader.beginEditingTextBox(atContentPoint: $0) }
        canvas.onPointerUp = { reader.endPointerInteraction(at: $0, wasClick: $1) }
        let location = CGPoint(x: point.x * 1.25,
                               y: 600 - 100 * 1.25)
        try await eventually("the I-beam follows text at a non-default zoom and scroll offset") {
            canvas.textCursorRects(excluding: canvas.pointingHandRects).contains { $0.contains(location) }
        }
        func click(_ count: Int, at target: CGPoint) {
            for type in [NSEvent.EventType.leftMouseDown, .leftMouseUp] {
                let event = NSEvent.mouseEvent(with: type, location: target,
                    modifierFlags: [], timestamp: 0, windowNumber: 0, context: nil,
                    eventNumber: 0, clickCount: count, pressure: 1)!
                if type == .leftMouseDown { canvas.mouseDown(with: event) }
                else { canvas.mouseUp(with: event) }
            }
        }
        click(1, at: location)
        require(reader.selection == nil, "one click still leaves ordinary text unselected")
        click(2, at: location)
        require(reader.selectedPassageText == "quick"
                && CanvasContextMenu.items(state: reader, at: point).contains { $0.action == .lookUpSelection },
                "double-click selects a whole word through mouse-up and makes Look Up available (\(reader.selectedPassageText ?? "nil"))")
        let margin = CGPoint(x: 10, y: location.y)
        click(1, at: margin)
        click(2, at: margin)
        require(reader.selection == nil && !canvas.textCursorRects(excluding: []).contains { $0.contains(margin) },
                "double-click in a margin does not snap to nearby text")
        let (citations, citationEngine) = try opened("numeric-citations")
        let citation = try await citationEngine.citations(0).first!
        let citationRect = try await target(CGRect(x: citation.xPt, y: citation.yPt,
                                                   width: citation.widthPt, height: citation.heightPt),
                                            page: 0, state: citations, label: "citation")
        canvas.setFrameSize(CGSize(width: 1200, height: 600))
        canvas.configurePageBookmarks(state: citations)
        canvas.contentWidthPt = citations.contentWidthPt
        canvas.zoom = 1.5
        canvas.scrollYPt = citationRect.midY - 150
        let x = max(0, (1200 - canvas.contentWidthPt * 1.5) / 2) + citationRect.midX * 1.5
        let y = 600 - 150 * 1.5
        require(canvas.pointingHandRects.contains { $0.contains(CGPoint(x: x, y: y)) },
                "pointing-hand geometry follows zoom, horizontal centering and scroll")
        try await eventually("the text layer loads underneath the citation") { citations.hasTextLayer(0) }
        let textRects = canvas.textCursorRects(excluding: canvas.pointingHandRects)
        require(!textRects.isEmpty && !textRects.contains { $0.contains(CGPoint(x: x, y: y)) },
                "click targets retain the hand cursor over text")
        require(!canvas.pointingHandRects.contains { $0.contains(CGPoint(x: 2, y: 2)) },
                "blank canvas space retains its normal cursor")
        canvas.annotationTool = .pen
        require(canvas.textCursorRects(excluding: []).isEmpty, "a drawing tool suppresses the I-beam")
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
