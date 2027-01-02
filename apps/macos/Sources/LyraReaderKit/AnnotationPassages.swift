import AppKit
import LyraReaderBindings
import NaturalLanguage
import SwiftUI

/// Text offsets belong to normalized Unicode, while source ranges keep PDF character indices.
/// Keeping that mapping avoids guessing with substring searches (especially repeated words).
package struct AnnotationSentenceMap {
    package let text: String
    package let offsets: [Int: Range<Int>]
    package let sentences: [Range<Int>]
    private var documentRanges: [String: Range<Int>] = [:]
    private var resolvedDocumentRanges: Set<String> = []

    package init(_ page: TextPage) {
        self.init(record: annotationTextMap(chars: textDomainChars(page)))
    }

    /// The Rust map record plus the shell's tokenizer. Sentence tokenization stays in Swift
    /// because `NLTokenizer` is platform language data; the page-relative text and offsets are
    /// owned by `lyra-reader-text`.
    package init(record: AnnotationTextMapRecord) {
        self.text = record.text
        var offsets: [Int: Range<Int>] = [:]
        for entry in record.offsets {
            offsets[Int(entry.charIndex)] = Int(entry.start)..<Int(entry.end)
        }
        self.offsets = offsets
        self.sentences = Self.tokenizeSentences(record.text)
    }

    private static func tokenizeSentences(_ text: String) -> [Range<Int>] {
        let tokenizer = NLTokenizer(unit: .sentence)
        var sentences: [Range<Int>] = []
        var paragraphOffset = 0
        for paragraph in text.components(separatedBy: "\n\n") {
            tokenizer.string = paragraph
            tokenizer.enumerateTokens(in: paragraph.startIndex..<paragraph.endIndex) { range, _ in
                let ns = NSRange(range, in: paragraph)
                sentences.append(
                    (paragraphOffset + ns.location)..<(paragraphOffset + ns.location + ns.length))
                return true
            }
            paragraphOffset += paragraph.utf16.count + 2
        }
        return sentences.isEmpty && !text.isEmpty ? [0..<text.utf16.count] : sentences
    }

    mutating func range(for annotation: DocumentAnnotation, page: TextPage) -> Range<Int>? {
        if resolvedDocumentRanges.contains(annotation.id) { return documentRanges[annotation.id] }
        resolvedDocumentRanges.insert(annotation.id)
        let range = span(overlapping: annotation.boxes.map {
            CGRect(x: $0.xPt, y: $0.yPt, width: $0.widthPt, height: $0.heightPt)
        }, page: page)
        documentRanges[annotation.id] = range
        return range
    }

    /// File-owned and adopted markup share page-space quads. An adopted mark's 0...0 range
    /// is only a placeholder; it does not identify the first character of the quoted text.
    package func span(overlapping regions: [CGRect], page: TextPage) -> Range<Int>? {
        let records = regions.map { region in
            LyraReaderBindings.TextRectRecord(
                xPt: Double(region.minX), yPt: Double(region.minY),
                widthPt: Double(region.width), heightPt: Double(region.height))
        }
        guard let range = annotationSpanOverlapping(
            chars: textDomainChars(page), regions: records)
        else { return nil }
        return Int(range.start)..<Int(range.end)
    }

    package func span(indices: [Int], page: TextPage) -> Range<Int>? {
        guard let lower = indices.min(), let upper = indices.max(),
              lower >= 0, upper >= lower,
              lower <= Int(UInt32.max), upper <= Int(UInt32.max) else { return nil }
        guard let range = annotationSpanIndices(
            chars: textDomainChars(page), start: UInt32(lower), end: UInt32(upper))
        else { return nil }
        return Int(range.start)..<Int(range.end)
    }

    package func sentence(containing mark: Range<Int>) -> Range<Int> {
        let range = annotationSentenceContaining(
            sentences: sentences.map {
                LyraReaderBindings.TextRange(start: UInt32($0.lowerBound),
                                             end: UInt32($0.upperBound))
            },
            start: UInt32(clamping: mark.lowerBound),
            end: UInt32(clamping: mark.upperBound))
        return Int(range.start)..<Int(range.end)
    }
}

package enum AnnotationSource: Hashable {
    case document(String), own(UUID)
    var key: String {
        switch self { case .document(let id): "pdf-\(id)"; case .own(let id): "own-\(id)" }
    }
}

package struct PassageMark: Identifiable {
    package var id: String { source.key }
    package let source: AnnotationSource
    package var range: Range<Int>
    package let kind: AppState.Annotation.Kind
    package let color: AnnotationColor
    package let opacity: Double
    package let note: String
    package let author: String?
    package let date: String?
}

