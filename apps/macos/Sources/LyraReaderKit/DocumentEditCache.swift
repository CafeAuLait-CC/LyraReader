import CryptoKit
import Foundation
import LyraReaderBindings

/// Recoverable editor state lives in the application cache, never beside a user's PDF.
///
/// The directory is keyed by the engine's `DocumentId` — canonical path **and** content hash —
/// so a symlink and its target share one cache, and a replaced file does not inherit the old
/// bytes' records. The engine computes the id once at open (`LoadedDocument.documentId`); the
/// helpers here memoise it by file stamp for the pre-open callers (checks seed a cache before
/// opening the document) and for calls that only have a URL.
///
/// # Lazy migration
///
/// Older builds keyed the directory by SHA-256 of the canonical path alone. On first use the
/// contents of that legacy directory are copied only into a matching content identity, and
/// bound to that identity so a replacement at the same path cannot inherit them. Old files
/// remain available if migration is interrupted.
///
/// The page-edit recovery manifest (`session.json`) is the one file that cannot be copied as-is:
/// its URLs name the legacy directory, which recovery would reject against the new cache prefix.
/// It is retargeted by the Rust edit crate, written atomically into the new directory, and only
/// then is the legacy manifest renamed to `session.json.migrated` (never deleted) and a
/// completion marker recorded. If retargeting fails, no manifest is imported, the old files stay
/// exactly where they are, and ``migrationFailure(for:)`` reports the reason to the recovery
/// path so it can be shown instead of silently losing the staged edits.
@MainActor public enum DocumentEditCache {
    public static var rootOverride: URL?

    /// The legacy manifest is retired under this name, never deleted. A second migration must
    /// not import it again (the audit's `retiredManifestReimported` case).
    private static let recoveryManifestName = "session.json"
    private static let retiredRecoveryManifestName = "session.json.migrated"

    private struct MigrationMarker: Codable {
        let version: Int
        let legacyDirectory: String
        let documentId: String
        let retiredManifest: String
    }

    /// Why the last legacy-cache migration of `document` could not import its staged page edits.
    private static var migrationFailures: [String: String] = [:]

    private struct IdentityStamp: Equatable {
        let size: UInt64
        let modified: TimeInterval
        let inode: UInt64
    }

    /// Memoised `DocumentId` values, keyed by canonical path and invalidated by a file stamp
    /// change (size, mtime or inode). This keeps a cache-heavy check from hashing the PDF on
    /// every `annotationsURL` call without ever serving a key for bytes that changed.
    private static var identities: [String: (id: String, stamp: IdentityStamp)] = [:]

    private static func canonicalURL(_ url: URL) -> URL {
        url.standardizedFileURL.resolvingSymlinksInPath()
    }

    private static func stamp(for url: URL) -> IdentityStamp? {
        guard let attributes = try? FileManager.default.attributesOfItem(atPath: url.path),
              let size = attributes[.size] as? NSNumber,
              let modified = attributes[.modificationDate] as? Date,
              let inode = attributes[.systemFileNumber] as? NSNumber else { return nil }
        return IdentityStamp(
            size: size.uint64Value,
            modified: modified.timeIntervalSince1970,
            inode: inode.uint64Value
        )
    }

    /// The one document identity, or `nil` when the file does not exist / cannot be hashed.
    ///
    /// Callers that get `nil` (a recent entry whose file has been deleted, a cache path for a
    /// document that has not been saved yet) fall back to the historical path-only key.
    public static func documentIdentity(for url: URL) -> String? {
        let canonical = canonicalURL(url)
        guard let stamp = stamp(for: canonical) else { return nil }
        let path = canonical.path
        if let cached = identities[path], cached.stamp == stamp { return cached.id }
        guard let id = try? documentIdForPath(path: path), !id.isEmpty else { return nil }
        identities[path] = (id, stamp)
        return id
    }

    /// Adopts the id the engine computed at open, so no second hash is paid for the same bytes.
    public static func adopt(documentId: String, for url: URL) {
        let canonical = canonicalURL(url)
        guard !documentId.isEmpty, let stamp = stamp(for: canonical) else { return }
        identities[canonical.path] = (documentId, stamp)
    }

