import AppKit
@testable import LyraReaderKit
import Foundation
import LyraReaderBindings

// Frozen behavioural oracle for the three text-domain features that are moving to
// `lyra-reader-text`:
//
//   * in-place translation paragraph blocks and targets;
//   * citation title extraction and display-title case;
//   * annotation passage map text, spans and sentence clusters.
//
// The oracle is generated from the **current Swift implementations** and is the reference the
// Rust port must reproduce. It deliberately stores the page character boxes as well as every
// output field, so the Rust test can rebuild the same page without a PDF dependency.
//
// Modes (the check binary is not a product UI):
//   `--write-text-domain-oracle <root>`  regenerate `tests/fixtures/text-domain-oracle.json`
//   `--check-text-domain-oracle <root>`  recompute and compare, field by field
//
// Floats are compared by their IEEE-754 bit pattern after a JSON round trip, so a rounding
// change of one ulp fails even when both sides print the same decimal prefix.
extension ReaderChecks {
    @MainActor static func writeTextDomainOracle(root: URL) async throws {
        let oracle = try await textDomainOracle(root: root)
        let data = try JSONSerialization.data(
            withJSONObject: oracle, options: [.prettyPrinted, .sortedKeys, .withoutEscapingSlashes])
        let destination = root.appendingPathComponent("tests/fixtures/text-domain-oracle.json")
        try data.write(to: destination, options: .atomic)
        print("PASS: wrote text-domain oracle to \(destination.path)")
    }

    @MainActor static func checkTextDomainOracle(root: URL) async throws {
        let fixture = root.appendingPathComponent("tests/fixtures/text-domain-oracle.json")
        let data = try Data(contentsOf: fixture)
        guard let expected = try JSONSerialization.jsonObject(with: data) as? [String: Any] else {
            throw oracleError("the text-domain oracle root is not a JSON object")
        }
        let actual = try await textDomainOracle(root: root)
        var mismatches: [String] = []
        compareOracle(expected, actual, path: "$", into: &mismatches)
        guard mismatches.isEmpty else {
            throw oracleError(
                "\(mismatches.count) text-domain oracle mismatch(es):\n"
                    + mismatches.prefix(40).joined(separator: "\n"))
        }
        print("PASS: Swift text-domain behaviour matches every frozen oracle field")
    }

    // MARK: - Collection

    @MainActor private static func textDomainOracle(root: URL) async throws -> [String: Any] {
        [
            "description": "Frozen Swift oracle for translation blocks/targets, citation title "
                + "extraction and display-title case, and annotation passage maps/spans/clusters.",
            "version": 1,
            "translation": try await translationOracle(root: root),
            "preview": previewOracle(),
            "annotations": try await annotationOracle(root: root),
        ]
    }

    // MARK: - Translation

    @MainActor private static func translationOracle(root: URL) async throws -> [String: Any] {
        let fixtures: [(name: String, file: String, pages: [Int])] = [
            ("text-page", "text-page.pdf", [0]),
            ("multipage", "multipage.pdf", [0, 1, 2]),
            ("two-column-body", "two-column-body.pdf", [0]),
        ]
        var pages: [[String: Any]] = []
        for fixture in fixtures {
            let url = root.appendingPathComponent("tests/fixtures/\(fixture.file)")
            let pagesByName = try await translationPages(url: url, fixture: fixture.name,
                                                         pages: fixture.pages)
            pages.append(contentsOf: pagesByName)
        }
        return ["pages": pages]
    }

