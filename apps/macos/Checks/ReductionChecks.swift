import CoreGraphics
import Foundation
import LyraReaderBindings
import LyraReaderKit

extension ReaderChecks {
    /// Two independent RGB streams with identical samples, both drawn at 2 x 1.5 inches.
    /// Keeping the fixture in memory makes the four-quality check independent of local PDFs.
    private static func reductionFixture() -> Data {
        let pixels = Data((0..<(800 * 600 * 3)).map { UInt8(truncatingIfNeeded: $0 &* 37 ^ ($0 >> 8)) })
        let commands = "q 144 0 0 108 0 0 cm /A Do Q q 144 0 0 108 144 0 cm /B Do Q"
        let image = Data("""
        << /Type /XObject /Subtype /Image /Width 800 /Height 600 /ColorSpace /DeviceRGB /BitsPerComponent 8 /SMask 7 0 R /Length \(pixels.count) >>
        stream
        """.utf8) + Data([10]) + pixels + Data("\nendstream".utf8)
        let objects = [
            Data("<< /Type /Catalog /Pages 2 0 R >>".utf8),
            Data("<< /Type /Pages /Kids [3 0 R] /Count 1 >>".utf8),
            Data("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 288 108] /Resources << /XObject << /A 5 0 R /B 6 0 R >> >> /Contents 4 0 R >>".utf8),
            Data("<< /Length \(commands.utf8.count) >>\nstream\n\(commands)\nendstream".utf8),
            image, image,
            Data("<< /Type /XObject /Subtype /Image /Width 800 /Height 600 /ColorSpace /DeviceGray /BitsPerComponent 8 /Length 480000 >>\nstream\n".utf8)
                + Data(repeating: 255, count: 800 * 600) + Data("\nendstream".utf8)
        ]
        var data = Data("%PDF-1.7\n".utf8)
        var xref = "xref\n0 \(objects.count + 1)\n0000000000 65535 f \n"
        for (i, object) in objects.enumerated() {
            xref += String(format: "%010d 00000 n \n", data.count)
            data += Data("\(i + 1) 0 obj\n".utf8) + object + Data("\nendobj\n".utf8)
        }
        data += Data("\(xref)trailer\n<< /Size \(objects.count + 1) /Root 1 0 R >>\nstartxref\n\(data.count)\n%%EOF\n".utf8)
        return data
    }

    @MainActor static func reductionChecks(sample: URL? = nil) async throws {
        let files = FileManager.default
        let directory = files.temporaryDirectory.appendingPathComponent("reduction-\(UUID())")
        try files.createDirectory(at: directory, withIntermediateDirectories: true)
        defer {
            if ProcessInfo.processInfo.environment["LYRA_KEEP_REDUCTION_SCRATCH"] == "1" {
                print("Reduction samples in \(directory.path)")
            } else {
                try? files.removeItem(at: directory)
            }
        }
        let input = directory.appendingPathComponent("original.pdf")
        let bytes = try sample.map { try Data(contentsOf: $0) } ?? reductionFixture()
        try bytes.write(to: input)
        let engine = try RustEngine()
        let original = try engine.openDocument(at: input)
        let cases: [(ReductionQuality, Int)] = [(.lossless, 800), (.high, 600), (.medium, 300), (.low, 144)]
        for (quality, expected) in cases {
            let preview = try await engine.prepareReduction(quality)
            if sample != nil && preview.originalSize() == bytes.count && preview.reducedSize() == bytes.count {
                print("\(quality) cannot reduce \(bytes.count) bytes")
                continue
            }
            require(preview.originalSize() == bytes.count && preview.reducedSize() < bytes.count,
                    "\(quality) reduces \(bytes.count) to \(preview.reducedSize()) bytes")
            let output = directory.appendingPathComponent("\(quality).pdf")
            try await engine.saveReducedCopy(preview, to: output)
            let actual = try Data(contentsOf: output)
            require(actual.count == preview.reducedSize(), "saved exactly the previewed size")
            guard let pdf = CGPDFDocument(output as CFURL) else { fail("unreadable reduced PDF") }
            require(pdf.numberOfPages == original.pageCount, "page count preserved")
            if sample == nil {
                var resources: CGPDFDictionaryRef?
                var objects: CGPDFDictionaryRef?
                var a: CGPDFStreamRef?
                var b: CGPDFStreamRef?
                var width: CGPDFInteger = 0
                guard let page = pdf.page(at: 1)?.dictionary,
                      CGPDFDictionaryGetDictionary(page, "Resources", &resources), let resources,
                      CGPDFDictionaryGetDictionary(resources, "XObject", &objects), let objects,
                      CGPDFDictionaryGetStream(objects, "A", &a), let a,
                      CGPDFDictionaryGetStream(objects, "B", &b), let b,
                      let dictionary = CGPDFStreamGetDictionary(a),
                      CGPDFDictionaryGetInteger(dictionary, "Width", &width)
                else { fail("missing reduced image") }
                require(a == b && width == expected, "one shared \(expected) px image at \(quality)")
                var mask: CGPDFStreamRef?
                require(CGPDFDictionaryGetStream(dictionary, "SMask", &mask) == (quality == .lossless),
                        "only lossless retains the opaque soft mask")
            }
            do {
                try await engine.saveReducedCopy(preview, to: input)
                fail("reduced copy may not overwrite the source")
            } catch {
                let current = try Data(contentsOf: input)
                require(current == bytes, "source protected")
            }
        }
        guard sample == nil else { return }
        let previous = try await engine.prepareReduction(.medium)
        _ = try engine.openDocument(at: directory.appendingPathComponent("lossless.pdf"))
        let stale = directory.appendingPathComponent("stale.pdf")
        do {
            try await engine.saveReducedCopy(previous, to: stale)
            fail("a preview cannot move to another document")
        } catch {
            require(!files.fileExists(atPath: stale.path), "stale preview refused")
        }
        let repeated = try await engine.prepareReduction(.lossless)
        require(repeated.originalSize() == repeated.reducedSize(), "no gain from a second lossless pass")
        do {
            try await engine.saveReducedCopy(repeated, to: stale)
            fail("unnecessary copy written")
        } catch {
            require(!files.fileExists(atPath: stale.path), "no larger copy written")
        }
    }
}