    /// The historical directory key: SHA-256 of the canonical path, with no content component.
    static func legacyKey(for url: URL) -> String {
        let path = canonicalURL(url).path
        return SHA256.hash(data: Data(path.utf8)).map { String(format: "%02x", $0) }.joined()
    }

    private static func legacyDirectory(for url: URL) -> URL {
        root.appendingPathComponent(legacyKey(for: url), isDirectory: true)
    }

    /// Copy any file the legacy directory holds that the new one does not. Never deletes and
    /// never overwrites: a new-key file is the reader's current state.
    ///
    /// `session.json` is skipped here and handled by ``importLegacyRecoveryManifest``: copying it
    /// verbatim would leave its URLs in the old directory and make the session unrestorable.
    private static func migrateLegacyDirectory(for document: URL, to directory: URL) throws {
        let legacy = legacyDirectory(for: document)
        guard legacy.path != directory.path,
              FileManager.default.fileExists(atPath: legacy.path) else { return }
        let manager = FileManager.default
        let owner = root.appendingPathComponent(legacyKey(for: document) + ".legacy-owner")
        if manager.fileExists(atPath: owner.path) { return }
        let stampURL = legacy.appendingPathComponent("source.json")
        if manager.fileExists(atPath: stampURL.path) {
            // A path-only cache cannot prove ownership of a replacement PDF. Leave it intact.
            guard let data = try? Data(contentsOf: stampURL),
                  let saved = try? JSONDecoder().decode(SourceStamp.self, from: data),
                  saved == (try? SourceStamp(document)) else { return }
        }
        try manager.createDirectory(at: directory, withIntermediateDirectories: true)
        guard let names = try? manager.contentsOfDirectory(atPath: legacy.path) else { return }
        for name in names {
            if name == recoveryManifestName || name == retiredRecoveryManifestName { continue }
            let source = legacy.appendingPathComponent(name)
            let destination = directory.appendingPathComponent(name)
            guard !manager.fileExists(atPath: destination.path) else { continue }
            try manager.copyItem(at: source, to: destination)
        }
        try importLegacyRecoveryManifest(for: document, from: legacy, to: directory)
        try Data(directory.lastPathComponent.utf8).write(to: owner, options: .atomic)
    }

    /// Moves the legacy `session.json` into the new directory after retargeting its URLs.
    ///
    /// The new manifest is written only after the Rust retargeter accepted every URL. If any
    /// later step fails, the imported copy is removed and the legacy file is left (or moved
    /// back) exactly where it was: a failed migration must not look successful on the next
    /// lookup, and it must not make recovery read a half-imported session.
    private static func importLegacyRecoveryManifest(
        for document: URL,
        from legacy: URL,
        to directory: URL
    ) throws {
        let manager = FileManager.default
        let legacyManifest = legacy.appendingPathComponent(recoveryManifestName)
        let newManifest = directory.appendingPathComponent(recoveryManifestName)
        let marker = migrationMarkerURL(for: document)
        // A completion marker means this manifest was already retired. A manifest already in
        // the new directory is the reader's current state and must win; both cases leave the
        // legacy file alone and import nothing.
        guard manager.fileExists(atPath: legacyManifest.path),
              !manager.fileExists(atPath: marker.path),
              !manager.fileExists(atPath: newManifest.path) else { return }

        let source = try Data(contentsOf: legacyManifest)
        guard let text = String(data: source, encoding: .utf8) else {
            throw LegacyMigrationError(detail: "the legacy manifest is not UTF-8")
        }
        let retargeted: String
        do {
            retargeted = try retargetRecoveryManifest(
                manifestJson: text,
                oldDirectoryUrl: legacy.absoluteString,
                newDirectoryUrl: directory.absoluteString)
        } catch {
            throw LegacyMigrationError(detail: AnnotationRecords.message(error))
        }
        try Data(retargeted.utf8).write(to: newManifest, options: .atomic)

        let retired = retiredRecoveryManifestURL(in: legacy)
        do {
            try manager.moveItem(at: legacyManifest, to: retired)
        } catch {
            // The new copy is not a successful import without the retirement: remove it so the
            // next lookup retries instead of treating a partial migration as complete.
            try? manager.removeItem(at: newManifest)
            throw LegacyMigrationError(
                detail: "the previous manifest could not be retired: \(error.localizedDescription)")
        }
        do {
            let record = MigrationMarker(
                version: 1,
                legacyDirectory: legacy.lastPathComponent,
                documentId: directory.lastPathComponent,
                retiredManifest: retired.lastPathComponent)
            try JSONEncoder().encode(record).write(to: marker, options: .atomic)
        } catch {
            // Completion could not be recorded: undo the import + retirement and report it.
            try? manager.removeItem(at: newManifest)
            try? manager.moveItem(at: retired, to: legacyManifest)
            throw LegacyMigrationError(
                detail: "migration completion could not be recorded: \(error.localizedDescription)")
        }
    }

