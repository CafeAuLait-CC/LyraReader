import AppKit
import Foundation
@testable import LyraReaderKit

/// A `PDFEngine` whose reads can fail on purpose, for the native checks.
///
/// The fallback ``MockEngine`` returns empty results when it cannot render, so it cannot stand in
/// for an engine that *reports* a failure. Every method below is the mock's forwarding stub except
/// the three reads these checks inject into: the outline, the search pass and a page's text layer.
@MainActor
final class FailureInjectingEngine: PDFEngine {
    var openPageCount = 3
    var openPageSize = CGSize(width: 612, height: 792)
    var outlineHandler: () async throws -> [OutlineEntry] = { [] }
    var searchHandler: (String, Int) async throws -> [SearchHit] = { _, _ in [] }
    var annotationScanResult = DocumentAnnotationScan.empty
    var textHandler: (Int) async throws -> TextPage = { _ in
        throw NSError(
            domain: "LyraReaderChecks", code: 10,
            userInfo: [NSLocalizedDescriptionKey: "the page text layer could not be extracted"]
        )
    }

    var version: String { "failure-injecting engine" }

    func openDocument(at url: URL) throws -> LoadedDocument {
        LoadedDocument(
            title: url.deletingPathExtension().lastPathComponent,
            pageCount: openPageCount,
            url: url,
            firstPageSize: openPageSize,
            backend: "failure-injecting"
        )
    }

    func renderPage(_ page: Int, scale: CGFloat) async throws -> PageImage {
        throw NSError(domain: "LyraReaderChecks", code: 11,
                      userInfo: [NSLocalizedDescriptionKey: "this check engine cannot rasterize"])
    }

    func rasterizeTile(page: Int, lod: UInt8, tileX: Int, tileY: Int, tileSize: Int) async throws -> TileImage {
        throw NSError(domain: "LyraReaderChecks", code: 12,
                      userInfo: [NSLocalizedDescriptionKey: "this check engine cannot rasterize"])
    }

    func textPage(_ page: Int) async throws -> TextPage { try await textHandler(page) }

    func regionText(page: Int, rect: CGRect, limit: Int) async throws -> (text: String, truncated: Bool) {
        ("", false)
    }

    func rasterizeRegion(
        page: Int, scale: CGFloat, xPt: CGFloat, yPt: CGFloat,
        widthPt: CGFloat, heightPt: CGFloat, transparentBackground: Bool
    ) async throws -> PageImage {
        throw NSError(domain: "LyraReaderChecks", code: 13,
                      userInfo: [NSLocalizedDescriptionKey: "this check engine cannot rasterize"])
    }

    func links(_ page: Int) async throws -> [DocumentLink] { [] }
    func citations(_ page: Int) async throws -> [Citation] { [] }
    func captionMentions(page: Int) async throws -> [CaptionMention] { [] }
    func annotations() async throws -> [DocumentAnnotation] { annotationScanResult.annotations }
    func annotationScan() async throws -> DocumentAnnotationScan { annotationScanResult }
    func figures() async throws -> [Figure] { [] }
    func figuresScanStep(pages: Int) async throws -> (figures: [Figure], done: Bool) { ([], true) }
    func references() async throws -> [Reference] { [] }
    func referencesScanStep(pageBatch: Int, entryBatch: Int) async throws -> (references: [Reference], done: Bool) {
        ([], true)
    }
    func resolveCitations(labels: [String], page: Int) async throws -> [Reference] { [] }
    func outline() async throws -> [OutlineEntry] { try await outlineHandler() }
    func metadata() async throws -> DocumentMetadata { .empty }

    func generateBibtex(_ draft: MetadataDraft) -> String {
        // Unused by these checks; the real formatting belongs to the engine.
        ""
    }

    func search(_ pattern: String, limit: Int) async throws -> [SearchHit] {
        try await searchHandler(pattern, limit)
    }

    func contentHeightPt(gapPt: CGFloat) -> CGFloat { 0 }
    func contentWidthPt(gapPt: CGFloat) -> CGFloat { 0 }
    func visiblePages(
        scrollYPt: CGFloat, viewportHeightPt: CGFloat, gapPt: CGFloat, marginPt: CGFloat
    ) -> [PagePlacement] { [] }
    func pageIndex(atScrollYPt scrollYPt: CGFloat, gapPt: CGFloat) -> Int { 0 }
    func pageTopPt(_ index: Int, gapPt: CGFloat) -> CGFloat { 0 }
}

