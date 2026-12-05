import AppKit
import Foundation
import PDFKit
@testable import LyraReaderKit

extension ReaderChecks {
    @MainActor static func externalDocumentChecks(root: URL) async throws {
        let fm = FileManager.default
        let scratch = fm.temporaryDirectory.appendingPathComponent("lyra-external-check-\(UUID())")
        try fm.createDirectory(at: scratch, withIntermediateDirectories: true)
        let oldRoot = DocumentEditCache.rootOverride
        DocumentEditCache.rootOverride = scratch.appendingPathComponent("cache")
        defer { DocumentEditCache.rootOverride = oldRoot; try? fm.removeItem(at: scratch) }
        let original = try Data(contentsOf: root.appendingPathComponent("tests/fixtures/text-page.pdf"))
        let replacement = try Data(contentsOf: root.appendingPathComponent("tests/fixtures/multipage.pdf"))
        func file(_ name: String) throws -> URL {
            let url = scratch.appendingPathComponent(name)
            try original.write(to: url)
            return url
        }
        func state(_ url: URL) throws -> AppState {
            let state = AppState(engine: try RustEngine())
            state.setViewportSize(CGSize(width: 900, height: 700))
            require(state.newTab(url: url), "opens \(url.lastPathComponent)")
            return state
        }
        func mark(_ state: AppState) {
            require(state.addGeometryAnnotation(kind: .square, page: 0,
                shapeRect: CGRect(x: 30, y: 40, width: 40, height: 30)), "adds an unsaved annotation")
        }

        let cleanFile = try file("clean.pdf")
        let clean = try state(cleanFile)
        let cleanID = clean.document!.documentId
        let monitor = ExternalDocumentMonitor(state: clean)
        // In-place writes must be detected as well as atomic replacements.
        try replacement.write(to: cleanFile)
        monitor.poll()
        monitor.poll()
        try await eventually("a clean PDF automatically reloads after an external in-place write") {
            clean.document?.documentId != cleanID
        }
        require(clean.document?.pageCount == PDFDocument(data: replacement)?.pageCount,
                "automatic reload uses the new page count")
        let touchedID = clean.document!.documentId
        try fm.setAttributes([.modificationDate: Date().addingTimeInterval(20)], ofItemAtPath: cleanFile.path)
        monitor.poll(); monitor.poll()
        try await Task.sleep(for: .milliseconds(100))
        require(clean.document?.documentId == touchedID, "touching unchanged bytes does not reload")

        let dirtyFile = try file("dirty.pdf")
        let dirty = try state(dirtyFile)
        mark(dirty)
        let oldID = dirty.document!.documentId
        let oldCache = DocumentEditCache.directory(for: dirtyFile)
        try replacement.write(to: dirtyFile, options: .atomic)
        let cancelled = await dirty.resolveExternalDocumentChange(.cancel)
        require(!cancelled && dirty.annotations.count == 1 && dirty.document?.documentId == oldID,
                "Cancel preserves the current PDF and unsaved annotation")
        let refused = await dirty.resolveExternalDocumentChange(.saveCopy(dirtyFile))
        require(!refused && dirty.hasUnsavedDocumentChanges,
                "Save As cannot overwrite the externally updated original")
        let unavailable = scratch.appendingPathComponent("missing/copy.pdf")
        let failedSave = await dirty.resolveExternalDocumentChange(.saveCopy(unavailable))
        require(!failedSave && dirty.hasUnsavedDocumentChanges && dirty.document?.documentId == oldID,
                "a failed Save As retains the current document and edits")
        let copy = scratch.appendingPathComponent("current-version.pdf")
        let saved = await dirty.resolveExternalDocumentChange(.saveCopy(copy))
        require(saved, "Save As succeeds before reloading: \(dirty.lastError ?? "")")
        let savedPDF = PDFDocument(url: copy)!
        require(savedPDF.pageCount == PDFDocument(data: original)!.pageCount
                    && savedPDF.page(at: 0)!.annotations.contains { $0.type == "Square" },
                "Save As contains the opened old PDF and its pending annotation")
        require((try? Data(contentsOf: dirtyFile)) == replacement,
                "Save As leaves the external version byte-identical")
        require(!dirty.hasUnsavedDocumentChanges && dirty.annotations.isEmpty
                    && dirty.document?.documentId != oldID,
                "successful Save As loads the new PDF without the old draft")
        require(!fm.fileExists(atPath: oldCache.appendingPathComponent("annotations.json").path),
                "resolved drafts are retired in their old identity directory")

        let discardFile = try file("discard.pdf")
        let discarded = try state(discardFile)
        mark(discarded)
        try replacement.write(to: discardFile, options: .atomic)
        let reloaded = await discarded.resolveExternalDocumentChange(.discard)
        require(reloaded && discarded.annotations.isEmpty && !discarded.hasUnsavedDocumentChanges,
                "Discard reloads without retaining unsaved changes")
        require(discarded.addGeometryAnnotation(kind: .circle, page: 0,
            shapeRect: CGRect(x: 30, y: 40, width: 40, height: 30)), "the refreshed PDF accepts new edits")
        let savedNew = await discarded.saveDocumentToOriginal()
        require(savedNew, "the refreshed PDF saves normally: \(discarded.lastError ?? "")")

        let damagedFile = try file("partial-write.pdf")
        let damaged = try state(damagedFile)
        mark(damaged)
        let damagedID = damaged.document!.documentId
        try Data("%PDF-1.7\npartial".utf8).write(to: damagedFile)
        let failedReload = await damaged.resolveExternalDocumentChange(.discard)
        require(!failedReload && damaged.hasUnsavedDocumentChanges
                    && damaged.document?.documentId == damagedID,
                "an incomplete external write keeps the current version and drafts")
        try replacement.write(to: damagedFile)
        let retry = await damaged.resolveExternalDocumentChange(.discard)
        require(retry, "a later complete external write can be loaded")

        let editedFile = try file("page-edits.pdf")
        let edited = try state(editedFile)
        let staged = await edited.applyPageEditOperation(.rotate(pages: [0], quarterTurns: 1),
            label: "Rotate page")
        require(staged, "stages a page edit before the external replacement")
        try replacement.write(to: editedFile, options: .atomic)
        let editedCopy = scratch.appendingPathComponent("edited-old-version.pdf")
        let savedEdit = await edited.resolveExternalDocumentChange(.saveCopy(editedCopy))
        require(savedEdit, "page edits can be saved as the old version before reload: \(edited.lastError ?? "")")
        let editedPDF = PDFDocument(url: editedCopy)!
        require(editedPDF.pageCount == 1 && editedPDF.page(at: 0)?.rotation == 90,
                "the page-edit copy contains the old page and its staged rotation")
        require((try? Data(contentsOf: editedFile)) == replacement && !edited.pageEditSessionActive,
                "saving the old page edit leaves the external file intact and retires the session")

        let interruptedFile = try file("interrupted-page-edit.pdf")
        let interrupted = try state(interruptedFile)
        let pendingRotation = await interrupted.applyPageEditOperation(.rotate(pages: [0], quarterTurns: 1),
            label: "Rotate before partial write")
        require(pendingRotation, "stages an edit before an incomplete external write")
        try Data("%PDF-1.7\npartial".utf8).write(to: interruptedFile)
        let interruptedCopy = scratch.appendingPathComponent("saved-before-retry.pdf")
        let interruptedReload = await interrupted.resolveExternalDocumentChange(.saveCopy(interruptedCopy))
        require(!interruptedReload && fm.fileExists(atPath: interruptedCopy.path)
                    && interrupted.pageEditSessionActive
                    && interrupted.externalDocumentWatch?.url == interruptedFile,
                "a saved page-edit copy keeps the original session and watch when reload fails")
        try replacement.write(to: interruptedFile)
        let completedReload = await interrupted.resolveExternalDocumentChange(.discard)
        require(completedReload, "the original remains reloadable after the external write completes")

        let inactiveFile = try file("inactive.pdf")
        let inactive = try state(inactiveFile)
        let inactiveID = inactive.document!.documentId
        let other = try file("other.pdf")
        require(inactive.newTab(url: other), "opens another tab while the first PDF is retained")
        try replacement.write(to: inactiveFile, options: .atomic)
        inactive.selectTab(0)
        let inactiveMonitor = ExternalDocumentMonitor(state: inactive)
        inactiveMonitor.poll(); inactiveMonitor.poll()
        try await eventually("returning to a retained tab loads its external update") {
            inactive.document?.documentId != inactiveID
        }

        let formFile = scratch.appendingPathComponent("form.pdf")
        try fm.copyItem(at: root.appendingPathComponent("tests/fixtures/form-fields.pdf"), to: formFile)
        let form = try state(formFile)
        try await eventually("form fields load before the external replacement") {
            form.formLoadCompleted && !form.formLoading
        }
        require(!form.formInfo.fields.isEmpty, "the old form exposes its editable fields")
        let field = form.formInfo.fields[0]
        form.updateFormText(field.id, text: "Keep the old form")
        mark(form)
        try replacement.write(to: formFile)
        let formCopy = scratch.appendingPathComponent("old-form.pdf")
        let savedForm = await form.resolveExternalDocumentChange(.saveCopy(formCopy))
        require(savedForm, "unsaved form values can be saved before reloading: \(form.lastError ?? "")")
        let formEngine = try RustEngine()
        _ = try formEngine.openDocument(at: formCopy)
        let savedFormInfo = try await formEngine.formInfo()
        require(savedFormInfo.fields.contains { $0.value == "Keep the old form" },
                "the form copy preserves the value in the opened old form")
        require(PDFDocument(url: formCopy)?.page(at: 0)?.annotations.contains { $0.type == "Square" } == true,
                "the same form copy also preserves the pending annotation")

        // The exact reported sequence: save marks, move the saved PDF, download the pristine
        // bytes again under the same filename, and open/edit/save them without renaming.
        let sample = try file("sample.pdf")
        let first = try state(sample)
        mark(first)
        let firstSave = await first.saveDocumentToOriginal()
        require(firstSave, "sample.pdf saves its first annotation")
        first.closeTab(0)
        try fm.moveItem(at: sample, to: scratch.appendingPathComponent("moved.pdf"))
        try original.write(to: sample)
        let second = try state(sample)
        require(second.lastError == nil && second.annotations.isEmpty && !second.hasUnsavedDocumentChanges,
                "a pristine PDF at the same path inherits no stale annotation records")
        mark(second)
        let secondSave = await second.saveDocumentToOriginal()
        require(secondSave, "the replacement sample.pdf edits and saves without a filename change")

        // A path-only cache from an older build belongs only to the bytes in source.json.
        let legacyFile = try file("legacy.pdf")
        let legacy = DocumentEditCache.root.appendingPathComponent(DocumentEditCache.legacyKey(for: legacyFile))
        try fm.createDirectory(at: legacy, withIntermediateDirectories: true)
        try Data("not valid annotation JSON".utf8).write(to: legacy.appendingPathComponent("annotations.json"))
        try JSONEncoder().encode(DocumentEditCache.SourceStamp(legacyFile))
            .write(to: legacy.appendingPathComponent("source.json"))
        try replacement.write(to: legacyFile)
        let fresh = try state(legacyFile)
        require(fresh.lastError == nil && fresh.annotations.isEmpty,
                "a mismatched legacy cache cannot poison a replacement PDF")
        require(fm.fileExists(atPath: legacy.appendingPathComponent("annotations.json").path),
                "the old legacy recovery records remain available")
        print("External document checks passed")
    }
}
