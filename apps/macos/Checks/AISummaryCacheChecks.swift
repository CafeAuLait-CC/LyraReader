import AppKit
import Darwin
import Foundation
import LyraReaderBindings
@testable import LyraReaderKit

extension ReaderChecks {
    @MainActor
    static func summaryFIFOProbe() throws {
        guard let flag = CommandLine.arguments.firstIndex(of: "--summary-fifo-probe"),
              flag + 1 < CommandLine.arguments.count else { fail("Missing FIFO path") }
        do {
            _ = try AIStateFileIO.read(url: URL(fileURLWithPath: CommandLine.arguments[flag + 1]), maximumBytes: 100)
            fail("FIFO was accepted")
        } catch AIStateFileIO.Failure.notRegular {
            print("PASS: FIFO rejected before waiting for a writer")
        }
    }

    /// Real production cache/codec/I/O, with synthetic data and an isolated host cache.
    @MainActor
    static func aiSummaryCacheChecks() async throws {
        func check(_ condition: Bool, _ message: String) { require(condition, message) }
        let fm = FileManager.default
        let scratch = fm.temporaryDirectory.appendingPathComponent("lyra-summary-protection-\(UUID())")
        try fm.createDirectory(at: scratch, withIntermediateDirectories: true)
        let previousRoot = DocumentEditCache.rootOverride
        DocumentEditCache.rootOverride = scratch.appendingPathComponent("cache")
        defer {
            DocumentEditCache.rootOverride = previousRoot
            try? fm.removeItem(at: scratch)
        }
        let evidence = ProcessInfo.processInfo.environment["LYRA_READER_SUMMARY_EVIDENCE_DIR"].map { URL(fileURLWithPath: $0) }
        if let evidence { try fm.createDirectory(at: evidence, withIntermediateDirectories: true) }
        let hash = String(repeating: "a", count: 64)
        let raw = "{\"layer\":\"pages\",\"unit\":\"page:1\",\"model\":\"synthetic\",\"language\":\"document\",\"textHash\":\"\(hash)\",\"title\":\"Legacy α \\/ title\",\"pageStart\":1,\"pageEnd\":1,\"summary\":\"Legacy \\/ answer\",\"savedAt\" : -0.12500000000000003,\"sourcePages\":[1,3],\"sourceSha256\":\"\(hash)\"}"
        let original = Data(" { \"entries\" : [ \(raw) ] }\n".utf8)
        func cache(_ name: String, _ bytes: Data?) throws -> AISummaryCache {
            let result = AISummaryCache(documentURL: scratch.appendingPathComponent(name + ".pdf"))
            try fm.createDirectory(at: result.fileURL.deletingLastPathComponent(), withIntermediateDirectories: true)
            if let bytes {
                try bytes.write(to: result.fileURL)
                if let evidence { try bytes.write(to: evidence.appendingPathComponent(name + "-input.json")) }
            }
            return result
        }
        func store(_ target: AISummaryCache, _ page: Int = 2) async {
            await target.store(layer: .pages, unit: "page:\(page)", model: "synthetic", language: "document",
                               textHash: hash, title: "New title", pageStart: page, pageEnd: page, summary: "New / answer")
        }
        let normal = try cache("normal", original)
        check(!normal.isLoaded, "a pending load is explicitly distinct from an empty cache")
        await normal.load()
        check(normal.entries.count == 1 && normal.lastError == nil, "the legacy Foundation record loads through the production Rust codec")
        check(normal.entries.first?.savedAt.timeIntervalSinceReferenceDate == -0.12500000000000003,
                "the legacy fractional Foundation date survives without a Unix-epoch conversion")
        check(try Data(contentsOf: normal.fileURL) == original, "loading alone preserves every original byte")
        await store(normal)
        check(normal.lastError == nil && normal.entries.count == 2, "a completed summary safely appends to a legacy cache")
        let appended = try Data(contentsOf: normal.fileURL)
        if let evidence { try appended.write(to: evidence.appendingPathComponent("normal-appended-output.json")) }
        let retainedProof = try LyraSummaryCacheCodec(bytes: appended).records().first { $0.unit == "page:1" }
        check(retainedProof?.sourcePages == [1, 3] && retainedProof?.sourceSha256 == hash,
              "untouched Linux source fields survive the real Mac consumer's rewrite")
        check(String(decoding: appended, as: UTF8.self).contains(raw), "untouched legacy record bytes survive publication")
        check(try Data(contentsOf: normal.fileURL.deletingLastPathComponent().appendingPathComponent("summaries.previous.json")) == original,
                "publication retains a verified previous revision")
        let reopened = AISummaryCache(documentURL: normal.documentURL)
        await reopened.load()
        check(reopened.entries == normal.entries, "the production host reopens both saved records and dates")
        async let third: Void = store(normal, 3)
        async let fourth: Void = store(normal, 4)
        _ = await (third, fourth)
        check(normal.lastError == nil && normal.entries.count == 4, "successive queued saves advance the successful disk baseline")

        normal.apply(AISummaryCacheSnapshot(revision: 0, codec: nil, entries: [], warning: "Obsolete completion"))
        check(normal.entries.count == 4 && normal.lastError == nil, "a delayed old load completion cannot overwrite a newer saved snapshot")

        let excess = (1...601).map { page in
            raw.replacingOccurrences(of: "\"page:1\"", with: "\"page:\(page)\"")
                .replacingOccurrences(of: "\"pageStart\":1", with: "\"pageStart\":\(page)")
                .replacingOccurrences(of: "\"pageEnd\":1", with: "\"pageEnd\":\(page)")
        }.joined(separator: ",")
        let protected: [(String, Data, Int)] = [
            ("excess", Data("{\"entries\":[\(excess)]}".utf8), 601),
            ("unknown-root", Data("{\"entries\":[\(raw)],\"future\":{\"x\":1e-7}}".utf8), 1),
            ("unknown-entry", Data("{\"entries\":[\(raw.dropLast()),\"future\":true}]}".utf8), 1),
            ("bad-row", Data("{\"entries\":[\(raw),{\"summary\":false}]}".utf8), 1),
            ("truncated", Data("{\"entries\":[\(raw),".utf8), 0),
            ("duplicate-root", Data("{\"entries\":[\(raw)],\"entries\":[]}".utf8), 0),
            ("duplicate-record", Data("{\"entries\":[\(raw),\(raw)]}".utf8), 2),
            ("oversized", Data(repeating: 32, count: 8 * 1024 * 1024 + 1), 0)
        ]
        for (name, bytes, count) in protected {
            let target = try cache(name, bytes)
            await target.load()
            check(target.entries.count == count && target.lastError != nil, "\(name) keeps readable rows and exposes a warning")
            await store(target)
            check(try Data(contentsOf: target.fileURL) == bytes, "\(name) refuses an overwrite and keeps exact original bytes")
            check(target.entries.count == count && target.lastError != nil, "\(name) cannot commit an unsaved in-memory revision")
        }
        let external = try cache("external", original)
        await external.load()
        let other = Data("{\"entries\":[] }\n".utf8)
        try other.write(to: external.fileURL)
        await store(external)
        check(external.lastError != nil && external.entries.count == 1, "an external modification refuses stale-baseline publication")
        check(try Data(contentsOf: external.fileURL) == other, "the external writer's exact bytes remain intact")

        let failed = try cache("failed-backup", original)
        await failed.load()
        try fm.createDirectory(at: failed.fileURL.deletingLastPathComponent().appendingPathComponent("summaries.previous.json"), withIntermediateDirectories: false)
        await store(failed)
        check(failed.lastError != nil && failed.entries.count == 1, "a backup publication failure does not commit the prepared record")
        check(try Data(contentsOf: failed.fileURL) == original, "a failed backup leaves the current file unchanged")
        check(try fm.contentsOfDirectory(atPath: failed.fileURL.deletingLastPathComponent().path).allSatisfy { !$0.hasPrefix(".lyra-state-") },
                "a failed publication removes only its own temporary files")

        let termination = try cache("termination", original)
        let worker = AISummaryCacheWorker(fileURL: termination.fileURL)
        worker.store(AiSummaryCacheRecord(
            layer: "pages", unit: "page:2", model: "synthetic", language: "document",
            textHash: hash, title: "Termination", pageStart: 2, pageEnd: 2,
            summary: "Completed before quit", savedAt: 1, sourcePages: nil, sourceSha256: nil
        )) { _ in }
        let terminatingState = AppState(engine: MockEngine())
        terminatingState.installTerminationHandling()
        NotificationCenter.default.post(name: NSApplication.willTerminateNotification, object: nil)
        let drained = try LyraSummaryCacheCodec(bytes: Data(contentsOf: termination.fileURL)).records()
        check(drained.count == 2 && drained.contains { $0.summary == "Completed before quit" },
              "the production termination hook publishes queued replies without waiting for the main actor")

        let fifo = scratch.appendingPathComponent("state-fifo")
        check(mkfifo(fifo.path, 0o600) == 0, "the special-file regression creates a real FIFO")
        let child = Process()
        child.executableURL = URL(fileURLWithPath: CommandLine.arguments[0])
        child.arguments = ["--summary-fifo-probe", fifo.path]
        try child.run()
        for _ in 0..<80 where child.isRunning { try await Task.sleep(for: .milliseconds(25)) }
        let finished = !child.isRunning
        if child.isRunning {
            // The production termination fixture installs signal handlers. A timed-out
            // probe must still stop even if it inherited an ignored SIGTERM disposition.
            guard Darwin.kill(child.processIdentifier, SIGKILL) == 0 || errno == ESRCH else {
                fail("Could not stop the timed-out FIFO probe")
            }
        }
        child.waitUntilExit()
        check(finished && child.terminationStatus == 0, "a FIFO with no writer is rejected within two seconds")
        if let evidence {
            try fm.copyItem(at: scratch.appendingPathComponent("cache"), to: evidence.appendingPathComponent("published-host-cache"))
        }
        print("Summary protection checks passed")
    }
}