    @MainActor private static func translationPages(
        url: URL, fixture: String, pages: [Int]
    ) async throws -> [[String: Any]] {
        let engine = LyraReaderBindings.LyraReaderEngine()
        let document = try engine.openDocument(path: url.path, password: nil)
        var result: [[String: Any]] = []
        for page in pages {
            let record = try document.textPage(page: UInt32(page))
            // The oracle is the Swift reference implementation: build a page with no Rust
            // selection handle so `blocks`/`targets` use the local line model.
            let textPage = textPageRecord(record)
            let blocks = TranslationBlockDetector.blocks(page: page, textPage: textPage)
            let selections = translationSelections(blocks: blocks, characterCount: textPage.chars.count)
            var targets: [[String: Any]] = []
            for selection in selections {
                let resolved = TranslationTargetResolver.targets(
                    page: page, range: selection, textPage: textPage)
                targets.append([
                    "selection": [selection.lowerBound, selection.upperBound],
                    "targets": resolved.map { translationTargetJSON($0) },
                ])
            }
            result.append([
                "name": "\(fixture)-p\(page)",
                "page": page,
                "chars": textPage.chars.map {
                    [$0.unicode, $0.xPt, $0.yPt, $0.widthPt, $0.heightPt]
                },
                "blocks": blocks.map { translationBlockJSON($0) },
                "targets": targets,
            ])
        }
        return result
    }

    /// Selections chosen to exercise block batching, the free-selection fallback, whitespace
    /// trimming, clamping and the multi-column rule. The list is deterministic from the page.
    @MainActor private static func translationSelections(
        blocks: [TranslationBlock], characterCount: Int
    ) -> [ClosedRange<Int>] {
        guard characterCount > 0 else { return [] }
        var selections: [ClosedRange<Int>] = [0...(characterCount - 1)]
        if let first = blocks.first {
            selections.append(first.range)
            selections.append(first.range.lowerBound...min(first.range.lowerBound + 3,
                                                           characterCount - 1))
            selections.append(max(0, first.range.lowerBound - 2)...first.range.upperBound)
        }
        if blocks.count >= 2 {
            let start = blocks[0].range.lowerBound
            let end = blocks[1].range.upperBound
            selections.append(start...end)
            selections.append(blocks[1].range)
        }
        if let last = blocks.last {
            let lower = max(0, last.range.lowerBound + 1)
            let upper = min(characterCount - 1, last.range.upperBound + 2)
            if lower <= upper { selections.append(lower...upper) }
        }
        return selections
    }

    @MainActor private static func translationBlockJSON(_ block: TranslationBlock) -> [String: Any] {
        [
            "page": block.page,
            "range": [block.range.lowerBound, block.range.upperBound],
            "rect": rectJSON(block.rect),
            "lineRects": block.lineRects.map(rectJSON),
            "sourceText": block.sourceText,
            "sourceFontPt": block.sourceFontPt,
        ]
    }

    @MainActor private static func translationTargetJSON(_ target: TranslationTarget) -> [String: Any] {
        [
            "page": target.page,
            "range": [target.range.lowerBound, target.range.upperBound],
            "rect": rectJSON(target.rect),
            "lineRects": target.lineRects.map(rectJSON),
            "sourceText": target.sourceText,
            "sourceFontPt": target.sourceFontPt,
            "isBlock": target.isBlock,
        ]
    }

    @MainActor private static func rectJSON(_ rect: CGRect) -> [Double] {
        [Double(rect.minX), Double(rect.minY), Double(rect.width), Double(rect.height)]
    }

    // MARK: - Preview titles

