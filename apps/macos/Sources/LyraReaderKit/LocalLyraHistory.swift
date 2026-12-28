import Darwin
import Foundation
import SwiftUI

/// Only document-scoped AI files. No PDF, annotation, edit session or reading position
/// participates in enumeration or deletion, even when its filename resembles an AI cache.
struct LocalLyraHistory: Identifiable, Sendable {
    enum Source: Sendable {
        case present, missing, unknown, unavailable

        var label: String {
            switch self {
            case .present: "Source available"
            case .missing: "Source missing"
            case .unknown: "Source path unknown"
            case .unavailable: "Source unavailable"
            }
        }
    }
    let id: String
    let path: String?
    let source: Source
    let modified: Date
    let bytes: Int64
    var name: String { path.map { URL(fileURLWithPath: $0).lastPathComponent } ?? String(id.prefix(12)) }

    private static let pathFile = "lyra-source.json"
    struct SourceInfo: Codable, Equatable {
        let path: String
        let fingerprint: String?
    }

    static func info(in directory: URL) -> SourceInfo? {
        guard let data = try? AIStateFileIO.read(url: directory.appendingPathComponent(pathFile), maximumBytes: 16_384)
        else { return nil }
        return try? JSONDecoder().decode(SourceInfo.self, from: data)
    }

    private static let files: Set<String> = [
        AIReadingStore.fileName, "ai-reading-workspace.previous.json", "ai-reading-previous.json",
        "translations.json", "translations.previous.json", "summaries.json", "summaries.previous.json",
        "document-knowledge-v1.json", "document-understanding-v2.json",
        "region-conversations-v1.json", "region-conversations-v1.previous.json"
    ]

    private static func isRecord(_ name: String) -> Bool {
        if files.contains(name) { return true }
        let prefix = "region-conversations-v1.recovery-"
        guard name.hasPrefix(prefix) else { return false }
        let rest = name.dropFirst(prefix.count)
        return UUID(uuidString: String(rest.prefix(36))) != nil &&
            [".json", ".previous.json"].contains(String(rest.dropFirst(36)))
    }

    static func remember(_ document: URL, in directory: URL, fingerprint: String? = nil) {
        let url = directory.appendingPathComponent(pathFile)
        // Display metadata and a lookup hint only. Neither authorizes an import or deletion.
        if let existing = info(in: directory), fingerprint == nil || existing.fingerprint == fingerprint { return }
        let source = SourceInfo(path: document.standardizedFileURL.resolvingSymlinksInPath().path, fingerprint: fingerprint)
        try? JSONEncoder().encode(source).write(to: url, options: .atomic)
    }

    static func directories(in root: URL) throws -> [URL] {
        let keys: Set<URLResourceKey> = [.isDirectoryKey, .isSymbolicLinkKey]
        let children: [URL]
        do {
            children = try FileManager.default.contentsOfDirectory(at: root,
                includingPropertiesForKeys: Array(keys), options: .skipsHiddenFiles)
        } catch CocoaError.fileReadNoSuchFile { return [] }
        return children.filter { url in
            guard validID(url.lastPathComponent), let info = try? url.resourceValues(forKeys: keys) else { return false }
            return info.isDirectory == true && info.isSymbolicLink != true
        }
    }

    private static func validID(_ id: String) -> Bool {
        id.utf8.count == 64 && id.allSatisfy(\.isHexDigit)
    }