    /// The name the legacy manifest is retired under. Never reuses an existing file: the first
    /// retirement keeps the expected name and a later one gets a unique suffix.
    private static func retiredRecoveryManifestURL(in legacy: URL) -> URL {
        let preferred = legacy.appendingPathComponent(retiredRecoveryManifestName)
        guard FileManager.default.fileExists(atPath: preferred.path) else { return preferred }
        return legacy.appendingPathComponent(
            "\(retiredRecoveryManifestName)-\(UUID().uuidString)")
    }

    /// The durable marker that records a completed legacy-directory migration.
    ///
    /// It names the legacy directory and the destination identity, so a later lookup (or a human
    /// reading the cache) can tell why `session.json` is no longer imported from the old layout.
    static func migrationMarkerURL(for document: URL) -> URL {
        root.appendingPathComponent(legacyKey(for: document) + ".migration")
    }

    /// The reason the last legacy-cache migration of `document` could not import its staged page
    /// edits, or `nil` when there is nothing to report.
    ///
    /// The recovery path turns this into `AppState.lastError`; it is deliberately not consumed
    /// here, so every lookup that retries a failed migration reports the same cause.
    public static func migrationFailure(for document: URL) -> String? {
        migrationFailures[canonicalURL(document).path]
    }

    /// One migration failure. The sentence names the consequence (the staged edits were kept) so
    /// the recovery path can show it without inventing a second explanation.
    private struct LegacyMigrationError: LocalizedError {
        let detail: String
        var errorDescription: String? {
            "The cached page-editing session in the previous cache location could not be moved "
                + "to the current one; its files were left untouched: \(detail)"
        }
    }

    public static var root: URL {
        if let rootOverride { return rootOverride }
        if let path = ProcessInfo.processInfo.environment["LYRA_READER_DOCUMENT_CACHE_DIR"], !path.isEmpty {
            return URL(fileURLWithPath: path, isDirectory: true)
        }
        return FileManager.default.urls(for: .cachesDirectory, in: .userDomainMask)[0]
            .appendingPathComponent("LyraReader/Documents", isDirectory: true)
    }

    public static func directory(for document: URL) -> URL {
        guard let identity = documentIdentity(for: document) else {
            // No bytes to identify (a deleted recent file, a destination not written yet): keep
            // the historical path-only directory so the caller still has a stable location.
            let legacy = legacyDirectory(for: document)
            try? FileManager.default.createDirectory(at: legacy, withIntermediateDirectories: true)
            return legacy
        }
        let directory = root.appendingPathComponent(identity, isDirectory: true)
        let path = canonicalURL(document).path
        migrationFailures.removeValue(forKey: path)
        do {
            try migrateLegacyDirectory(for: document, to: directory)
        } catch {
            migrationFailures[path] = error.localizedDescription
        }
        try? FileManager.default.createDirectory(at: directory, withIntermediateDirectories: true)
        return directory
    }

    /// The persistent reader state that must survive an in-place save.
    ///
    /// The document's content hash changes when a command replaces the PDF, so the directory
    /// key changes too. These are the files that are reader state rather than a picture of the
    /// old bytes: annotations and their pending deletions, the source stamp, translations,
    /// summaries, document knowledge, and region conversations. Transient page-edit sessions
    /// (`session-*` directories and `session.json`) are deliberately not carried — the save that
    /// changes the bytes is what retires them.
    private static let carriedFileNames = [
        "annotations.json",
        "changes.json",
        "source.json",
        "translations.json",
        "summaries.json",
        AIReadingStore.fileName,
        "document-knowledge-v1.json",
        "document-understanding-v2.json",
        "region-conversations-v1.json",
    ]