    @MainActor private static func previewOracle() -> [[String: Any]] {
        // Bibliography shapes from real producers, plus the malformed forms the parser must
        // reject without inventing metadata. Entries are kept as raw strings so the Rust test
        // consumes exactly what Swift consumed.
        let raw: [String] = [
            "[7] N. Mahmood, N. Ghorbani, N. F. Troje, G. Pons-Moll, and M. J. Black, "
                + "“AMASS: Archive of motion capture as surface shapes,” in Proceedings of the "
                + "IEEE/CVF International Conference on Computer Vision (ICCV), 2019, pp. 5442–5451.",
            "[7] N. Mahmood et al. “AMASS: Archive of motion capture as surface shapes.” ICCV, 2019.",
            "[7] N. Mahmood et al. \"AMASS: Archive of motion capture as surface shapes.\" ICCV, 2019.",
            "[1] A. Author, “AMASS,” Journal, 2019.",
            "[1] A. Author, \"What moves? Learning in 3D,\" in Proceedings, 2024.",
            "[1] A. Author, “Learning \"Motion\" with NeRF,” Journal, 2024.",
            "[12] A. Author and B. Writer. A useful research title. Journal, 2024.",
            "A. Author. Learning from motion, \"a study\" in 3D. Journal, 2024.",
            "[3] J. Smith, Jr. and K. L. Jones. “Flow matching for generative modeling.” ICLR, 2023.",
            "[4] A. B. C. Researcher, D. E. Engineer, “Learning with NeRF and iPhone: a study of 3D "
                + "motion,” in Proc. CVPR, 2024, pp. 1–10.",
            "[5] É. Dumas and 王小明, “Unicode and acronyms: CNN, LSTM and 3D,” Journal, 2022.",
            "[6] A. Author, “A title that wraps across a hard line\n break in the PDF text layer,” "
                + "Journal, 2021.",
            "[8] A. Author, “Title with a trailing comma,” Journal, 2020.",
            "[9] A. Author, “Title with an internal, comma and a colon: a study,” Journal, 2020.",
            "[10] A. Author, \"\" Journal, 2020.",
            "[11] A. Author, “” Journal, 2020.",
            "[12] A. Author, “Unclosed title, Journal, 2020.",
            "A. Author, “Unclosed, \"Later proper title,\" Journal.",
            "A. Author, “Unclosed. \"Straight title,\" Journal, 2024.",
            "A. Author, “Unclosed quote and then \"Another proper title,\" Journal, 2024.",
            "A. Author, “Unclosed, \"Later proper title,\" Journal, 2024. Extra text.",
            "[١٢] A. Author, “Unicode label title,” Journal, 2024.",
            "[１２] A. Author, \"Fullwidth label title,\" Journal, 2024.",
            "[13] A. Author. In Proceedings of a Conference. 2024.",
            "[14] A. Author. proceedings of a workshop. 2024.",
            "Unstructured citation",
            "A. Author and B. Writer",
            "[15] A. Author. “” . 2024.",
            "[16] A. Author, “A title longer than four hundred characters "
                + String(repeating: "with padding ", count: 30) + ",” Journal, 2024.",
            "J. Doe, “When initials, Jr. and e.g. do not split a sentence,” Journal, 2020.",
            "J. Doe. When initials, Jr. and e.g. do not split a sentence. Journal, 2020.",
            "2020. A year that looks like a sentence. Journal.",
            "[17] A. Author, “A title with an ellipsis… and Unicode — dashes,” Journal, 2020.",
            "[18] A. Author, “A title ending with a question?,” Journal, 2020.",
            "[19] A. Author, “A title ending with an exclamation!,” Journal, 2020.",
            "[20] A. Author, “A title with an abbreviation etc. inside,” Journal, 2020.",
        ]
        return raw.map { entry in
            let title = ReferencePreviewLayout.citationTitle(from: entry)
            return [
                "raw": entry,
                "title": title.map { $0 as Any } ?? NSNull(),
                "heading": title.map(ReferencePreviewLayout.displayTitle) ?? "Reference",
            ]
        }
    }

    // MARK: - Annotation passages

    @MainActor private static func annotationOracle(root: URL) async throws -> [[String: Any]] {
        var cases: [[String: Any]] = []
        // Existing synthetic page: a line-number gutter interleaved with a wrapped title.
        cases.append(try syntheticGutterCase())
        // Paragraph gap, Unicode and a zero-width space: the map text must keep the space
        // character (it is not Unicode White_Space) while the line join inserts "\n\n".
        cases.append(try syntheticParagraphCase())
        // Real PDFs that carry markup annotations, so quads and multi-line ranges are exercised
        // on glyph boxes produced by PDFium rather than by the checker.
        for name in ["annotated.pdf", "annotated-replies.pdf", "annotated-inline-notes.pdf"] {
            let url = root.appendingPathComponent("tests/fixtures/\(name)")
            if let value = try await documentAnnotationCase(url: url, name: name) {
                cases.append(value)
            }
        }
        return cases
    }

