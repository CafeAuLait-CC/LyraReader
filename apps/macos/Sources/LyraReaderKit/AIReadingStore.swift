import Combine
import Foundation
import LyraReaderBindings

/// Thin native I/O adapter. Rust owns the records, search, versioning and serialization.
@MainActor
final class AIReadingStore: ObservableObject {
    @Published private(set) var records: [AiReadingRecord] = []
    @Published private(set) var error: String?
    @Published private(set) var isLoading = false
    var isAvailable: Bool { workspace != nil }
    private var workspace: LyraReadingWorkspace?
    private var taskHistories: [String: [AiReadingRecord]] = [:]
    private var translationHistories: [Bool: [AiReadingRecord]] = [:]
    private var scopedTaskHistories: [String: [String: [AiReadingRecord]]] = [:]
    private var file: URL?
    private var identity: String?
    private var generation = UUID()
    private struct Candidate: Sendable {
        let date: Date
        let workspace: LyraReadingWorkspace
        let file: URL
        let path: String?
    }
    @Published private var candidate: Candidate?
    var importDate: Date? { candidate?.date }
    var importPath: String? { candidate?.path }
    private var sourceDocument: URL?
    private var fingerprint: String?
    nonisolated static let fileName = "ai-reading-workspace.json"
    nonisolated private static let limit = 64 * 1024 * 1024
    private static let io = DispatchQueue(label: "lyra.ai.workspace.disk", qos: .utility)

    /// Look only in local document caches. Older installations have no separate
    /// fingerprint index. Try newest first and validate the full workspace in Rust.
    nonisolated private static func availableHistory(for file: URL, fingerprint: String) -> Candidate? {
        let root = file.deletingLastPathComponent().deletingLastPathComponent()
        guard let directories = try? LocalLyraHistory.directories(in: root) else { return nil }
        let candidates: [(Date, URL)] = directories.compactMap { directory in
            let url = directory.appendingPathComponent(fileName)
            guard url.path != file.path,
                  let date = try? url.resourceValues(forKeys: [.contentModificationDateKey]).contentModificationDate else { return nil }
            return (date, url)
        }
        let digest = Data(fingerprint.utf8)
        for (date, url) in candidates.sorted(by: { $0.0 > $1.0 }) {
            let directory = url.deletingLastPathComponent()
            let info = LocalLyraHistory.info(in: directory)
            if let hash = info?.fingerprint, hash != fingerprint { continue }
            guard let bytes = try? AIStateFileIO.read(url: url, maximumBytes: limit),
                  bytes.range(of: digest) != nil,
                  let history = try? LyraReadingWorkspace(bytes: bytes).matchingHistory(fingerprint: fingerprint) else { continue }
            return Candidate(date: date, workspace: history, file: url, path: info?.path)
        }
        return nil
    }

    func load(document: URL?, identity: String, source: URL? = nil) async {
        guard self.identity != identity else { return }
        self.identity = identity
        generation = UUID()
        let token = generation
        taskHistories = [:]; scopedTaskHistories = [:]; translationHistories = [:]
        records = []; workspace = nil; error = nil; isLoading = true
        candidate = nil; file = nil
        sourceDocument = document; fingerprint = nil
        // A fast document/session switch must see the writes queued by its departing view.
        await flush()
        guard generation == token else { return }
        guard let document else { isLoading = false; return }
        let file = DocumentEditCache.directory(for: document).appendingPathComponent(Self.fileName)
        let fingerprintURL = source ?? document
        self.file = file
        do {
            let (loaded, offer, hash) = try await Task.detached(priority: .utility) {
                let bytes = try AIStateFileIO.read(url: file, maximumBytes: Self.limit)
                let workspace = try LyraReadingWorkspace(bytes: bytes)
                let fingerprint = try aiDocumentFingerprint(path: fingerprintURL.path)
                try workspace.bindSource(fingerprint: fingerprint)
                let offer = bytes == nil ? Self.availableHistory(for: file, fingerprint: fingerprint) : nil
                return (workspace, offer, fingerprint)
            }.value
            guard generation == token else { return }
            workspace = loaded; try refreshSnapshot(loaded)
            fingerprint = hash
            if let offer, FileManager.default.fileExists(atPath: offer.file.path) { candidate = offer }
        } catch {
            guard generation == token else { return }
            self.error = AIReadableError.message(error)
        }
        if generation == token { isLoading = false }
    }

    /// Do not create a new workspace while the question is pending. An explicit
    /// independent start writes an empty one so the decision survives a reopen.
    func resolveHistoryImport(_ accept: Bool) async -> Bool {
        guard let candidate, let workspace, let file, !isLoading else { return false }
        let chosen = accept ? candidate.workspace : workspace
        let source = sourceDocument
        let hash = fingerprint
        let token = generation
        isLoading = true
        defer { if generation == token { isLoading = false } }
        do {
            let saved: AIStateFileIO.Publication = try await withCheckedThrowingContinuation { continuation in
                Self.io.async {
                    continuation.resume(with: Result {
                        let result = try AIStateFileIO.publish(bytes: chosen.encode(), to: file, expectedOriginal: nil,
                            maximumBytes: Self.limit, lockName: ".ai-reading.lock", previousName: "ai-reading-previous.json")
                        if let source { LocalLyraHistory.remember(source, in: file.deletingLastPathComponent(), fingerprint: hash) }
                        return result
                    })
                }
            }
            guard generation == token else { return false }
            try refreshSnapshot(chosen)
            self.workspace = chosen; self.candidate = nil
            error = saved.warning
            return true
        } catch {
            if generation == token { self.error = AIReadableError.message(error) }
            return false
        }
    }

