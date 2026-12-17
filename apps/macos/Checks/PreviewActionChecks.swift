import AppKit
import Foundation
import LyraReaderKit

extension ReaderChecks {
    @MainActor static func previewActionChecks(root: URL) async throws {
        try await previewCopyChecks(root: root)
        print("Preview action checks passed")
    }

    // MARK: - Copy the entry

    @MainActor static func previewCopyChecks(root: URL) async throws {
        let pasteboard = NSPasteboard.general
        let savedItems = (pasteboard.pasteboardItems ?? []).map { item in
            item.types.compactMap { type in item.data(forType: type).map { (type, $0) } }
        }
        defer {
            pasteboard.clearContents()
            let items = savedItems.map { values in
                let item = NSPasteboardItem()
                for (type, data) in values { item.setData(data, forType: type) }
                return item
            }
            pasteboard.writeObjects(items)
        }

        let state = AppState(engine: try RustEngine())
        state.setViewportSize(CGSize(width: 900, height: 650))
        state.newTab(url: root.appendingPathComponent("tests/fixtures/metadata-embedded.pdf"))
        try await eventually("the copy fixture's metadata loads", {
            !state.metadataLoading && state.metadata != nil
        })

        let entry = AppState.CitationEntry(label: "[1]",
                                           text: "Lovelace, A. Embedded Metadata. 2024.",
                                           page: 0)
        state.openReferencePreview(page: 0, title: "[1]", from: "page 1",
                                   kind: .reference, entries: [entry])
        state.copyMetadataBibtex()
        require(pasteboard.string(forType: .string) == state.metadataBibtex,
                "document metadata still exports BibTeX independently")
        require(state.copyPreviewEntryText(entry), "a citation entry's text can be copied")
        require(pasteboard.string(forType: .string) == entry.text,
                "copying the entry text puts exactly that text on the clipboard")

        // The action does not apply to page, figure or section previews: absent, and refused if
        // something calls it anyway.
        for kind in [AppState.ReferencePreviewKind.page, .figure, .section] {
            state.openReferencePreview(
                page: 0,
                title: "\(kind)",
                from: "page 1",
                kind: kind,
                region: kind == .figure
                    ? CGRect(x: 0, y: 0, width: 120, height: 80) : nil,
                sectionTitle: kind == .section ? "1 Introduction" : nil,
                sectionReference: kind == .section ? "Section 1" : nil
            )
            pasteboard.clearContents()
            pasteboard.setString("untouched", forType: .string)
            require(!state.copyPreviewEntryText(entry),
                    "\(kind) previews refuse to copy entry text")
            require(pasteboard.string(forType: .string) == "untouched",
                    "the \(kind) refusal leaves the clipboard alone")
        }

        let empty = AppState.CitationEntry(label: "[2]", text: "", page: 0)
        state.openReferencePreview(page: 0, title: "[2]", from: "page 1",
                                   kind: .reference, entries: [empty])
        require(!state.copyPreviewEntryText(empty) && pasteboard.string(forType: .string) == "untouched",
                "an empty citation leaves the clipboard alone")
    }
}
