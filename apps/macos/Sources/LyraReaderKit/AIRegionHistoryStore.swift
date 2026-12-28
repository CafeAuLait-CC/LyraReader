import Foundation
import LyraReaderBindings

/// A serial native I/O adapter around the shared lossless codec. Revisions advance only
/// after publication, so queued edits compare against the immediately preceding save.
final class AIRegionHistoryStore: @unchecked Sendable {
    struct Loaded: Sendable {
        let entries: [AIRegionHistoryEntry]
        let warnings: [String]
        let writesBlocked: Bool
    }
    private struct Revision {
        let key: String
        let codec: LyraRegionHistory
        let original: Data?
        let writable: Bool
    }
    private let queue = DispatchQueue(label: "lyra.region-history", qos: .utility)
    // Owned exclusively by queue. A failed read never creates an empty writable revision.
    private var revisions: [URL: Revision] = [:]
    private struct Recovery {
        let key: String
        let url: URL
        let original: Data
    }
    private var recoveries: [URL: Recovery] = [:]
    private let maximumBytes = Int(aiRegionHistoryCacheLimit())

    func load(url: URL, key: String,
              completion: @escaping @MainActor @Sendable (Result<Loaded, Error>) -> Void) {
        queue.async {
            let result = Result { () throws -> Loaded in
                self.revisions[url] = nil
                let original = try AIStateFileIO.read(url: url, maximumBytes: self.maximumBytes)
                let codec = try LyraRegionHistory(bytes: original)
                let snapshot = try codec.snapshot(documentKey: key)
                var entries: [AIRegionHistoryEntry] = []
                var warnings = snapshot.warnings
                var blocked = snapshot.writesBlocked
                for bytes in snapshot.entries {
                    do { entries.append(try JSONDecoder().decode(AIRegionHistoryEntry.self, from: bytes)) }
                    catch {
                        blocked = true
                        warnings.append(String(localized: "A saved reading note could not be displayed. Original records were kept and saving is blocked."))
                    }
                }
                self.revisions[url] = Revision(key: key, codec: codec, original: original, writable: !blocked)
                return Loaded(entries: entries, warnings: warnings, writesBlocked: blocked)
            }
            DispatchQueue.main.async { completion(result) }
        }
    }

    func save(entries: [AIRegionHistoryEntry], recoveryEntries: [AIRegionHistoryEntry], url: URL, key: String,
              completion: @escaping @MainActor @Sendable (Result<String?, Error>) -> Void) {
        queue.async {
            let result: Result<String?, Error>
            do {
                guard let revision = self.revisions[url], revision.key == key, revision.writable else {
                    throw StoreFailure.protected
                }
                let snapshot = try JSONEncoder().encode(entries)
                guard let bytes = try revision.codec.reconcile(entries: snapshot, documentKey: key) else {
                    DispatchQueue.main.async { completion(.success(nil)) }
                    return
                }
                // Validate the candidate with the same production reader before publication.
                let next = try LyraRegionHistory.validated(bytes: bytes)
                let publication = try AIStateFileIO.publish(bytes: bytes, to: url,
                    expectedOriginal: revision.original, maximumBytes: self.maximumBytes,
                    lockName: ".region-conversations.lock", previousName: "region-conversations-v1.previous.json")
                self.revisions[url] = Revision(key: key, codec: next, original: bytes, writable: true)
                result = .success(publication.warning)
            } catch {
                if let revision = self.revisions[url], revision.key == key {
                    // Reject queued stale publications, but continue accepting the latest
                    // local snapshot into a separate, verified recovery revision.
                    self.revisions[url] = Revision(key: revision.key, codec: revision.codec, original: revision.original,
                        writable: false)
                }
                let publicationError = error.localizedDescription
                do {
                    let recovery = try self.saveRecovery(recoveryEntries, source: url, key: key)
                    result = .failure(StoreFailure.publication(publicationError, recovery))
                } catch {
                    result = .failure(StoreFailure.recoveryFailed(publicationError, error.localizedDescription))
                }
            }
            DispatchQueue.main.async { completion(result) }
        }
    }

    /// Recovery is an independent draft, never a replacement for the source or foreign rows.
    /// One unique series per worker/cache retains its verified previous revision and bounds
    /// repeated autosaves. A new process never overwrites a previous process's recovery.
    private func saveRecovery(_ entries: [AIRegionHistoryEntry], source: URL, key: String) throws -> String? {
        let existing = recoveries[source].flatMap { $0.key == key ? $0 : nil }
        guard existing != nil || !entries.isEmpty else { return nil }
        let codec: LyraRegionHistory
        if let existing { codec = try LyraRegionHistory.validated(bytes: existing.original) }
        else { codec = try LyraRegionHistory(bytes: nil) }
        let snapshot = try JSONEncoder().encode(entries)
        let bytes = try codec.mergeRecovery(entries: snapshot, documentKey: key)
        _ = try LyraRegionHistory.validated(bytes: bytes)
        if let recovery = existing, recovery.original == bytes {
            guard try AIStateFileIO.read(url: recovery.url, maximumBytes: maximumBytes) == bytes else {
                throw AIStateFileIO.Failure.changed
            }
            return recoveryMessage(recovery.url)
        }
        let url = existing?.url ?? source.deletingLastPathComponent()
            .appendingPathComponent("region-conversations-v1.recovery-\(UUID().uuidString).json")
        let recoveryName = url.deletingPathExtension().lastPathComponent
        let previousName = recoveryName + ".previous.json"
        let publication = try AIStateFileIO.publish(bytes: bytes, to: url,
            expectedOriginal: existing?.original, maximumBytes: maximumBytes,
            lockName: recoveryName + ".lock", previousName: previousName)
        recoveries[source] = Recovery(key: key, url: url, original: bytes)
        return recoveryMessage(url) + (publication.warning.map { "\n" + $0 } ?? "")
    }

    private func recoveryMessage(_ url: URL) -> String {
        String(localized: "A verified recovery draft was saved as \(url.lastPathComponent). The original records were kept.")
    }

    /// AppState's continuations await normal interactions. The final synchronous termination
    /// hook drains here because AppKit cannot await after willTerminate returns.
    func finishPendingWrites() { queue.sync {} }

    func forget(_ key: String) {
        queue.sync {
            revisions = revisions.filter { $0.value.key != key }
            recoveries = recoveries.filter { $0.value.key != key }
        }
    }

    enum StoreFailure: LocalizedError {
        case protected
        case publication(String, String?)
        case recoveryFailed(String, String)
        var errorDescription: String? {
            switch self {
            case .protected:
                String(localized: "Reading notes are still loading or protected. Original records were kept; reopen the document before editing.")
            case .publication(let error, let recovery):
                error + (recovery.map { "\n" + $0 } ?? "")
            case .recoveryFailed(let error, let recoveryError):
                error + "\n" + String(localized: "The latest recovery draft could not be saved: \(recoveryError). Keep this window open to retain the local draft.")
            }
        }
    }
}