package struct AnnotationPassage: Identifiable {
    package let id: String
    package let page: Int
    package let text: String
    package let start: Int
    package let marks: [PassageMark]

    @MainActor package func attributed(appearance: PaperAppearance) -> AttributedString {
        var result = AttributedString(text)
        for mark in marks {
            let range = NSRange(location: max(0, mark.range.lowerBound - start), length: mark.range.count)
            guard let swiftRange = Range(range, in: text),
                  let lower = AttributedString.Index(swiftRange.lowerBound, within: result),
                  let upper = AttributedString.Index(swiftRange.upperBound, within: result) else { continue }
            let span = lower..<upper
            let color = Color(nsColor: appearance.displayColor(mark.color.nsColor.withAlphaComponent(mark.opacity)))
            switch mark.kind {
            case .highlight: result[span].backgroundColor = color
            case .underline: result[span].swiftUI.underlineStyle = Text.LineStyle(color: color)
            case .strikeout: result[span].swiftUI.strikethroughStyle = Text.LineStyle(color: color)
            default: break
            }
        }
        return result
    }

    @MainActor package static func build(document: [DocumentAnnotation], own: [AppState.Annotation],
                                 pages: [Int: TextPage], maps: inout [Int: AnnotationSentenceMap]) -> [Self] {
        // Requests stay in the sidebar's order: document annotations first, then this reader's
        // own marks. The Rust page call resolves every span from one character-array transfer,
        // then `NLTokenizer` ranges turn spans into sentences and merged clusters.
        struct Entry {
            let mark: PassageMark
            let request: AnnotationSpanRequestRecord
        }
        var grouped: [Int: [Entry]] = [:]
        for annotation in document where annotation.visible && !annotation.isReply
            && annotation.drawing == .markup {
            guard pages[annotation.page] != nil, maps[annotation.page] != nil else { continue }
            let kind: AppState.Annotation.Kind = ["underline", "squiggly"].contains(annotation.kind)
                ? .underline : (annotation.kind == "strikeout" ? .strikeout : .highlight)
            let mark = PassageMark(source: .document(annotation.id), range: 0..<0, kind: kind,
                color: annotation.color ?? .init(red: 255, green: 221, blue: 90, alpha: 255),
                opacity: annotation.opacity ?? 1, note: annotation.contents ?? "",
                author: annotation.author, date: annotation.displayDate)
            let request = AnnotationSpanRequestRecord(
                id: mark.id,
                quads: annotation.boxes.map {
                    LyraReaderBindings.TextRectRecord(
                        xPt: Double($0.xPt), yPt: Double($0.yPt),
                        widthPt: Double($0.widthPt), heightPt: Double($0.heightPt))
                },
                start: 0, end: 0)
            grouped[annotation.page, default: []].append(
                Entry(mark: mark, request: request))
        }
        for annotation in own where annotation.kind.isTextMarkup {
            guard maps[annotation.page] != nil, let page = pages[annotation.page] else { continue }
            let request: AnnotationSpanRequestRecord
            if let quads = annotation.fileQuads, !quads.isEmpty {
                request = AnnotationSpanRequestRecord(
                    id: "own-\(annotation.id.uuidString.lowercased())",
                    quads: quads.map {
                        LyraReaderBindings.TextRectRecord(
                            xPt: $0.x, yPt: $0.y, widthPt: $0.width, heightPt: $0.height)
                    },
                    start: 0, end: 0)
            } else {
                guard annotation.start >= 0, annotation.start < page.chars.count,
                      annotation.start <= annotation.end else { continue }
                request = AnnotationSpanRequestRecord(
                    id: "own-\(annotation.id.uuidString.lowercased())", quads: [],
                    start: UInt32(annotation.start),
                    end: UInt32(min(annotation.end, page.chars.count - 1)))
            }
            let mark = PassageMark(source: .own(annotation.id), range: 0..<0,
                kind: annotation.kind, color: annotation.color,
                opacity: Double(annotation.color.alpha) / 255,
                note: annotation.note, author: nil,
                date: annotation.createdAt.formatted(date: .abbreviated, time: .shortened))
            grouped[annotation.page, default: []].append(
                Entry(mark: mark, request: request))
        }

        var result: [Self] = []
        for page in grouped.keys.sorted() {
            guard let textPage = pages[page] else { continue }
            let entries = grouped[page]!
            let resolved = annotationPage(
                chars: textDomainChars(textPage), requests: entries.map(\.request))
            // Reuse the tokenized map when the page text is unchanged; after a content edit the
            // stored map is stale, and the spans above are always from the current page.
            var map = maps[page] ?? AnnotationSentenceMap(record: resolved.textMap)
            if map.text != resolved.textMap.text {
                map = AnnotationSentenceMap(record: resolved.textMap)
                maps[page] = map
            }
            let clusters = annotationClusters(
                text: map.text,
                spans: resolved.spans,
                sentences: map.sentences.map {
                    LyraReaderBindings.TextRange(start: UInt32($0.lowerBound),
                                                 end: UInt32($0.upperBound))
                })
            for cluster in clusters {
                var marks: [PassageMark] = []
                marks.reserveCapacity(cluster.markIndices.count)
                for index in cluster.markIndices {
                    var mark = entries[Int(index)].mark
                    // The mark keeps its own span; the cluster range only decides the excerpt
                    // text. Overlapping marks in one sentence therefore keep their own colours.
                    if let span = resolved.spans[Int(index)].range {
                        mark.range = Int(span.start)..<Int(span.end)
                    }
                    marks.append(mark)
                }
                result.append(Self(id: "\(page):\(cluster.start)", page: page,
                    text: cluster.text, start: Int(cluster.start), marks: marks))
            }
        }
        return result
    }
}