    @MainActor private static func syntheticGutterCase() throws -> [String: Any] {
        let titleLines = ["A 🙂 multi-line title", "with visual demonstrations"]
        var chars: [LyraReaderKit.TextChar] = []
        func append(_ value: String, x: CGFloat, y: CGFloat) {
            var cursor = x
            for scalar in value.unicodeScalars {
                chars.append(LyraReaderKit.TextChar(unicode: scalar.value, xPt: cursor, yPt: y,
                                      widthPt: 6, heightPt: 12))
                cursor += 6
            }
            chars.append(LyraReaderKit.TextChar(unicode: 10, xPt: cursor, yPt: y, widthPt: 0, heightPt: 0))
        }
        for index in 0..<6 { append(String(format: "%03d", index), x: 10, y: 40 + CGFloat(index) * 18) }
        for (index, line) in titleLines.enumerated() { append(line, x: 60, y: 40 + CGFloat(index) * 18) }
        let bodyStart = chars.count
        append("A separate body sentence. It has two sentences!", x: 60, y: 160)
        let page = LyraReaderKit.TextPage(page: 0, chars: chars, text: "", hasUnicodeMapError: false)
        let quads = titleLines.enumerated().map { index, line in
            AppState.Annotation.StoredRect(
                x: 60, y: Double(40 + index * 18),
                width: Double(line.unicodeScalars.count) * 6, height: 12)
        }
        let own: [AppState.Annotation] = [
            AppState.Annotation(
                id: UUID(uuidString: "00000000-0000-4000-8000-000000000001")!,
                page: 0, start: 0, end: 0,
                color: AppState.highlightPalette[0].color, note: "",
                createdAt: Date(timeIntervalSince1970: 0), fileIdentity: "nm:title",
                fileQuads: quads),
            AppState.Annotation(
                id: UUID(uuidString: "00000000-0000-4000-8000-000000000002")!,
                page: 0, start: bodyStart, end: chars.count - 2,
                color: AppState.highlightPalette[0].color, note: "",
                createdAt: Date(timeIntervalSince1970: 0)),
            AppState.Annotation(
                id: UUID(uuidString: "00000000-0000-4000-8000-000000000003")!,
                page: 0, start: 0, end: 0,
                color: AppState.highlightPalette[0].color, note: "",
                createdAt: Date(timeIntervalSince1970: 0), fileIdentity: "nm:missing",
                fileQuads: [.init(x: 500, y: 500, width: 20, height: 12)]),
        ]
        return try annotationCase(
            name: "synthetic-gutter", page: page, document: [], own: own)
    }

    @MainActor private static func syntheticParagraphCase() throws -> [String: Any] {
        var chars: [LyraReaderKit.TextChar] = []
        func append(_ value: String, x: CGFloat, y: CGFloat) {
            var cursor = x
            for scalar in value.unicodeScalars {
                let width: CGFloat = scalar == " " ? 3 : 6
                chars.append(LyraReaderKit.TextChar(unicode: scalar.value, xPt: cursor, yPt: y,
                                      widthPt: width, heightPt: 12))
                cursor += width
            }
            chars.append(LyraReaderKit.TextChar(unicode: 10, xPt: cursor, yPt: y, widthPt: 0, heightPt: 0))
        }
        append("First paragraph has one sentence.", x: 60, y: 40)
        append("It wraps onto a second line.", x: 60, y: 56)
        // A blank paragraph: the next text starts after a gap wider than the join threshold.
        append("Second paragraph starts after the gap, with 漢字 and café.", x: 60, y: 100)
        append("Zero\u{200B}width\u{200B}space stays in the map text.", x: 60, y: 116)
        let page = LyraReaderKit.TextPage(page: 3, chars: chars, text: "", hasUnicodeMapError: false)
        let own: [AppState.Annotation] = [
            AppState.Annotation(
                id: UUID(uuidString: "00000000-0000-4000-8000-000000000011")!,
                page: 3, start: 0, end: 34,
                color: AppState.highlightPalette[1].color, note: "first",
                createdAt: Date(timeIntervalSince1970: 0)),
            AppState.Annotation(
                id: UUID(uuidString: "00000000-0000-4000-8000-000000000012")!,
                page: 3, start: 0, end: 0,
                color: AppState.highlightPalette[2].color, note: "quad",
                createdAt: Date(timeIntervalSince1970: 0),
                fileQuads: [
                    .init(x: 60, y: 100, width: 180, height: 12),
                    .init(x: 60, y: 116, width: 180, height: 12),
                ]),
            AppState.Annotation(
                id: UUID(uuidString: "00000000-0000-4000-8000-000000000013")!,
                page: 3, start: 0, end: 0,
                color: AppState.highlightPalette[3].color, note: "degenerate",
                createdAt: Date(timeIntervalSince1970: 0),
                fileQuads: [.init(x: 60, y: 100, width: 0, height: 12)]),
        ]
        return try annotationCase(
            name: "synthetic-paragraph", page: page, document: [], own: own)
    }