    static func scan(root: URL, recent: [String: String]) throws -> [Self] {
        let keys: Set<URLResourceKey> = [.isRegularFileKey, .isSymbolicLinkKey, .fileSizeKey, .contentModificationDateKey]
        return try directories(in: root).compactMap { directory -> Self? in
            let id = directory.lastPathComponent
            let children = try FileManager.default.contentsOfDirectory(at: directory,
                includingPropertiesForKeys: Array(keys), options: .skipsHiddenFiles)
            var size: Int64 = 0
            var newest: Date?
            for url in children where isRecord(url.lastPathComponent) {
                guard let info = try? url.resourceValues(forKeys: keys),
                      info.isRegularFile == true, info.isSymbolicLink != true else { continue }
                size += Int64(info.fileSize ?? 0)
                newest = max(newest ?? .distantPast, info.contentModificationDate ?? .distantPast)
            }
            guard let newest else { return nil }
            let meta = ReadingPositionStore.metaKey(forPrimaryKey: ReadingPositionStore.documentKey(id))
            let path = info(in: directory)?.path
                ?? UserDefaults.standard.dictionary(forKey: meta)?["path"] as? String ?? recent[id]
            let status: Source
            if let path, path.hasPrefix("/"), !path.contains("\0") {
                var info = stat()
                if stat(path, &info) == 0 { status = .present }
                else { status = errno == ENOENT || errno == ENOTDIR ? .missing : .unavailable }
            } else { status = .unknown }
            return Self(id: id, path: path, source: status, modified: newest, bytes: size)
        }.sorted { $0.modified > $1.modified }
    }

    /// Open the cache directory without following links and unlink only allowlisted
    /// leaf files relative to that descriptor. Never recurse, even for a malformed cache.
    private static func removeFiles(root: URL, id: String) throws {
        guard validID(id) else { throw AIStateFileIO.Failure.invalidName }
        let directory = root.appendingPathComponent(id, isDirectory: true)
        let fd = open(directory.path, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC)
        guard fd >= 0 else {
            if errno == ENOENT { return }
            throw POSIXError(POSIXErrorCode(rawValue: errno) ?? .EIO)
        }
        defer { _ = close(fd) }
        let names = try FileManager.default.contentsOfDirectory(atPath: directory.path)
        for name in names.filter(isRecord) + [pathFile] {
            if unlinkat(fd, name, 0) != 0 && errno != ENOENT {
                throw POSIXError(POSIXErrorCode(rawValue: errno) ?? .EIO)
            }
        }
    }

    @MainActor func delete(states: [AppState], assistants: [AIAssistantModel]) throws {
        let root = DocumentEditCache.root
        for assistant in assistants where assistant.layeredSummary.cacheURL?.deletingLastPathComponent().lastPathComponent == id {
            assistant.layeredSummary.attach(service: nil, context: nil)
        }
        for state in states { state.prepareLyraHistoryDeletion(id) }
        AIReadingStore.finishPendingWrites()
        AISummaryCache.finishPendingCacheWrites()
        defer {
            for state in states where state.regionDocumentKey == id {
                if let url = state.translationDocumentURL ?? state.document?.url {
                    state.loadRegionHistory(for: url)
                    state.inPlaceTranslation.loadDocument(url: url, pageCount: state.document?.pageCount ?? 0)
                }
            }
        }
        try Self.removeFiles(root: root, id: id)
        NotificationCenter.default.post(name: .lyraHistoryDeleted, object: id)
    }
}

extension Notification.Name {
    static let lyraHistoryDeleted = Notification.Name("LyraHistoryDeleted")
}

struct LocalLyraHistorySettings: View {
    let registry: ReaderWindowRegistry
    @State private var rows: [LocalLyraHistory] = []
    @State private var pending: LocalLyraHistory?
    @State private var query = ""
    @State private var missingOnly = false
    @State private var loading = true
    @State private var error: String?
    @State private var refresh = UUID()

    private var filtered: [LocalLyraHistory] {
        rows.filter { row in
            (!missingOnly || row.source == .missing) &&
            (query.isEmpty || (row.path ?? row.id).localizedStandardContains(query))
        }
    }