package struct AnnotationSidebarPage: Identifiable {
    package let id: Int
    package let rows: [Row]
    package let annotationCount: Int
    package enum Row: Identifiable {
        case passage(AnnotationPassage), document(AnnotationPanelRow), own(AppState.Annotation)
        indirect case thread(root: Row, replies: [AnnotationPanelRow])
        package var id: String {
            switch self {
            case .passage(let value): "passage-\(value.id)"
            case .document(let value): "document-\(value.id)"
            case .own(let value): "own-\(value.id)"
            case .thread(let root, _): root.id
            }
        }
        package func contains(_ source: AnnotationSource) -> Bool {
            switch self {
            case .passage(let value): value.marks.contains { $0.source == source }
            case .document(let value): source == .document(value.id)
            case .own(let value): source == .own(value.id)
            case .thread(let root, let replies): root.contains(source) || replies.contains { source == .document($0.id) }
            }
        }
    }

    @MainActor package static func build(passages: [AnnotationPassage], document: [DocumentAnnotation],
                                 own: [AppState.Annotation], stickyNotesOnly: Bool = false,
                                 editingID: UUID? = nil) -> [Self] {
        // Filter individual marks before grouping. A sentence can contain both
        // a commented highlight and unrelated marks with their own replies.
        var notes: Set<AnnotationSource> = []
        if stickyNotesOnly {
            for item in document where item.drawing == .noteIcon || item.hasInlineNote {
                notes.insert(.document(item.id))
            }
            for item in own where item.kind == .stickyNote || (item.kind.isTextMarkup &&
                (item.id == editingID || !item.note.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty)) {
                notes.insert(.own(item.id))
            }
        }
        var bySource: [AnnotationSource: AnnotationPassage] = [:]
        for passage in passages {
            let filtered = stickyNotesOnly ? AnnotationPassage(id: passage.id, page: passage.page,
                text: passage.text, start: passage.start, marks: passage.marks.filter { notes.contains($0.source) })
                : passage
            for mark in filtered.marks { bySource[mark.source] = filtered }
        }
        var emitted: [String: (page: Int, index: Int)] = [:]
        var rows: [Int: [Row]] = [:]
        var counts: [Int: Int] = [:]
        func append(source: AnnotationSource, page: Int, fallback: Row) -> (page: Int, index: Int) {
            counts[page, default: 0] += 1
            if let passage = bySource[source], let existing = emitted[passage.id] { return existing }
            let position = (page: page, index: rows[page, default: []].count)
            if let passage = bySource[source] {
                emitted[passage.id] = position
                rows[page, default: []].append(.passage(passage))
            } else { rows[page, default: []].append(fallback) }
            return position
        }
        func attach(_ replies: [AnnotationPanelRow], to position: (page: Int, index: Int)) {
            guard !replies.isEmpty else { return }
            // Positions come from append; the arrays only grow or replace existing items.
            let root = rows[position.page]![position.index]
            if case .thread(let parent, let existing) = root {
                rows[position.page]![position.index] = .thread(root: parent, replies: existing + replies)
            } else { rows[position.page]![position.index] = .thread(root: root, replies: replies) }
            counts[position.page, default: 0] += replies.count
        }
        var adoptedParents: [String: Int] = [:]
        for annotation in own {
            if let identity = annotation.fileIdentity { adoptedParents[identity] = annotation.page }
        }
        let panel = AnnotationPanelModel.build(from: document, adoptedParents: adoptedParents)
        for section in panel.sections {
            var parent: (page: Int, index: Int)?
            for row in section.rows {
                if row.depth == 0 {
                    if stickyNotesOnly && !notes.contains(.document(row.id)) {
                        parent = nil
                        continue
                    }
                    parent = append(source: .document(row.id), page: section.page, fallback: .document(row))
                } else if let parent { attach([row], to: parent) }
            }
        }
        for annotation in own where !stickyNotesOnly || notes.contains(.own(annotation.id)) {
            let position = append(source: .own(annotation.id), page: annotation.page, fallback: .own(annotation))
            if let identity = annotation.fileIdentity { attach(panel.adoptedReplies[identity] ?? [], to: position) }
        }
        return rows.keys.sorted().map { Self(id: $0, rows: rows[$0]!, annotationCount: counts[$0] ?? 0) }
    }
}