    @MainActor private static func documentAnnotationCase(
        url: URL, name: String
    ) async throws -> [String: Any]? {
        let engine = try RustEngine()
        _ = try engine.openDocument(at: url)
        let annotations = try await engine.annotations()
        var byPage: [Int: [DocumentAnnotation]] = [:]
        for annotation in annotations
        where annotation.visible && !annotation.isReply && annotation.drawing == .markup {
            byPage[annotation.page, default: []].append(annotation)
        }
        guard let pageIndex = byPage.keys.sorted().first, let marks = byPage[pageIndex],
              !marks.isEmpty else { return nil }
        let ffiEngine = LyraReaderBindings.LyraReaderEngine()
        let ffiDocument = try ffiEngine.openDocument(path: url.path, password: nil)
        let page = textPageRecord(try ffiDocument.textPage(page: UInt32(pageIndex)))
        return try annotationCase(
            name: "pdf-\(name)-p\(pageIndex)", page: page, document: marks, own: [])
    }

    /// Runs the production `AnnotationPassage.build` plus the map's own span entry points and
    /// freezes every field the sidebar, prompt and cache can see.
    @MainActor private static func annotationCase(
        name: String, page: LyraReaderKit.TextPage, document: [DocumentAnnotation],
        own: [AppState.Annotation]
    ) throws -> [String: Any] {
        var maps: [Int: AnnotationSentenceMap] = [:]
        var map = AnnotationSentenceMap(page)
        maps[page.page] = map
        let passages = AnnotationPassage.build(
            document: document, own: own, pages: [page.page: page], maps: &maps)

        var requests: [[String: Any]] = []
        var spans: [[String: Any]] = []
        for annotation in document {
            let quads = annotation.boxes.map {
                [$0.xPt, $0.yPt, $0.widthPt, $0.heightPt]
            }
            let id = "pdf-\(annotation.id)"
            requests.append([
                "id": id, "quads": quads, "start": 0, "end": 0,
            ])
            let range = map.range(for: annotation, page: page)
            spans.append(["id": id, "range": range.map { [$0.lowerBound, $0.upperBound] } ?? NSNull()])
        }
        for annotation in own where annotation.kind.isTextMarkup {
            let quads = (annotation.fileQuads ?? []).map {
                [$0.x, $0.y, $0.width, $0.height]
            }
            let id = "own-\(annotation.id.uuidString.lowercased())"
            requests.append([
                "id": id, "quads": quads,
                "start": annotation.start, "end": annotation.end,
            ])
            let range: Range<Int>?
            if let fileQuads = annotation.fileQuads, !fileQuads.isEmpty {
                range = map.span(overlapping: fileQuads.map {
                    CGRect(x: $0.x, y: $0.y, width: $0.width, height: $0.height)
                }, page: page)
            } else if annotation.start >= 0, annotation.start < page.chars.count,
                      annotation.start <= annotation.end {
                range = map.span(indices: Array(
                    annotation.start...min(annotation.end, page.chars.count - 1)), page: page)
            } else {
                range = nil
            }
            spans.append(["id": id, "range": range.map { [$0.lowerBound, $0.upperBound] } ?? NSNull()])
        }

        let clusters = passages.map { passage in
            [
                "start": passage.start,
                "text": passage.text,
                "ids": passage.marks.map { $0.id },
            ] as [String: Any]
        }
        let offsets = map.offsets.keys.sorted().map { index -> [Int] in
            let range = map.offsets[index]!
            return [index, range.lowerBound, range.upperBound]
        }
        return [
            "name": name,
            "page": page.page,
            "chars": page.chars.map {
                [$0.unicode, $0.xPt, $0.yPt, $0.widthPt, $0.heightPt]
            },
            "requests": requests,
            "sentences": map.sentences.map { [$0.lowerBound, $0.upperBound] },
            "mapText": map.text,
            "offsets": offsets,
            "spans": spans,
            "clusters": clusters,
        ]
    }