    /// A previously used filename can have its own drafts, even when no PDF remains.
    /// Refuse conflicts and allow the caller to roll back the filesystem rename.
    static func copyForRename(from source: URL, to destination: URL) throws {
        guard source != destination else { return }
        let manager = FileManager.default
        AIReadingStore.finishPendingWrites()
        let files = carriedFileNames + ["session.json"]
        for name in files {
            let old = source.appendingPathComponent(name)
            let new = destination.appendingPathComponent(name)
            if manager.fileExists(atPath: new.path), !manager.contentsEqual(atPath: old.path, andPath: new.path) {
                throw NSError(domain: "LyraReader.Rename", code: 2, userInfo: [
                    NSLocalizedDescriptionKey: "This name has different saved reading data. Choose another name."
                ])
            }
        }
        for name in carriedFileNames {
            let old = source.appendingPathComponent(name)
            let new = destination.appendingPathComponent(name)
            if manager.fileExists(atPath: old.path), !manager.fileExists(atPath: new.path) {
                try manager.copyItem(at: old, to: new)
            }
        }
    }

    /// Copy the persistent files from the previous identity's directory into the new one.
    ///
    /// Called by the shell immediately after an in-place write changed the bytes. Never
    /// overwrites an existing new-key file and never deletes the old copy.
    public static func carryDocumentState(from source: URL, to destination: URL) {
        guard source.path != destination.path else { return }
        AIReadingStore.finishPendingWrites()
        let manager = FileManager.default
        try? manager.createDirectory(at: destination, withIntermediateDirectories: true)
        for name in carriedFileNames {
            let old = source.appendingPathComponent(name)
            let new = destination.appendingPathComponent(name)
            guard manager.fileExists(atPath: old.path) else { continue }
            // The new-key `source.json` was written *after* the replacement and describes the
            // new bytes; never overwrite it with the pre-save stamp. Every other file is the
            // cleaned post-save state and belongs to this explicitly authorised replacement.
            if name == "source.json", manager.fileExists(atPath: new.path) { continue }
            try? manager.removeItem(at: new)
            try? manager.copyItem(at: old, to: new)
        }
    }

    public static func annotationsURL(for document: URL) -> URL {
        directory(for: document).appendingPathComponent("annotations.json")
    }

    /// In-place translations live in the document's edit-cache directory, beside the annotations
    /// and revisions. They are never written next to the PDF: a translation is reader state, not
    /// document content, and it must not travel with a shared file.
    public static func translationsURL(for document: URL) -> URL {
        directory(for: document).appendingPathComponent("translations.json")
    }

    struct SourceStamp: Codable, Equatable {
        let size: Int
        let modified: Date?
        let sha256: String
        init(_ url: URL) throws {
            let data = try Data(contentsOf: url, options: .mappedIfSafe)
            // URL resource values can cache the pre-save size after an atomic replacement.
            // Measure the bytes that were hashed, and fetch the optional date afresh.
            size = data.count
            modified = (try? FileManager.default.attributesOfItem(atPath: url.path))?[.modificationDate] as? Date
            sha256 = SHA256.hash(data: data).map { String(format: "%02x", $0) }.joined()
        }
        static func == (lhs: SourceStamp, rhs: SourceStamp) -> Bool {
            // Older stamps may have a stale URL-cached size. The full content digest is the
            // authority, so those records must not block a byte-identical PDF.
            lhs.sha256 == rhs.sha256
        }
    }

    enum CacheError: LocalizedError {
        /// The PDF's identity no longer matches the one recorded with the cache. The message
        /// names the recorded and current `size`/`sha256` so a reader can tell which file moved.
        case sourceChanged(String)
        /// `source.json` exists but cannot be decoded. This is metadata, not annotation
        /// records: it never blocks loading the annotations themselves.
        case sourceMetadata(String)
        case backupVerification
        var errorDescription: String? {
            switch self {
            case .sourceChanged(let detail):
                return detail
            case .sourceMetadata(let detail):
                return "The PDF's saved source stamp could not be read: \(detail)"
            case .backupVerification:
                return "The recovery data could not be verified. The original files were kept."
            }
        }
    }

