@testable import LyraReaderKit
import CoreGraphics
import Foundation
import LyraReaderBindings

// Frozen matrix for the file-annotation adoption rules that moved from `AppState` to
// `lyra-reader-edit::adoption`.
//
// `tests/fixtures/annotation-adoption-matrix.json` was generated from the **pre-refactor Swift**
// implementation: every case carries the input facts, and the exact `annotations.json` bytes the
// old rule produced (or the sentence the old shell showed when it refused). The Rust test
// `adoption::tests::golden_matrix_matches_the_frozen_swift_oracle` replays the same inputs
// through the Rust rule and compares byte for byte; this check replays them through the real
// Swift consumer (`AppState.adoptedAnnotation` → FFI → cache encoder) so the wiring is covered
// too, not just the rule.
//
// Unlike the text-domain oracle there is no write mode: the fixture is an oracle, not a
// generated expectation, and a rule change must fail this check rather than update it.
extension ReaderChecks {
    @MainActor static func checkAnnotationAdoptionMatrix(root: URL) throws {
        let fixtureURL = root.appendingPathComponent(
            "tests/fixtures/annotation-adoption-matrix.json")
        let data = try Data(contentsOf: fixtureURL)
        guard let fixture = try JSONSerialization.jsonObject(with: data) as? [String: Any],
              let cases = fixture["cases"] as? [[String: Any]],
              let id = fixture["id"] as? String,
              let createdAt = (fixture["created_at"] as? NSNumber)?.doubleValue,
              let paletteRecords = fixture["palette"] as? [[String: Any]] else {
            throw adoptionError("\(fixtureURL.lastPathComponent) has an unexpected shape")
        }
        let palette = try paletteRecords.map { record in
            AnnotationRecordColor(
                red: try adoptionUInt8(record, "red"),
                green: try adoptionUInt8(record, "green"),
                blue: try adoptionUInt8(record, "blue"),
                alpha: try adoptionUInt8(record, "alpha"))
        }
        var adoptedCount = 0
        var refusedCount = 0
        for entry in cases {
            guard let name = entry["name"] as? String,
                  let input = entry["input"] as? [String: Any],
                  let expected = entry["expected"] as? [String: Any],
                  let status = expected["status"] as? String else {
                throw adoptionError("an adoption matrix case is missing its name, input or expected result")
            }
            let document = try adoptionDocument(from: input)
            switch AppState.adoptedAnnotation(
                from: document, id: try adoptionUUID(id), now: Date(timeIntervalSinceReferenceDate: createdAt)) {
            case .refused(let reason):
                guard status == "refused", let expectedReason = expected["reason"] as? String else {
                    throw adoptionError("\(name): the matrix adopted this case but the reader refused it (\(reason))")
                }
                guard reason == expectedReason else {
                    throw adoptionError(
                        "\(name): refusal text changed\n  expected: \(expectedReason)\n  actual:   \(reason)")
                }
                refusedCount += 1
            case .adopted(let annotation):
                guard status == "adopted", let expectedCache = expected["cache"] as? String else {
                    throw adoptionError("\(name): the matrix refused this case but the reader adopted it")
                }
                let bytes = try encodeAnnotationCache(
                    annotations: [AnnotationRecords.entry(annotation)],
                    bookmarks: [],
                    slots: [.annotation(id: id)],
                    palette: palette)
                let cache = String(decoding: bytes, as: UTF8.self)
                guard cache == expectedCache else {
                    throw adoptionError(
                        "\(name): cached annotation record differs from the frozen Swift oracle\n"
                            + "  expected: \(expectedCache)\n  actual:   \(cache)")
                }
                adoptedCount += 1
            }
        }
        print("PASS: \(cases.count) file-annotation adoption cases match the frozen Swift oracle "
            + "(\(adoptedCount) adopted, \(refusedCount) refused)")
    }

    // MARK: - Fixture decoding

    private static func adoptionUUID(_ text: String) throws -> UUID {
        guard let id = UUID(uuidString: text) else {
            throw adoptionError("the fixture annotation id is not a UUID: \(text)")
        }
        return id
    }

    private static func adoptionUInt8(_ object: [String: Any], _ key: String) throws -> UInt8 {
        guard let value = (object[key] as? NSNumber)?.intValue, (0...255).contains(value) else {
            throw adoptionError("fixture colour channel '\(key)' is not an 8-bit value")
        }
        return UInt8(value)
    }

