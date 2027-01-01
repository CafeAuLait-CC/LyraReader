import AppKit
import LyraReaderKit
import CoreGraphics
import Foundation

/// Cross-page and cross-column text selection on real fixtures.
///
/// The gesture goes through the same `AppState` entry points the canvas calls (`beginSelection`,
/// `extendSelection`, `endPointerInteraction`), so the ordering, margin exclusion and copy are
/// the production ones. The fixture `running-headers.pdf` has a repeated header/footer and
/// unique body lines; `two-column-body.pdf` has a real two-column body.
extension ReaderChecks {
    @MainActor static func crossPageSelectionChecks(root: URL) async throws {
        let fileManager = FileManager.default
        let scratch = fileManager.temporaryDirectory
            .appendingPathComponent("lyra-reader-cross-page-\(UUID())")
        try fileManager.createDirectory(at: scratch, withIntermediateDirectories: true)
        defer { try? fileManager.removeItem(at: scratch) }

        func copyFixture(_ source: URL, _ name: String) throws -> URL {
            let destination = scratch.appendingPathComponent(name)
            try fileManager.copyItem(at: source, to: destination)
            return destination
        }

        // Tall enough that all three pages are on screen: the check drives the real canvas
        // hit-testing path, which only sees visible pages (a headless run has no scroll gesture).
        let viewport = CGSize(width: 900, height: 6_000)
        let headers = try copyFixture(
            root.appendingPathComponent("tests/fixtures/running-headers.pdf"),
            "running-headers.pdf")
        let twoColumn = try copyFixture(
            root.appendingPathComponent("tests/fixtures/two-column-body.pdf"),
            "two-column-body.pdf")

        let state = AppState(engine: try RustEngine())
        state.setViewportSize(viewport)
        state.newTab(url: headers)
        require(
            state.document != nil,
            "the running-header fixture opens (\(state.lastError ?? state.statusMessage))")
        require(state.document?.pageCount == 3, "the running-header fixture has three pages")

        /// Poll a predicate the async loaders fill in, without a fixed sleep budget.
        func wait(_ predicate: () -> Bool, _ message: String) async throws {
            for _ in 0..<400 {
                if predicate() { return }
                try await Task.sleep(for: .milliseconds(10))
            }
            require(predicate(), message)
        }

        try await wait({
            (0..<3).allSatisfy { state.hasTextLayer($0) }
                && state.canvasPageFrames.contains { $0.index == 2 }
                && state.selectionMarginEvidence != "unprepared"
        }, "the three text layers and the margin model load")

        func placement(_ page: Int) -> PagePlacement {
            guard let frame = state.canvasPageFrames.first(where: { $0.index == page }) else {
                fatalError("FAIL: page \(page + 1) has no canvas frame")
            }
            return frame
        }
        func content(_ page: Int, _ local: CGPoint) -> CGPoint {
            let frame = placement(page)
            return CGPoint(x: frame.leftPt + local.x, y: frame.topPt + local.y)
        }
        func pageText(_ page: Int) async throws -> TextPage {
            try await state.engine.textPage(page)
        }
        func characterIndex(_ text: TextPage, containing needle: String) throws -> Int {
            var scalars: [Unicode.Scalar] = []
            scalars.reserveCapacity(text.chars.count)
            for character in text.chars {
                guard let scalar = Unicode.Scalar(character.unicode) else {
                    fatalError("FAIL: fixture text has an invalid scalar")
                }
                scalars.append(scalar)
            }
            // Compare scalars, not Characters: a CRLF pair is one Swift Character but two
            // characters in the text layer, so a Character distance would shift every index.
            let needleScalars = Array(needle.unicodeScalars)
            var found: Int?
            if scalars.count >= needleScalars.count {
                for start in 0...(scalars.count - needleScalars.count)
                where scalars[start..<start + needleScalars.count].elementsEqual(needleScalars) {
                    found = start
                    break
                }
            }
            guard let index = found else {
                fatalError("FAIL: fixture text does not contain \(needle)")
            }
            require(index < text.chars.count, "the character index is inside the page")
            return index
        }
        func lastCharacterIndex(_ text: TextPage, containing needle: String) throws -> Int {
            var scalars: [Unicode.Scalar] = []
            for character in text.chars {
                guard let scalar = Unicode.Scalar(character.unicode) else {
                    fatalError("FAIL: fixture text has an invalid scalar")
                }
                scalars.append(scalar)
            }
            let needleScalars = Array(needle.unicodeScalars)
            var found: Int?
            if scalars.count >= needleScalars.count {
                for start in stride(from: scalars.count - needleScalars.count, through: 0, by: -1)
                where scalars[start..<start + needleScalars.count].elementsEqual(needleScalars) {
                    found = start
                    break
                }
            }
            guard let index = found else {
                fatalError("FAIL: fixture text does not contain \(needle)")
            }
            return index
        }
        func point(_ text: TextPage, at index: Int) -> CGPoint {
            let character = text.chars[index]
            return CGPoint(
                x: character.xPt + character.widthPt / 2,
                y: character.yPt + character.heightPt / 2
            )
        }
        func charPoint(page: Int, needle: String, offset: Int = 0) async throws -> CGPoint {
            let text = try await pageText(page)
            let index = try characterIndex(text, containing: needle) + offset
            return content(page, point(text, at: index))
        }

        // A drag from the first body character of page 1 to the last body character of page 3.
        let forwardStart = try await charPoint(page: 0, needle: "Page 1 opening body line")
        let lastPageText = try await pageText(2)
        let lastIndex = try characterIndex(lastPageText, containing: "ends the middle paragraph.")
            + "ends the middle paragraph.".count - 1
        let forwardEnd = content(2, point(lastPageText, at: lastIndex))
        state.beginSelection(at: forwardStart)
        state.extendSelection(to: forwardEnd)
        state.endPointerInteraction(at: forwardEnd, wasClick: false)

        guard let forward = state.selection else {
            require(false, "a cross-page drag produces a selection")
            return
        }
        require(forward.fragments.map(\.page) == [0, 1, 2],
                "the selection has one fragment per page in ascending order")
        require(forward.anchor.page == 0 && forward.end.page == 2,
                "the anchor and end keep their drag endpoints")
        require(forward.fragments[1].excluded.isEmpty == false,
                "the middle page's running header/footer is excluded")
        require(forward.fragments[0].textRuns.isEmpty == false,
                "the anchor page keeps its selected body text")

        guard let copy = state.selectedPassageText else {
            require(false, "the cross-page selection has copy text")
            return
        }
        for page in 1...3 {
            require(copy.contains("Page \(page) opening body line"),
                    "the copied text keeps page \(page)'s first body line")
            require(copy.contains("Page \(page) third body line"),
                    "the copied text keeps page \(page)'s last body line")
        }
        require(!copy.contains("Journal of Synthetic Selection"),
                "the repeated running header is not copied")
        require(!copy.contains("\n\n"),
                "page separators are single newlines, not blank lines")

        // The highlight uses the same exclusions: one or more body quads per page, no quad in
        // the header band, and no quad over the footer.
        let selectionQuads = state.canvasPages.filter {
            PlacementIndex.isSelection($0.placement.index)
        }
        require(selectionQuads.allSatisfy { $0.blend == .multiply },
                "selection tint preserves the document's dark glyphs")
        for page in 0..<3 {
            let top = placement(page).topPt
            let pageQuads = selectionQuads.filter {
                $0.placement.topPt >= top - 1 && $0.placement.topPt < top + 842
            }
            require(!pageQuads.isEmpty, "page \(page + 1) has selection highlight quads")
            require(!pageQuads.contains { $0.placement.topPt < top + 70 },
                    "page \(page + 1)'s header is not highlighted")
            require(!pageQuads.contains { $0.placement.topPt > top + 750 },
                    "page \(page + 1)'s footer is not highlighted")
        }

        // The footer of each page has its own char index; it must not be inside a text run.
        let middleText = try await pageText(1)
        let footerIndex = try lastCharacterIndex(middleText, containing: "Page 2")
        let footerIsSelected = forward.fragments[1].textRuns.contains { $0.contains(footerIndex) }
        require(!footerIsSelected, "the middle page's footer is outside the selection runs")

        // Reverse drag to the same endpoints: same fragments, same copy text.
        state.beginSelection(at: forwardEnd)
        state.extendSelection(to: forwardStart)
        state.endPointerInteraction(at: forwardStart, wasClick: false)
        guard let reverse = state.selection else {
            require(false, "a reverse cross-page drag produces a selection")
            return
        }
        require(reverse.fragments == forward.fragments,
                "a reverse drag produces the same ordered fragments")
        require(state.selectedPassageText == copy,
                "forward and reverse drags copy the same characters")

        // The AI context carries every selected page, in order, and the request builder sends
        // the same body text Copy sees (no running header, all three pages).
        guard let rustEngine = state.engine as? RustEngine,
              let aiSelection = state.aiReaderContext?.selection else {
            require(false, "the cross-page selection is available to the AI context")
            return
        }
        require(aiSelection.fragments.map(\.page) == [1, 2, 3],
                "the AI context lists the selected pages in order")
        let aiSettings = AIProviderSettings(
            baseURL: "http://127.0.0.1:11434/v1",
            model: "mock-model",
            temperature: nil,
            maxTokens: nil,
            reasoningMode: .off,
            reasoningEncoding: .thinking,
            vision: false
        )
        let aiService = RustAIChatService(engine: rustEngine, useMockProvider: true)
        let aiPlan = try await aiService.prepare(AIMakePlanRequest(
            action: .askSelection,
            currentPage: 1,
            selection: aiSelection,
            question: "What do these pages say?",
            language: nil,
            settings: aiSettings
        ))
        require(aiPlan.sourcePages.map(Int.init) == [1, 2, 3],
                "the AI plan cites every selected page")
        let aiPrompt = aiPlan.parts.map(\.userPrompt).joined(separator: "\n")
        for page in 1...3 {
            require(aiPrompt.contains("Page \(page) opening body line"),
                    "the AI request carries page \(page)'s selected body text")
        }
        require(!aiPrompt.contains("Journal of Synthetic Selection"),
                "the AI request does not carry the running header")

        // Markup: one annotation per page fragment (not a silent one-page truncation), and one
        // undo removes the whole gesture.
        let beforeMarkup = state.annotations.count
        require(state.addAnnotationFromSelection(kind: .highlight),
                "the cross-page selection becomes a highlight")
        let created = Array(state.annotations.dropFirst(beforeMarkup))
        require(Set(created.map(\.page)) == Set([0, 1, 2]),
                "the highlight covers one annotation on each selected page")
        let middleHeader = forward.fragments[1].excluded.first
        if let middleHeader {
            let middleAnnotations = created.filter { $0.page == 1 }
            require(middleAnnotations.allSatisfy { $0.start > middleHeader.upperBound },
                    "the middle page's highlight does not start inside the header")
        }
        state.undo()
        require(state.annotations.count == beforeMarkup,
                "one undo removes the whole cross-page highlight")

        // An endpoint in the middle of a line: the copy begins at that character, not the line.
        let partialStart = try await charPoint(page: 0, needle: "opening body line")
        state.beginSelection(at: partialStart)
        state.extendSelection(to: forwardEnd)
        state.endPointerInteraction(at: forwardEnd, wasClick: false)
        if let partial = state.selectedPassageText {
            require(!partial.contains("Page 1 opening"),
                    "a partial start line does not copy the characters before the drag")
            require(partial.contains("opening body line"),
                    "a partial start line copies from the dragged character")
        } else {
            require(false, "the partial-line selection has copy text")
        }

        let depth = state.undoStack.count
        require(state.beginNoteFromSelection() && state.editingAnnotation?.page == 0
                && Set(state.annotations.dropFirst(beforeMarkup).map(\.page)) == Set([0, 1, 2]),
                "a selection note highlights every selected page and opens on its anchor")
        state.cancelTextEditing()
        require(state.annotations.count == beforeMarkup && state.undoStack.count == depth,
                "cancelling the new selection note removes every provisional highlight")

        // A drag that starts inside the running header keeps that endpoint line.
        let headerStart = try await charPoint(page: 0, needle: "Journal of Synthetic Selection")
        state.beginSelection(at: headerStart)
        state.extendSelection(to: forwardEnd)
        state.endPointerInteraction(at: forwardEnd, wasClick: false)
        if let endpointCopy = state.selectedPassageText {
            require(endpointCopy.contains("Journal of Synthetic Selection"),
                    "a drag that starts in the header keeps the header line")
        } else {
            require(false, "the header-ended selection has copy text")
        }

        // Page edit clears the selection: the same ranges cannot stay on a re-laid-out page.
        state.selectPage(0, extending: false, toggling: false)
        state.rotateSelectedPages(clockwise: true)
        try await wait({ state.selection == nil && !state.pageEditBusy },
                       "a page rotation clears the text selection")
        state.clearPageSelection()

        // Auto-scroll: a drag below the visible band keeps scrolling and extends onto the page
        // that comes under the pointer.
        let autoScrollURL = try copyFixture(
            root.appendingPathComponent("tests/fixtures/running-headers.pdf"),
            "auto-scroll-headers.pdf")
        let autoState = AppState(engine: try RustEngine())
        autoState.setViewportSize(CGSize(width: 700, height: 500))
        autoState.newTab(url: autoScrollURL)
        try await wait({
            autoState.hasTextLayer(0) && autoState.canvasPageFrames.contains { $0.index == 0 }
        }, "the auto-scroll fixture's first text layer loads")
        let autoText = try await autoState.engine.textPage(0)
        let autoIndex = try characterIndex(autoText, containing: "Page 1 opening body line")
        let autoCharacter = autoText.chars[autoIndex]
        guard let autoFrame = autoState.canvasPageFrames.first(where: { $0.index == 0 }) else {
            require(false, "the auto-scroll fixture has a first page frame")
            return
        }
        let autoStart = CGPoint(
            x: autoFrame.leftPt + autoCharacter.xPt + autoCharacter.widthPt / 2,
            y: autoFrame.topPt + autoCharacter.yPt + autoCharacter.heightPt / 2
        )
        let belowViewport = CGPoint(x: autoStart.x, y: 520)
        autoState.beginSelection(at: autoStart)
        autoState.extendSelection(to: belowViewport)
        try await wait({
            autoState.scrollYPt > 80 && (autoState.selection?.end.page ?? 0) >= 1
        }, "a drag below the viewport auto-scrolls onto the next page")
        require(autoState.scrollYPt > 80, "the drag scrolled the document")
        require((autoState.selection?.end.page ?? 0) >= 1,
                "the auto-scrolled selection reaches the next page")
        autoState.clearSelection()

        // Cross-column: one page, left column to right column. The deliberate whole-span
        // behaviour is unchanged (docs/24), so both columns and the span between are selected.
        let columnState = AppState(engine: try RustEngine())
        columnState.setViewportSize(viewport)
        columnState.newTab(url: twoColumn)
        require(columnState.document != nil, "the two-column fixture opens")
        try await wait({ columnState.hasTextLayer(0) && columnState.canvasPageFrames.contains { $0.index == 0 } },
                       "the two-column text layer loads")
        let columnText = try await columnState.engine.textPage(0)
        func columnPoint(_ needle: String, offset: Int = 0) throws -> CGPoint {
            let index = try characterIndex(columnText, containing: needle) + offset
            let character = columnText.chars[index]
            let frame = columnState.canvasPageFrames.first { $0.index == 0 }!
            return CGPoint(x: frame.leftPt + character.xPt + character.widthPt / 2,
                           y: frame.topPt + character.yPt + character.heightPt / 2)
        }
        let leftStart = try columnPoint("The left column starts")
        let rightText = "ends with one short final line."
        let rightEnd = try columnPoint(rightText, offset: rightText.count - 1)
        columnState.beginSelection(at: leftStart)
        columnState.extendSelection(to: rightEnd)
        columnState.endPointerInteraction(at: rightEnd, wasClick: false)
        guard let columnSelection = columnState.selection,
              let columnCopy = columnState.selectedPassageText else {
            require(false, "the cross-column drag produces a selection and copy text")
            return
        }
        require(columnSelection.fragments.count == 1,
                "a cross-column selection stays one page fragment")
        require(columnCopy.contains("The left column starts"), "the left column is copied")
        require(columnCopy.contains(rightText), "the right column is copied")
        require(columnCopy.contains("Results"), "the whole selected span is kept, as before")
    }
}