    /// How today's PDF compares with the `source.json` recorded beside the annotation cache.
    ///
    /// Loading is deliberately separated from this check. A changed PDF means the cache may
    /// describe a different revision of the document, which is a reason to refuse replacing
    /// that PDF (see ``validateSource``), not a reason to call a perfectly readable annotation
    /// cache corrupt. Only a decode failure of `annotations.json`/`changes.json` blocks writes.
    enum SourceStatus: Equatable {
        case missing
        case matches
        case changed(saved: SourceStamp, current: SourceStamp)
        case unreadable(String)
    }

    static func sourceStatus(for document: URL, cacheDirectory: URL? = nil) -> SourceStatus {
        let metadata = (cacheDirectory ?? directory(for: document)).appendingPathComponent("source.json")
        guard FileManager.default.fileExists(atPath: metadata.path),
              FileManager.default.fileExists(atPath: document.path) else { return .missing }
        let expected: SourceStamp
        do {
            expected = try JSONDecoder().decode(SourceStamp.self, from: Data(contentsOf: metadata))
        } catch {
            return .unreadable(AnnotationRecords.describe(error))
        }
        do {
            let current = try SourceStamp(document)
            return current == expected ? .matches : .changed(saved: expected, current: current)
        } catch {
            return .unreadable(error.localizedDescription)
        }
    }

    /// Older builds copied a previous version's drafts into a new content-keyed directory.
    /// A decoded stamp with a different digest proves that those records describe other bytes.
    /// Preserve that entire directory before opening today's PDF with a fresh cache.
    static func isolatePreviousVersionState(for document: URL) throws -> URL? {
        let directory = directory(for: document)
        guard case .changed = sourceStatus(for: document, cacheDirectory: directory) else { return nil }
        let backup = root.appendingPathComponent("previous-version-\(UUID().uuidString)-\(directory.lastPathComponent)")
        try FileManager.default.moveItem(at: directory, to: backup)
        try FileManager.default.createDirectory(at: directory, withIntermediateDirectories: true)
        return backup
    }

    static func sourceChangeMessage(saved: SourceStamp, current: SourceStamp) -> String {
        "The PDF changed outside LyraReader (recorded size \(saved.size), sha256 \(saved.sha256.prefix(12))…;"
            + " current size \(current.size), sha256 \(current.sha256.prefix(12))…)."
            + " Its saved annotations were kept; restore the recorded file or back up the recovery data"
            + " before starting fresh."
    }

    static func recordSource(for document: URL) throws {
        guard FileManager.default.fileExists(atPath: document.path) else { return }
        try JSONEncoder().encode(SourceStamp(document)).write(
            to: directory(for: document).appendingPathComponent("source.json"), options: .atomic)
    }

    static func validateSource(for document: URL, cacheDirectory: URL? = nil) throws {
        switch sourceStatus(for: document, cacheDirectory: cacheDirectory) {
        case .missing, .matches:
            return
        case .changed(let saved, let current):
            throw CacheError.sourceChanged(sourceChangeMessage(saved: saved, current: current))
        case .unreadable(let detail):
            throw CacheError.sourceMetadata(detail)
        }
    }

    static func prepareAnnotations(for document: URL) throws -> URL {
        let cache = annotationsURL(for: document)
        if FileManager.default.fileExists(atPath: cache.path)
            || FileManager.default.fileExists(atPath: pendingStateURL(for: document).path)
            || FileManager.default.fileExists(atPath: recoveryURL(for: document).path) {
            // Reading the cache is not the moment to judge the PDF's identity. `loadAnnotations`
            // decodes the records first and decides separately whether a changed PDF is safe to
            // adopt (nothing cached yet) or needs the explicit recovery choice (cached work).
            // `validateSource` still guards every operation that would replace the PDF itself.
            if !FileManager.default.fileExists(atPath: directory(for: document).appendingPathComponent("source.json").path) {
                try recordSource(for: document)
            }
            return cache
        }
        try recordSource(for: document)
        return cache
    }