    /// Drop snapshots and an outstanding import offer when their backing data is deleted.
    func forget(_ id: String) -> Bool {
        if candidate?.file.deletingLastPathComponent().lastPathComponent == id {
            candidate = nil
        }
        guard file?.deletingLastPathComponent().lastPathComponent == id else { return false }
        generation = UUID()
        isLoading = false
        candidate = nil
        records = []; taskHistories = [:]; scopedTaskHistories = [:]; translationHistories = [:]
        workspace = nil; error = nil
        do {
            let fresh = try LyraReadingWorkspace(bytes: nil)
            if let fingerprint { try fresh.bindSource(fingerprint: fingerprint) }
            workspace = fresh
        } catch { self.error = AIReadableError.message(error) }
        return true
    }

    func put(_ record: AiReadingRecord) {
        guard let workspace else { return }
        do { _ = try workspace.put(record: record); try refreshAndSave() }
        catch { self.error = AIReadableError.message(error) }
    }
    func putAll(_ records: [AiReadingRecord]) {
        guard let workspace else { return }
        do { try workspace.putAll(records: records); try refreshAndSave() }
        catch { self.error = AIReadableError.message(error) }
    }
    @discardableResult
    func keep(_ source: AiReadingRecord) -> AiReadingRecord? {
        guard let workspace else { return nil }
        do {
            let result = try workspace.keep(source: source, noteId: UUID().uuidString)
            try refreshAndSave()
            return result
        } catch { self.error = AIReadableError.message(error); return nil }
    }
    func notes(query: String, recent: Bool) -> [AiReadingRecord] {
        guard let workspace else { return [] }
        do { return try workspace.notes(query: query, recent: recent) }
        catch { self.error = AIReadableError.message(error); return [] }
    }
    func taskHistory(_ kind: String, sourceID: String? = nil) -> [AiReadingRecord] {
        // Native views read the published snapshot; streaming and hover never clone the
        // durable Rust workspace or cross the bridge for every body evaluation.
        if let sourceID { return scopedTaskHistories[kind]?[sourceID] ?? [] }
        return taskHistories[kind] ?? []
    }
    func taskSelection(_ id: String) throws -> AiSelectionRecord? {
        guard let workspace else { throw CocoaError(.fileReadUnknown) }
        return try workspace.taskSelection(id: id)
    }
    func translationHistory(selection: Bool) -> [AiReadingRecord] {
        translationHistories[selection] ?? []
    }
    func suggestion(_ id: String) -> AiReadingRecord? {
        guard let workspace else { return nil }
        do { return try workspace.suggestion(noteId: id) }
        catch { self.error = AIReadableError.message(error); return nil }
    }
    func applySuggestion(_ id: String, apply: Bool) {
        guard let workspace else { return }
        do {
            _ = try workspace.applySuggestion(noteId: id, apply: apply, modified: UInt64(Date().timeIntervalSince1970 * 1000))
            try refreshAndSave()
        } catch { self.error = AIReadableError.message(error) }
    }
    func flush() async {
        await withCheckedContinuation { continuation in Self.io.async { continuation.resume() } }
    }
    /// Drain before a synchronous cache migration or application termination.
    static func finishPendingWrites() { io.sync { } }
    private func refreshAndSave() throws {
        guard candidate == nil, let workspace, let file else { return }
        try refreshSnapshot(workspace)
        let token = generation
        let source = sourceDocument
        let hash = fingerprint
        Self.io.async { [weak self] in
            do {
                // Rust serializes the durable workspace away from the UI thread.
                let bytes = try workspace.encode()
                try Data(bytes).write(to: file, options: .atomic)
                if let source { LocalLyraHistory.remember(source, in: file.deletingLastPathComponent(), fingerprint: hash) }
            }
            catch {
                let message = AIReadableError.message(error)
                Task { @MainActor [weak self] in
                    guard self?.generation == token else { return }
                    self?.error = message
                }
            }
        }
    }
    private func refreshSnapshot(_ workspace: LyraReadingWorkspace) throws {
        var histories: [String: [AiReadingRecord]] = [:]
        for kind in ["summary", "translation"] { histories[kind] = try workspace.taskHistory(kind: kind, sourceId: nil) }
        let translations = [false: try workspace.translationHistory(selection: false), true: try workspace.translationHistory(selection: true)]
        let records = try workspace.records()
        taskHistories = histories
        scopedTaskHistories = histories.mapValues { Dictionary(grouping: $0, by: \.sourceId) }
        translationHistories = translations
        self.records = records
    }
}

extension AiReadingRecord {
    static func make(id: String = UUID().uuidString, kind: String, title: String = "", content: String = "",
                     sourceID: String = "", conversationID: String = "", question: String = "", pages: [UInt32] = [],
                     excerpt: String = "", language: String = "", detail: String = "", status: String = "finished") -> Self {
        Self(id: id, kind: kind, sourceId: sourceID, conversationId: conversationID, title: title, content: content,
             thoughts: "", question: question, pages: pages, excerpt: excerpt, language: language, model: "", detail: detail,
             status: status, modified: UInt64(Date().timeIntervalSince1970 * 1000), revision: 0, sourceRevision: 0, originals: [], originalPages: [], sourceHash: "", coveredTurns: 0, versions: [])
    }
}

extension Notification.Name { static let lyraReadingNoteChanged = Notification.Name("LyraReadingNoteChanged") }