extension ReaderChecks {
    // MARK: - Failure visibility (docs/24: real failures must not read as empty state)

    /// The macOS shell must tell a failed read apart from a genuinely empty one.
    ///
    /// Everything here is pure state plus a scratch document: no window, no canvas and no GPU
    /// surface, so the suite runs on a locked screen. The save-stamp case uses a real engine and
    /// a real PDF, because only the real save path can prove the cache stamp was retried.
    @MainActor
    static func failureVisibilityChecks(root: URL) async throws {
        let fm = FileManager.default
        let scratch = fm.temporaryDirectory.appendingPathComponent("lyra-failure-visibility-\(UUID())")
        try fm.createDirectory(at: scratch, withIntermediateDirectories: true)
        defer { try? fm.removeItem(at: scratch) }

        let fixture = root.appendingPathComponent("tests/fixtures/text-page.pdf")
        guard fm.fileExists(atPath: fixture.path) else {
            fatalError("FAIL: the text-page fixture is missing at \(fixture.path)")
        }

        func copyFixture(_ name: String) throws -> URL {
            let destination = scratch.appendingPathComponent(name)
            try fm.copyItem(at: fixture, to: destination)
            return destination
        }

        func seedTextMark(on document: URL) throws -> AppState.Annotation {
            let annotation = AppState.Annotation(
                id: UUID(),
                kind: .highlight,
                page: 0,
                start: 0,
                end: 5,
                color: AppState.highlightPalette[0].color,
                note: "failure-visibility check mark",
                createdAt: Date(timeIntervalSinceReferenceDate: 800_000_000)
            )
            // `directory(for:)` creates the cache directory for these bytes.
            _ = DocumentEditCache.directory(for: document)
            try JSONEncoder().encode([annotation]).write(
                to: DocumentEditCache.annotationsURL(for: document))
            return annotation
        }

        /// Opens one scratch document with the injected engine and waits for its cached mark.
        @MainActor
        func openedState(
            _ engine: FailureInjectingEngine, name: String
        ) async throws -> (AppState, URL) {
            let url = try copyFixture(name)
            _ = try seedTextMark(on: url)
            let state = AppState(engine: engine)
            state.setViewportSize(CGSize(width: 700, height: 500))
            require(state.open(url: url), "\(name) opens")
            try await eventually("\(name)'s cached mark loads") { state.annotations.count == 1 }
            return (state, url)
        }

        // ── Outline: a failed read is not "the document has no outline" ─────────────────────
        do {
            let engine = FailureInjectingEngine()
            engine.outlineHandler = {
                throw NSError(domain: "LyraReaderChecks", code: 20,
                              userInfo: [NSLocalizedDescriptionKey: "the outline tree is unreadable"])
            }
            let url = try copyFixture("outline-fails.pdf")
            let state = AppState(engine: engine)
            state.setViewportSize(CGSize(width: 700, height: 500))
            require(state.open(url: url), "the outline-failure document opens")
            try await eventually("a failed outline read is reported") {
                state.outlineError?.contains("Could not read the document outline") == true
            }
            require(state.outline.isEmpty, "the failed read installs no outline")
            require(!state.isErrorAlertPresented,
                    "an outline failure does not block reading with an alert")
            require(state.recoverableErrorBanner == state.outlineError,
                    "the failed outline is on the visible recoverable banner")
            require(!state.hasEmbeddedBookmarkSubtree,
                    "a failed read never adopts an empty outline as embedded bookmarks")

            // Nothing marked the read complete, so a plain re-request retries it. This is the
            // exact state the old pre-set `outlineLoadCompleted = true` made unrecoverable.
            engine.outlineHandler = {
                [OutlineEntry(title: "Introduction", page: 0, depth: 0)]
            }
            state.loadOutline()
            try await eventually("a later outline load succeeds without reopening the file") {
                state.outline.count == 1 && state.outlineError == nil
            }
            require(state.recoverableErrorBanner == nil || state.recoverableErrorBanner != state.outlineError,
                    "a successful retry clears the failed outline state")
        }
        do {
            // The sidebar's Retry action must do the same after the same failure.
            let engine = FailureInjectingEngine()
            engine.outlineHandler = {
                throw NSError(domain: "LyraReaderChecks", code: 21,
                              userInfo: [NSLocalizedDescriptionKey: "PDFium returned no outline object"])
            }
            let url = try copyFixture("outline-retry.pdf")
            let state = AppState(engine: engine)
            require(state.open(url: url), "the outline-retry document opens")
            try await eventually("the outline failure is visible before the retry") {
                state.outlineError != nil
            }
            engine.outlineHandler = { [OutlineEntry(title: "Method", page: 1, depth: 0)] }
            state.retryOutline()
            try await eventually("the sidebar's retry reads the outline") {
                state.outline.count == 1 && state.outlineError == nil
            }
        }

        // ── Search: a failure is not "No matches", and it keeps the previous hits ───────────
        do {
            let engine = FailureInjectingEngine()
            engine.searchHandler = { _, _ in
                [SearchHit(page: 0, start: 0, end: 5, snippet: "alpha")]
            }
            let url = try copyFixture("search.pdf")
            let state = AppState(engine: engine)
            state.setViewportSize(CGSize(width: 700, height: 500))
            require(state.open(url: url), "the search document opens")
            state.searchQuery = "alpha"
            state.runSearch()
            try await eventually("the first search completes") {
                !state.isSearching && state.searchHits.count == 1 && state.searchError == nil
            }

            engine.searchHandler = { _, _ in
                throw NSError(domain: "LyraReaderChecks", code: 30,
                              userInfo: [NSLocalizedDescriptionKey: "the index cache is unavailable"])
            }
            state.searchQuery = "beta"
            state.runSearch()
            try await eventually("a failed search is reported") { state.searchError != nil }
            require(!state.isSearching, "a failed search stops the spinner")
            require(state.searchHits.count == 1,
                    "a failed search keeps the previous hits instead of clearing them")
            require(state.searchError?.hasPrefix("Search failed:") == true,
                    "the status names the failed search (got \"\(state.searchError ?? "nil")\")")
            require(state.statusMessage == state.searchError,
                    "the status line mirrors the failed search")
            require(!state.isErrorAlertPresented, "a search failure does not block reading with an alert")

            engine.searchHandler = { _, _ in [] }
            state.searchQuery = "gamma"
            state.runSearch()
            try await eventually("a successful empty search completes") {
                !state.isSearching && state.searchError == nil && state.searchHits.isEmpty
            }
            require(state.statusMessage == "No matches",
                    "a genuinely empty result still says \"No matches\"")
        }

        // ── Export: a partial file is written, and the omitted quote is named ──────────────
        do {
            let engine = FailureInjectingEngine()
            let (state, _) = try await openedState(engine, name: "export-text-fails.pdf")
            let exported = await state.annotationExportDocument(
                exportedAt: Date(timeIntervalSinceReferenceDate: 800_000_000),
                timeZone: TimeZone(secondsFromGMT: 0)!)
            guard let exported else { fatalError("FAIL: the seeded mark produced no export") }
            require(exported.rows.count == 1, "the annotation is still exported when its page text fails")
            require(exported.rows[0].entry.quote == nil,
                    "the failed text layer leaves the quote absent rather than invented")
            require(state.annotationExportTextLayerFailure?.pages == [0],
                    "the export records the page whose text layer failed")
            require(state.annotationExportTextLayerFailure?.omittedEntries == 1,
                    "the export records the entry that lost its quote")

            let destination = scratch.appendingPathComponent("partial export.md")
            let wrote = await state.exportAnnotations(
                to: destination,
                format: .markdown,
                exportedAt: Date(timeIntervalSinceReferenceDate: 800_000_000),
                timeZone: TimeZone(secondsFromGMT: 0)!)
            require(wrote && fm.fileExists(atPath: destination.path),
                    "a partial export still writes a usable file")
            let banner = state.recoverableErrorBanner ?? ""
            require(banner.contains("omitted the quote or position of 1 annotation"),
                    "the banner says exactly what the partial export omitted (got \"\(banner)\")")
            require(banner.contains("page(s) 1"),
                    "the banner names the page whose text layer was unavailable (got \"\(banner)\")")
            require(!state.isErrorAlertPresented,
                    "a partial export is a warning, not a blocking alert")
        }

        // ── Print: a printout missing highlights is refused before the print panel ─────────
        do {
            let engine = FailureInjectingEngine()
            let (state, _) = try await openedState(engine, name: "print-text-fails.pdf")
            state.printDocument()
            try await eventually("printing is refused when a highlighted page has no text layer") {
                state.lastError?.contains("Could not print") == true
            }
            require(state.lastError?.contains("highlights would be missing") == true,
                    "the refusal says the highlights would be missing")
            require(state.lastError?.contains("Nothing was sent to the printer") == true,
                    "the refusal says no job was sent")
            require(state.statusMessage.contains("Printing failed"),
                    "the status line reports the failed print")
        }

        // ── Annotation jump: a failed text fetch says the text was not selected ────────────
        do {
            let engine = FailureInjectingEngine()
            let (state, _) = try await openedState(engine, name: "jump-text-fails.pdf")
            state.jump(toDocumentAnnotation: injectedDocumentAnnotation())
            try await eventually("a failed annotation jump is reported") {
                state.recoverableErrorBanner?.contains("Could not select the annotation's text") == true
            }
            let banner = state.recoverableErrorBanner ?? ""
            require(banner.contains("page 1"),
                    "the jump failure names the page (got \"\(banner)\")")
            require(!state.isErrorAlertPresented, "a jump failure does not block reading with an alert")
        }

        // ── Passages: one sentence for the whole pass, not one per page ────────────────────
        do {
            let engine = FailureInjectingEngine()
            let (state, _) = try await openedState(engine, name: "passage-text-fails.pdf")
            await state.loadAnnotationPassages()
            let banner = state.recoverableErrorBanner ?? ""
            require(banner.contains("Some annotation passages have no quote"),
                    "a passage-text failure is visible (got \"\(banner)\")")
            require(banner.contains("page(s) 1"),
                    "the passage warning names the page (got \"\(banner)\")")
        }

        // ── Save: a failed source stamp is visible and retried by the next save ─────────────
        do {
            let document = try copyFixture("stamp-save.pdf")
            _ = try seedTextMark(on: document)
            let state = AppState(engine: try RustEngine())
            state.setViewportSize(CGSize(width: 700, height: 500))
            require(state.open(url: document), "the save-stamp document opens")
            try await eventually("the save-stamp document's mark loads") { state.annotations.count == 1 }

            let stamp = DocumentEditCache.directory(for: document).appendingPathComponent("source.json")
            require(fm.fileExists(atPath: stamp.path), "the cache has a source stamp to protect")
            // The stamp writer fails on its own, so the save itself and every other cache write
            // still run the production path; only this one write is made to fail.
            state.sourceStampWriterOverrideForChecks = { _ in
                throw NSError(domain: "LyraReaderChecks", code: 41,
                              userInfo: [NSLocalizedDescriptionKey: "the cache directory is read-only"])
            }
            defer { state.sourceStampWriterOverrideForChecks = nil }

            let saved = await state.saveDocumentToOriginal()
            require(saved, "the PDF save itself succeeds (got \(state.lastError ?? "no error"))")
            let banner = state.recoverableErrorBanner ?? ""
            require(banner.contains("source stamp could not be written"),
                    "a failed source stamp is visible (got \"\(banner)\")")
            require(banner.contains("cache directory is read-only"),
                    "the banner carries the write failure (got \"\(banner)\")")
            require(state.statusMessage.hasPrefix("Saved"),
                    "the status still says the PDF was saved (got \"\(state.statusMessage)\")")
            guard case .changed = DocumentEditCache.sourceStatus(for: document) else {
                fatalError("FAIL: the stale stamp must not claim to match the saved PDF")
            }
            require(true, "the cache is not silently claimed to follow the saved file")

            // Nothing is left to save, but the save command is where the retry happens; the
            // early "nothing to save" guard only runs after it.
            state.sourceStampWriterOverrideForChecks = nil
            _ = await state.saveDocumentToOriginal()
            require(DocumentEditCache.sourceStatus(for: document) == .matches,
                    "the next save retries and records the source stamp")
        }

        // ── Transaction cancel: a failed cancel ends the stale prepared session ────────────
        do {
            let document = try copyFixture("cancel-failed.pdf")
            let state = AppState(engine: try RustEngine())
            state.setViewportSize(CGSize(width: 700, height: 500))
            require(state.open(url: document), "the cancel-failure document opens")
            DocumentTransactionSession.cancelPreparedOverride = {
                throw NSError(domain: "LyraReaderChecks", code: 40,
                              userInfo: [NSLocalizedDescriptionKey: "the transaction lock is poisoned"])
            }
            defer { DocumentTransactionSession.cancelPreparedOverride = nil }
            let refused = await state.applyPageEditOperation(
                .delete(pages: [0]), label: "Delete the only page")
            require(!refused, "deleting the only page is refused")
            let message = state.lastError ?? ""
            require(message.contains("could not be reset"),
                    "a failed cancel is reported (got \"\(message)\")")
            require(message.contains("transaction lock is poisoned"),
                    "the cancel failure names its cause (got \"\(message)\")")
            require(!state.pageEditSessionActive,
                    "a session whose prepared snapshot could not be cancelled is ended")
            require(state.pageEditPendingOperations.isEmpty && state.pageEditPendingSummary == nil,
                    "no stale pending page change survives the failure")
        }

        // ── Engine fallback: degraded mode is announced once and diagnosed ────────────────
        do {
            AppState.engineFallbackNoticeReported = false
            defer { AppState.engineFallbackNoticeReported = false }
            let first = AppState(rustEngineFactory: {
                throw NSError(domain: "LyraReaderChecks", code: 50,
                              userInfo: [NSLocalizedDescriptionKey: "PDFium could not be loaded"])
            })
            require(first.engine is MockEngine, "a failed Rust engine falls back to the mock engine")
            let banner = first.recoverableErrorBanner ?? ""
            require(banner.contains("PDF engine unavailable — running without it"),
                    "the fallback is announced on the visible banner (got \"\(banner)\")")
            require(banner.contains("PDFium could not be loaded"),
                    "the banner carries the underlying failure (got \"\(banner)\")")
            let second = AppState(rustEngineFactory: {
                throw NSError(domain: "LyraReaderChecks", code: 51,
                              userInfo: [NSLocalizedDescriptionKey: "still unavailable"])
            })
            require(second.recoverableErrorBanner == nil,
                    "the fallback is announced once per launch, not once per window")
        }

        // ── File opening: unreadable is not "not a PDF" ────────────────────────────────────
        do {
            let textFile = scratch.appendingPathComponent("a-note-without-an-extension")
            try Data("This is not a PDF.\n".utf8).write(to: textFile)
            require(FileOpenPolicy.refusal(for: textFile) == .notPDF,
                    "a readable non-PDF without the .pdf extension is still refused as not a PDF")

            let headerReadFailure = FileOpenPolicy.refusal(
                for: textFile,
                headerReader: { _ in
                    throw NSError(domain: "LyraReaderChecks", code: 60,
                                  userInfo: [NSLocalizedDescriptionKey: "read(2) failed"])
                })
            require(headerReadFailure == .unreadable,
                    "an I/O failure reading the header is reported as unreadable, not as not-a-PDF")

            let pdfWithoutExtension = scratch.appendingPathComponent("a-paper")
            try Data("%PDF-1.7\n".utf8).write(to: pdfWithoutExtension)
            require(FileOpenPolicy.refusal(for: pdfWithoutExtension) == nil,
                    "an extensionless file with the PDF header is handed to the engine")

            do {
                _ = try FileOpenPolicy.hasPDFHeader(scratch.appendingPathComponent("missing-file"))
                fail("FAIL: hasPDFHeader must throw when the file cannot be opened")
            } catch {
                require(true, "hasPDFHeader throws instead of turning an I/O failure into \"no header\"")
            }
        }

        print("Failure-visibility checks passed")
    }