    static func recoveryURL(for document: URL) -> URL {
        directory(for: document).appendingPathComponent("session.json")
    }

    static func pendingStateURL(for document: URL) -> URL {
        directory(for: document).appendingPathComponent("changes.json")
    }

    static func newSessionDirectory(for document: URL) throws -> URL {
        let result = directory(for: document).appendingPathComponent("session-\(UUID().uuidString)", isDirectory: true)
        try FileManager.default.createDirectory(at: result, withIntermediateDirectories: true)
        return result
    }

    // MARK: - Resolved (clean) quit handshake

    /// The marker that records a quit the reader resolved with Save or Discard.
    ///
    /// **Why a marker instead of deleting the drafts at quit.** A crash, SIGKILL or power loss
    /// before the quit handshake must still be recoverable: the next launch offers the same
    /// drafts it always did. Only a quit the reader actually answered writes this marker, and
    /// the next open of that document consumes it *before* either recovery path runs, so the
    /// resolved drafts are retired exactly once.
    ///
    /// The marker lives in the legacy path-keyed cache root. Its digests bind it to the exact
    /// resolved drafts; a replacement PDF never imports another content identity's drafts.
    package struct CleanExitRecord: Codable, Equatable {
        package let version: Int
        package let resolution: String
        package let resolvedAt: Double
        /// Whether `session.json` existed when the quit was resolved. A session that appears
        /// later (which a normal quit cannot do) invalidates the marker rather than looking like
        /// the resolved one.
        package let hadPageEditSession: Bool
        package let sessionDirectory: String?
        package let sessionRevision: UInt32?
        package let sessionOperationCount: Int?
        /// SHA-256 of `changes.json` at the moment the quit was resolved, or nil when the file
        /// did not exist. That file records the pending dirty flag, file deletions and erased
        /// strokes, so a deletion or eraser action after the marker invalidates it.
        package let changesDigest: String?
        /// SHA-256 of `annotations.json` at the moment the quit was resolved, or nil when the
        /// reader had no annotation cache yet.
        ///
        /// New annotation work has to be detected through this file, not through
        /// `changes.json`: the latter records only the dirty flag and the pending deletions, so
        /// adding another annotation can leave its decoded contents (and therefore its ideal
        /// bytes) identical. The digest of the records file changes with the work itself. A
        /// marker that cannot prove both files are the ones the reader resolved is treated as
        /// stale, so the drafts are recovered instead of being retired unseen.
        package let annotationsDigest: String?
    }

    /// The marker schema this build writes and accepts. Version 2 adds ``annotationsDigest``;
    /// a version 1 marker cannot prove the annotation records were unchanged, so it is retired
    /// and the drafts are recovered instead of being swallowed.
    private static let cleanExitVersion = 2

    package enum CleanExitResolution: String, Sendable {
        case save
        case discard
    }

    private static func cleanExitURL(for document: URL) -> URL {
        root.appendingPathComponent(legacyKey(for: document) + ".clean-exit.json")
    }

    private static func fileDigest(_ url: URL) -> String? {
        guard let data = try? Data(contentsOf: url) else { return nil }
        return SHA256.hash(data: data).map { String(format: "%02x", $0) }.joined()
    }

    /// Whether a resolved-quit marker is present, for diagnostics and the native checks.
    package static func hasCleanExitMarker(for document: URL) -> Bool {
        FileManager.default.fileExists(atPath: cleanExitURL(for: document).path)
    }

    private struct RecoveryFingerprint {
        let directory: String?
        let revision: UInt32?
        let operationCount: Int?
        /// Where the active page-edit session keeps the annotation records it writes. While a
        /// session is open the shell switches `annotationsURL` to this file, so the quit marker
        /// has to fingerprint the same file rather than the original document's cache copy.
        let annotationRecordsURL: URL?
    }