    private static func adoptionDouble(
        _ object: [String: Any], _ key: String
    ) throws -> Double {
        guard let value = (object[key] as? NSNumber)?.doubleValue else {
            throw adoptionError("fixture field '\(key)' is missing or not a number")
        }
        return value
    }

    private static func adoptionOptionalDouble(
        _ object: [String: Any], _ key: String
    ) -> Double? {
        (object[key] as? NSNumber)?.doubleValue
    }

    private static func adoptionPoint(_ object: [String: Any]) throws -> CGPoint {
        CGPoint(x: try adoptionDouble(object, "x"), y: try adoptionDouble(object, "y"))
    }

    private static func adoptionDocument(
        from input: [String: Any]
    ) throws -> DocumentAnnotation {
        guard let identity = input["file_identity"] as? String,
              let kind = input["kind"] as? String,
              let page = (input["page"] as? NSNumber)?.intValue,
              let rect = input["rect"] as? [String: Any],
              let quadObjects = input["quads"] as? [[String: Any]],
              let inkObjects = input["ink_paths"] as? [[[String: Any]]],
              let lineArrow = input["line_arrow"] as? Bool,
              let alignment = input["alignment"] as? String,
              let stampStyle = input["stamp_style"] as? String else {
            throw adoptionError("an adoption matrix input is missing a required field")
        }
        let quads = try quadObjects.map { box -> AnnotationQuadBox in
            return AnnotationQuadBox(
                xPt: try adoptionDouble(box, "x"),
                yPt: try adoptionDouble(box, "y"),
                widthPt: try adoptionDouble(box, "width"),
                heightPt: try adoptionDouble(box, "height"))
        }
        let inkPaths = try inkObjects.map { path in try path.map(adoptionPoint) }
        let lineStart = try (input["line_start"] as? [String: Any]).map(adoptionPoint)
        let lineEnd = try (input["line_end"] as? [String: Any]).map(adoptionPoint)
        let color: AnnotationColor? = try (input["color"] as? [String: Any]).map { record in
            AnnotationColor(
                red: try adoptionUInt8(record, "red"),
                green: try adoptionUInt8(record, "green"),
                blue: try adoptionUInt8(record, "blue"),
                alpha: 255)
        }
        let imageData = (input["stamp_image_data"] as? String).flatMap {
            Data(base64Encoded: $0)
        }
        let xPt = try adoptionDouble(rect, "x")
        let yPt = try adoptionDouble(rect, "y")
        let widthPt = try adoptionDouble(rect, "width")
        let heightPt = try adoptionDouble(rect, "height")
        let borderWidthPt = adoptionOptionalDouble(input, "border_width_pt").map { CGFloat($0) }
        let fontSizePt = adoptionOptionalDouble(input, "font_size_pt").map { CGFloat($0) }
        return DocumentAnnotation(
            id: identity,
            parentID: nil,
            isReply: false,
            hasPopup: false,
            kind: kind,
            page: page,
            xPt: xPt,
            yPt: yPt,
            widthPt: widthPt,
            heightPt: heightPt,
            quads: quads,
            inkPaths: inkPaths,
            lineStart: lineStart,
            lineEnd: lineEnd,
            lineArrow: lineArrow,
            borderWidthPt: borderWidthPt,
            color: color,
            opacity: adoptionOptionalDouble(input, "opacity"),
            blend: "normal",
            contents: input["contents"] as? String,
            author: nil,
            pageLabel: "Page \(page + 1)",
            modified: nil,
            pdfDisplayDate: nil,
            fontSizePt: fontSizePt,
            alignment: alignment,
            stampText: input["stamp_text"] as? String,
            stampStyle: stampStyle,
            stampImageData: imageData,
            stampImageEncoding: imageData == nil ? "" : "png",
            stampImageWidth: 0,
            stampImageHeight: 0,
            stampImageError: nil,
            drawing: .markup,
            skipReason: nil,
            visible: true,
            isMarkupAnnotation: false,
            isGeometryAnnotation: false,
            isNoteAnnotation: false,
            unsupportedEditReason: input["unsupported_edit_reason"] as? String)
    }

    private static func adoptionError(_ message: String) -> NSError {
        NSError(domain: "AnnotationAdoptionChecks", code: 1, userInfo: [
            NSLocalizedDescriptionKey: message,
        ])
    }
}