    /// A file annotation on page 0 with a text-markup box, for the jump-failure check.
    @MainActor
    private static func injectedDocumentAnnotation() -> DocumentAnnotation {
        DocumentAnnotation(
            id: "nm:check-highlight",
            parentID: nil,
            isReply: false,
            hasPopup: false,
            kind: "highlight",
            page: 0,
            xPt: 40,
            yPt: 40,
            widthPt: 120,
            heightPt: 14,
            quads: [],
            inkPaths: [],
            lineStart: nil,
            lineEnd: nil,
            lineArrow: false,
            borderWidthPt: nil,
            color: AppState.highlightPalette[0].color,
            opacity: 1,
            blend: "multiply",
            contents: "A file highlight",
            author: "Another reader",
            pageLabel: "Page 1",
            modified: "D:20260101000000Z",
            pdfDisplayDate: "2026-01-01 00:00",
            fontSizePt: nil,
            alignment: "left",
            stampText: nil,
            stampStyle: "",
            stampImageData: nil,
            stampImageEncoding: "",
            stampImageWidth: 0,
            stampImageHeight: 0,
            stampImageError: nil,
            drawing: .markup,
            skipReason: nil,
            visible: true,
            isMarkupAnnotation: true,
            isGeometryAnnotation: false,
            isNoteAnnotation: false,
            unsupportedEditReason: nil
        )
    }
}