    /// The stable identity of the recovery session: its directory, revision and operation count.
    /// A termination flush rewrites `session.json` without changing any of them, so a flush
    /// between the marker write and process exit cannot invalidate the handshake.
    private static func recoveryFingerprint(for document: URL) -> RecoveryFingerprint? {
        guard let data = try? Data(contentsOf: recoveryURL(for: document)),
              let object = try? JSONSerialization.jsonObject(with: data),
              let root = object as? [String: Any],
              let session = root["session"] as? [String: Any] else { return nil }
        return RecoveryFingerprint(
            directory: session["directory"] as? String,
            revision: (session["revisionNumber"] as? NSNumber)?.uint32Value,
            operationCount: (session["operations"] as? [Any])?.count,
            annotationRecordsURL: (session["annotationRecordsURL"] as? String)
                .flatMap(URL.init(string:))
        )
    }

    /// The annotation records file and the pending-state file the reader is actually writing.
    ///
    /// A page-edit session redirects the annotation cache to `annotationRecordsURL` inside the
    /// session directory (and `changes.json` lives beside it). The quit marker must fingerprint
    /// that pair; using the original document's identity-directory files would miss work done
    /// while the session was open and would also compare against a file the reader is not using.
    private static func cleanExitDraftFiles(
        for document: URL
    ) -> (annotations: URL, changes: URL) {
        if let records = recoveryFingerprint(for: document)?.annotationRecordsURL {
            return (
                annotations: records,
                changes: records.deletingLastPathComponent()
                    .appendingPathComponent("changes.json")
            )
        }
        return (annotations: annotationsURL(for: document), changes: pendingStateURL(for: document))
    }

    /// Records the reader's resolved quit for `document`.
    ///
    /// Writes nothing but this marker: the drafts stay where they are until the next open, so a
    /// crash after the decision and before exit still cannot lose the bytes the reader has not
    /// seen resolved. Returns false when the marker itself cannot be written; the caller must
    /// then abort the quit instead of claiming a clean exit.
    @discardableResult
    package static func recordCleanExit(
        for document: URL,
        resolution: CleanExitResolution
    ) -> Bool {
        let hadSession = FileManager.default.fileExists(atPath: recoveryURL(for: document).path)
        let fingerprint = recoveryFingerprint(for: document)
        let drafts = cleanExitDraftFiles(for: document)
        let record = CleanExitRecord(
            version: cleanExitVersion,
            resolution: resolution.rawValue,
            resolvedAt: Date().timeIntervalSince1970,
            hadPageEditSession: hadSession,
            sessionDirectory: fingerprint?.directory,
            sessionRevision: fingerprint?.revision,
            sessionOperationCount: fingerprint?.operationCount,
            changesDigest: fileDigest(drafts.changes),
            annotationsDigest: fileDigest(drafts.annotations)
        )
        do {
            let data = try JSONEncoder().encode(record)
            try FileManager.default.createDirectory(at: root, withIntermediateDirectories: true)
            try data.write(to: cleanExitURL(for: document), options: .atomic)
            FileHandle.standardError.write(Data((
                "lyra-reader-quit: recorded a resolved \(resolution.rawValue) quit for "
                + "\(document.lastPathComponent)\n"
            ).utf8))
            return true
        } catch {
            FileHandle.standardError.write(Data((
                "lyra-reader-quit: could not record the resolved quit for "
                + "\(document.lastPathComponent): \(error)\n"
            ).utf8))
            return false
        }
    }