    var body: some View {
        VStack(alignment: .leading, spacing: 14) {
            HStack(spacing: 12) {
                TextField(aiReadingLabel("Search filenames or paths"), text: $query)
                    .textFieldStyle(ReaderPanelFieldStyle())
                Toggle(aiReadingLabel("Missing sources only"), isOn: $missingOnly)
                    .toggleStyle(.checkbox)
                Button { refresh = UUID() } label: { Image(systemName: "arrow.clockwise").frame(width: 28, height: 28) }
                    .buttonStyle(.plain).accessibilityLabel(aiReadingLabel("Refresh records"))
                    .help(aiReadingLabel("Refresh records"))
            }
            if let error { Text(error).foregroundStyle(LyraReaderTheme.errorFg) }
            if loading { ProgressView().frame(maxWidth: .infinity, maxHeight: .infinity) }
            else if filtered.isEmpty {
                ContentUnavailableView(aiReadingLabel(rows.isEmpty ? "No local Lyra records" : "No matching records"),
                                       systemImage: "externaldrive")
            } else {
                ScrollView {
                    LazyVStack(alignment: .leading, spacing: 0) {
                        ForEach(filtered) { row in
                            SettingsRule()
                            record(row)
                        }
                    }
                }
            }
            SettingsHint("Each entry belongs to one PDF copy. Deleting its AI records keeps the PDF, annotations and reading position.")
        }
        .padding(.horizontal, 30).padding(.bottom, 24)
        .task(id: refresh) {
            loading = true
            let root = DocumentEditCache.root
            let paths = Dictionary(RecentDocumentStore.shared.entries.map { ($0.id, $0.url.path) }, uniquingKeysWith: { a, _ in a })
            do {
                let result = try await Task.detached(priority: .utility) {
                    try LocalLyraHistory.scan(root: root, recent: paths)
                }.value
                guard !Task.isCancelled else { return }
                rows = result; error = nil
            } catch {
                guard !Task.isCancelled else { return }
                self.error = error.localizedDescription
            }
            loading = false
        }
        .alert(aiReadingLabel("Delete local Lyra records?"), isPresented: Binding(
            get: { pending != nil }, set: { if !$0 { pending = nil } }), presenting: pending) { row in
            Button(aiReadingLabel("Delete"), role: .destructive) {
                do {
                    try row.delete(states: registry.sessions.flatMap(\.windowCloseStates), assistants: registry.sessions.map(\.aiAssistant))
                    rows.removeAll { $0.id == row.id }
                    error = nil
                } catch { self.error = error.localizedDescription }
            }
            Button(aiReadingLabel("Cancel"), role: .cancel) {}
        } message: { row in
            Text((row.path ?? row.id) + "\n\n" + aiReadingLabel("This permanently deletes this copy’s summaries, translations, chats, prereading, reading notes and Interleaf conversations, including their local backups."))
        }
    }

    private func record(_ row: LocalLyraHistory) -> some View {
        HStack(spacing: 14) {
            VStack(alignment: .leading, spacing: 5) {
                Text(row.name).font(.system(size: 14, weight: .semibold)).lineLimit(1).truncationMode(.middle)
                Text(row.path ?? row.id).font(.system(size: 12)).lineLimit(1).truncationMode(.middle)
                    .foregroundStyle(LyraReaderTheme.textSecondary).help(row.path ?? row.id).textSelection(.enabled)
                HStack(spacing: 10) {
                    Label(aiReadingLabel(row.source.label), systemImage: row.source == .missing ? "exclamationmark.triangle" : "doc")
                        .foregroundStyle(row.source == .missing ? LyraReaderTheme.warningFg : LyraReaderTheme.textSecondary)
                    Text(row.modified.formatted(date: .abbreviated, time: .shortened))
                    Text(ByteCountFormatter.string(fromByteCount: row.bytes, countStyle: .file))
                }.font(.system(size: 12)).foregroundStyle(LyraReaderTheme.textSecondary)
            }
            Spacer(minLength: 0)
            Button(role: .destructive) { pending = row } label: {
                Image(systemName: "trash").frame(width: 28, height: 28)
            }.accessibilityLabel(aiReadingLabel("Delete") + " " + row.name)
                .help(aiReadingLabel("Delete local Lyra records?"))
        }.padding(.vertical, 14)
    }
}