    // MARK: - Comparison

    /// Exact structural comparison. Numbers are compared as the bit pattern of their Double
    /// value, so `-0.0` and `0.0` differ and no tolerance is applied anywhere.
    private static func compareOracle(
        _ expected: Any, _ actual: Any, path: String, into mismatches: inout [String]
    ) {
        if expected is NSNull || actual is NSNull {
            if !(expected is NSNull && actual is NSNull) {
                mismatches.append("\(path): expected \(describe(expected)), got \(describe(actual))")
            }
            return
        }
        if let expected = expected as? NSNumber, let actual = actual as? NSNumber {
            let lhs = expected.doubleValue.bitPattern
            let rhs = actual.doubleValue.bitPattern
            if lhs != rhs {
                mismatches.append(
                    "\(path): expected \(expected.doubleValue), got \(actual.doubleValue)")
            }
            return
        }
        if let expected = expected as? String, let actual = actual as? String {
            if expected != actual {
                mismatches.append("\(path): expected \(quoted(expected)), got \(quoted(actual))")
            }
            return
        }
        if let expected = expected as? [Any], let actual = actual as? [Any] {
            guard expected.count == actual.count else {
                mismatches.append(
                    "\(path): expected \(expected.count) element(s), got \(actual.count)")
                return
            }
            for (index, pair) in zip(expected, actual).enumerated() {
                compareOracle(pair.0, pair.1, path: "\(path)[\(index)]", into: &mismatches)
            }
            return
        }
        if let expected = expected as? [String: Any], let actual = actual as? [String: Any] {
            let keys = Set(expected.keys).union(actual.keys).sorted()
            for key in keys {
                guard let lhs = expected[key], let rhs = actual[key] else {
                    mismatches.append("\(path).\(key): missing on one side")
                    continue
                }
                compareOracle(lhs, rhs, path: "\(path).\(key)", into: &mismatches)
            }
            return
        }
        mismatches.append("\(path): type mismatch \(type(of: expected)) vs \(type(of: actual))")
    }

    private static func describe(_ value: Any) -> String {
        if value is NSNull { return "null" }
        if let value = value as? String { return quoted(value) }
        if let value = value as? NSNumber { return "\(value.doubleValue)" }
        if let value = value as? [Any] { return "array(\(value.count))" }
        if let value = value as? [String: Any] { return "object(\(value.count))" }
        return String(describing: type(of: value))
    }

    private static func quoted(_ value: String) -> String {
        guard value.count > 120 else { return "\"\(value)\"" }
        return "\"\(value.prefix(60))…\(value.suffix(40))\""
    }

    /// The Swift page model for an FFI record, carrying the same selection exclusions the
    /// production loading path uses.
    @MainActor private static func textPageRecord(
        _ record: LyraReaderBindings.TextPage
    ) -> LyraReaderKit.TextPage {
        LyraReaderKit.TextPage(
            page: Int(record.page),
            chars: record.chars.map {
                LyraReaderKit.TextChar(unicode: $0.unicode, xPt: CGFloat($0.xPt), yPt: CGFloat($0.yPt),
                         widthPt: CGFloat($0.widthPt), heightPt: CGFloat($0.heightPt))
            },
            text: record.text,
            hasUnicodeMapError: record.hasUnicodeMapError,
            selectionExcludedIndices: record.selectionExcludedIndices.map(Int.init))
    }

    private static func oracleError(_ message: String) -> NSError {
        NSError(domain: "LyraReaderTextDomainOracle", code: 1,
                userInfo: [NSLocalizedDescriptionKey: message])
    }
}