    /// The marker for `document` when it still describes the drafts on disk.
    ///
    /// A marker whose page-edit session was replaced by a later session is stale: it is removed
    /// and normal recovery is allowed. An unreadable session cannot be compared, so it still
    /// counts as the resolved one — restoring a manifest that no longer parses is not recovery.
    package static func resolvedCleanExit(for document: URL) -> CleanExitRecord? {
        let url = cleanExitURL(for: document)
        guard let data = try? Data(contentsOf: url),
              let record = try? JSONDecoder().decode(CleanExitRecord.self, from: data) else {
            return nil
        }
        guard record.version == cleanExitVersion else {
            FileHandle.standardError.write(Data((
                "lyra-reader-quit: ignoring a clean-exit marker from an older build; "
                + "keeping recovery for \(document.lastPathComponent)\n"
            ).utf8))
            try? FileManager.default.removeItem(at: url)
            return nil
        }

        let manifest = recoveryURL(for: document)
        let manifestExists = FileManager.default.fileExists(atPath: manifest.path)
        let fingerprint = recoveryFingerprint(for: document)
        // An unreadable session cannot be compared, and the marker cannot locate that session's
        // annotation files without its manifest. Keep the historical decision for this case: the
        // resolved quit still stands, because restoring a manifest that no longer parses is not
        // recovery.
        if record.hadPageEditSession, manifestExists, fingerprint == nil {
            return record
        }

        // New annotation work after the marker rewrites one of these two files; that makes the
        // marker stale, and the new draft must be recovered rather than resolved away. Both are
        // required: changes.json can keep the same decoded contents when another annotation is
        // added, while annotations.json is the work itself.
        let drafts = cleanExitDraftFiles(for: document)
        guard fileDigest(drafts.changes) == record.changesDigest,
              fileDigest(drafts.annotations) == record.annotationsDigest else {
            FileHandle.standardError.write(Data((
                "lyra-reader-quit: unsaved annotation work appeared after the resolved quit; "
                + "keeping recovery for \(document.lastPathComponent)\n"
            ).utf8))
            try? FileManager.default.removeItem(at: url)
            return nil
        }

        guard record.hadPageEditSession else {
            if manifestExists {
                FileHandle.standardError.write(Data((
                    "lyra-reader-quit: a page-edit session appeared after the resolved quit; "
                    + "keeping recovery for \(document.lastPathComponent)\n"
                ).utf8))
                try? FileManager.default.removeItem(at: url)
                return nil
            }
            return record
        }
        guard manifestExists else { return record }
        guard let fingerprint else { return record }
        if fingerprint.directory == record.sessionDirectory,
           fingerprint.revision == record.sessionRevision,
           fingerprint.operationCount == record.sessionOperationCount {
            return record
        }
        FileHandle.standardError.write(Data((
            "lyra-reader-quit: the resolved quit marker is older than the cached editing session; "
            + "keeping recovery for \(document.lastPathComponent)\n"
        ).utf8))
        try? FileManager.default.removeItem(at: url)
        return nil
    }

    /// Removes the marker after the launch-side cleanup succeeded. A cleanup failure leaves it
    /// in place so the next open retries; the drafts are never restored meanwhile.
    package static func clearCleanExit(for document: URL) {
        try? FileManager.default.removeItem(at: cleanExitURL(for: document))
    }

    /// Retires the resolved page-edit session without restoring it.
    ///
    /// The manifest is moved aside, never deleted, and the session directory it names is removed
    /// only when it is a `session-*` child of this document's cache directory. The reader already
    /// chose Save or Discard, so this is the deferred half of that decision, not a silent discard
    /// during the quit.
    @discardableResult
    package static func retireResolvedRecoverySession(for document: URL) -> Bool {
        let manifest = recoveryURL(for: document)
        guard FileManager.default.fileExists(atPath: manifest.path) else { return true }
        let cacheDirectory = directory(for: document).standardizedFileURL
        if let directoryString = recoveryFingerprint(for: document)?.directory,
           let sessionDirectory = URL(string: directoryString)?.standardizedFileURL,
           sessionDirectory.path.hasPrefix(cacheDirectory.path + "/"),
           sessionDirectory.lastPathComponent.hasPrefix("session-") {
            try? FileManager.default.removeItem(at: sessionDirectory)
        }
        let manager = FileManager.default
        var retired = manifest.appendingPathExtension("resolved")
        if manager.fileExists(atPath: retired.path) {
            retired = manifest.deletingLastPathComponent()
                .appendingPathComponent("session-\(UUID().uuidString).resolved.json")
        }
        do {
            try manager.moveItem(at: manifest, to: retired)
            return true
        } catch {
            FileHandle.standardError.write(Data((
                "lyra-reader-quit: could not retire the resolved editing session for "
                + "\(document.lastPathComponent): \(error)\n"
            ).utf8))
            return false
        }
    }
}

extension String {
    /// This string when it is not empty, for `??` chains that prefer a non-empty cache key.
    var nonEmpty: String? { isEmpty ? nil : self }
}
