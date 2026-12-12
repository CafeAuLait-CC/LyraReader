import Foundation
import LyraReaderBindings

struct AISummaryCacheSnapshot: Sendable {
    let revision: UInt64
    let codec: LyraSummaryCacheCodec?
    let entries: [AISummaryCacheEntry]
    let warning: String?
}

/// The queue owns both the codec and its exact disk baseline. Consecutive stores prepare
/// against the last successfully published revision, never a main-actor snapshot queued earlier.
final class AISummaryCacheWorker: @unchecked Sendable {
    private static let pendingWrites = DispatchGroup()
    private let queue = DispatchQueue(label: "com.lyra-reader.summary-cache", qos: .utility)
    private let fileURL: URL
    private var revision: UInt64 = 0
    private var loaded = false
    private var codec: LyraSummaryCacheCodec?
    private var baseline: Data?
    private var warning: String?
    private let maximumBytes = Int(aiSummaryCacheByteLimit())

    init(fileURL: URL) { self.fileURL = fileURL }

    func load() async -> AISummaryCacheSnapshot {
        await withCheckedContinuation { continuation in
            queue.async { continuation.resume(returning: self.loadOnQueue()) }
        }
    }

    /// Called synchronously from the main actor before it suspends, so termination cannot
    /// miss a write whose continuation has not yet started running on another executor.
    func store(_ record: AiSummaryCacheRecord,
               completion: @escaping @Sendable (AISummaryCacheSnapshot) -> Void) {
        Self.pendingWrites.enter()
        queue.async {
            defer { Self.pendingWrites.leave() }
            _ = self.loadOnQueue()
            guard let codec = self.codec else {
                completion(self.snapshot())
                return
            }
            do {
                let candidate = try codec.storing(record: record)
                let bytes = Data(candidate.encoded())
                let publication = try AIStateFileIO.publish(
                    bytes: bytes, to: self.fileURL, expectedOriginal: self.baseline,
                    maximumBytes: self.maximumBytes, lockName: ".summaries.lock",
                    previousName: "summaries.previous.json"
                )
                self.codec = candidate
                self.baseline = bytes
                self.warning = publication.warning
            } catch {
                self.warning = AIReadableError.message(error)
            }
            completion(self.snapshot())
        }
    }

    /// Termination only. Workers finish publication without waiting for a main-actor callback.
    static func finishPendingCacheWrites() { pendingWrites.wait() }

    private func loadOnQueue() -> AISummaryCacheSnapshot {
        if !loaded {
            loaded = true
            do {
                let bytes = try AIStateFileIO.read(url: fileURL, maximumBytes: maximumBytes)
                baseline = bytes
                let decoded = try LyraSummaryCacheCodec(bytes: bytes)
                codec = decoded
                warning = decoded.warning()
            } catch {
                // No writable codec exists after a read/decode failure. The original remains
                // untouched even if a new provider response later succeeds.
                warning = AIReadableError.message(error)
            }
        }
        return snapshot()
    }

    private func snapshot() -> AISummaryCacheSnapshot {
        // This counter is host-operation driven, not controlled by file contents. A cache
        // instance cannot complete UInt64.max queued operations in its lifetime.
        revision += 1
        return AISummaryCacheSnapshot(revision: revision, codec: codec,
            entries: codec?.records().map(AISummaryCacheEntry.init(record:)) ?? [], warning: warning)
    }
}

extension AISummaryCacheEntry {
    init(record: AiSummaryCacheRecord) {
        self.init(layer: record.layer, unit: record.unit, model: record.model,
                  language: record.language, textHash: record.textHash, title: record.title,
                  pageStart: Int(record.pageStart), pageEnd: Int(record.pageEnd),
                  summary: record.summary, savedAt: Date(timeIntervalSinceReferenceDate: record.savedAt))
    }
}
