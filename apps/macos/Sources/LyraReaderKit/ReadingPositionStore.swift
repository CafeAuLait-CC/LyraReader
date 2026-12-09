import Foundation

/// Everything the shell needs to find a document's saved reading position.
///
/// The engine owns the document identity: ``LoadedDocument/documentId`` is the canonical path
/// plus the SHA-256 of the bytes, and ``LoadedDocument/contentSha256`` is that hash on its own.
/// A reading position wants both halves of that fact, for two different questions:
///
/// * **Which file is this?** The primary entry is keyed by the full `DocumentId`, exactly like
///   the annotation cache and every other document-scoped record. A symlink and its target
///   resolve to one canonical path and therefore one primary key.
/// * **Which paper is this?** A file that was moved, renamed or copied has the same bytes at a
///   different path, so its `DocumentId` changed. The content alias, keyed by the SHA-256 alone,
///   is consulted when the path has no primary entry yet. Opening the copy adopts the position
///   of the bytes it shares and writes the copy's own primary, after which the two files keep
///   independent positions. (An explicit in-app save is the deliberate exception: it carries the
///   reader's live position to the new content, because the reader must not jump after saving.)
///
/// A content alias is only a fallback index, never a document identity: while a primary exists
/// for the path it wins, so two copies do not overwrite each other's saved position. Identical
/// bytes at two paths sharing the position once (until each copy has saved its own) is the
/// intended "copy restores where I was" behaviour and the reason the alias exists.
///
/// # Migration
///
/// Older builds stored `readingPosition:<raw path>`. The legacy entry carries no bytes identity,
/// so a file that was replaced *before* the upgrade cannot be told apart from the file the old
/// build saved: the first lookup adopts the value for the identity that is open at that moment,
/// which is best-effort. What the migration can guarantee is that it happens at most once and
/// cannot be reused: the first adoption records a durable marker binding the path's legacy entry
/// to that identity, writes and verifies the new primary + alias, and only then removes the
/// legacy keys for the path that is open. A later file with different bytes at the same path
/// matches neither the marker nor the new primary, so it does not inherit the old position.
/// Legacy keys for paths that were never opened are left untouched.
///
/// # Bounds
///
/// UserDefaults has no eviction, so the store prunes itself once per process and, in tests, on
/// demand. Pruning removes document primaries whose recorded path no longer exists (a cheap
/// existence check, never a re-hash) unless the entry belongs to a document this process has
/// opened. Content aliases referenced by a surviving primary are always kept; unreferenced
/// aliases older than ``aliasLifetime`` are dropped, and the total is capped at ``aliasLimit``
/// by age. Legacy migration markers are never pruned: they are what proves a raw-path entry was
/// already consumed. Pruning is synchronous on the main actor, so it cannot interleave with a
/// save or a migration, and it never writes a legacy key back.
public enum ReadingPositionStore {
    /// The historical key shape: `readingPosition:<raw path>`.
    public static let legacyPrefix = "readingPosition:"
    /// The shape this store reads and writes.
    public static let versionedPrefix = "readingPosition:v2:"

    public static let documentPrefix = versionedPrefix + "document:"
    public static let contentPrefix = versionedPrefix + "content:"
    public static let pathPrefix = versionedPrefix + "path:"
    private static let metaPrefix = versionedPrefix + "meta:"
    private static let aliasTimePrefix = versionedPrefix + "aliasTime:"
    private static let markerPrefix = versionedPrefix + "legacy:"

    /// How many content aliases may survive pruning.
    public static let aliasLimit = 64
    /// How long an unreferenced content alias is kept. A position on a paper that has not been
    /// opened for a month is not worth an uncollectable defaults key, while a recent copy/rename
    /// still restores.
    public static let aliasLifetime: TimeInterval = 30 * 24 * 60 * 60

    /// Documents this process has opened. Pruning must never remove their entries even if the
    /// file was moved or deleted from under a live window.
    @MainActor private static var livePrimaryKeys: Set<String> = []
    @MainActor private static var liveContentShas: Set<String> = []
    @MainActor private static var didPrune = false

    // MARK: - Keys

    public static func documentKey(_ documentId: String) -> String {
        documentPrefix + documentId
    }

    public static func contentKey(forContentSha256 sha256: String) -> String {
        contentPrefix + sha256
    }

    public static func pathKey(forCanonicalPath path: String) -> String {
        pathPrefix + path
    }

    /// The key the identity's position is written under.
    public static func primaryKey(for identity: ReadingPositionIdentity) -> String {
        identity.primaryKey
    }

    /// The content fallback key, or `nil` when the engine could not hash the file.
    public static func contentAliasKey(for identity: ReadingPositionIdentity) -> String? {
        identity.contentAliasKey
    }

    /// The metadata key that records the path a `DocumentId` primary belongs to, so pruning can
    /// check existence without parsing an irreversible hash.
    public static func metaKey(forPrimaryKey key: String) -> String {
        metaPrefix + String(key.dropFirst(versionedPrefix.count))
    }

    public static func aliasTimeKey(forContentSha256 sha256: String) -> String {
        aliasTimePrefix + sha256
    }

    /// The durable record that the legacy raw-path entry for `url` was consumed, and by which
    /// primary identity. Keyed by the canonical path so every spelling of the file shares it.
    public static func migrationMarkerKey(for url: URL) -> String {
        markerPrefix + ReadingPositionIdentity.canonicalPath(for: url)
    }

    /// Every raw-path spelling this URL can be known by, in the order the migration tries them:
    /// the path it was opened with first, then progressively normalized spellings, then the
    /// symlink-resolved canonical path.
    ///
    /// A different alias that was never opened in this build (a symlink path when the target is
    /// opened) cannot be discovered from here; its legacy entry stays untouched until that path
    /// itself is opened.
    public static func legacyKeys(for url: URL) -> [String] {
        var paths: [String] = []
        func append(_ path: String?) {
            guard let path, !path.isEmpty, !paths.contains(path) else { return }
            paths.append(path)
        }
        append(url.path)
        append(url.standardizedFileURL.path)
        append(ReadingPositionIdentity.canonicalPath(for: url))
        return paths.map { legacyPrefix + $0 }
    }

    // MARK: - Reading

    /// The identity-keyed value only, with no alias adoption or legacy migration.
    ///
    /// This is the assertion point for "the save wrote the position under this document's own
    /// identity"; the migrating ``offset(for:at:defaults:)`` is the production read path.
    public static func primaryOffset(
        for identity: ReadingPositionIdentity,
        defaults: UserDefaults = .standard
    ) -> Double? {
        number(defaults.object(forKey: identity.primaryKey))
    }

    /// The content fallback value only, with no adoption.
    public static func contentAliasOffset(
        for identity: ReadingPositionIdentity,
        defaults: UserDefaults = .standard
    ) -> Double? {
        guard let key = identity.contentAliasKey else { return nil }
        return number(defaults.object(forKey: key))
    }

    /// The saved position for `identity`, or `nil` when there is none.
    ///
    /// A primary entry always wins. Otherwise a content alias is adopted (and this path gets its
    /// own primary), and only then is the legacy raw-path entry considered. Every successful
    /// admission marks the identity live so pruning cannot remove it.
    @MainActor public static func offset(
        for identity: ReadingPositionIdentity,
        at url: URL,
        defaults: UserDefaults = .standard
    ) -> Double? {
        markLive(identity)
        if identity.documentId == nil {
            debugLog("no engine DocumentId for \(identity.description); using the canonical path key")
        }
        if let value = number(defaults.object(forKey: identity.primaryKey)) {
            // Self-heal an alias that an interrupted carry or save did not write. This is the
            // only way a moved copy can inherit a position written before the alias existed.
            // An existing alias may be newer (another copy saved after this one), so do not
            // overwrite it: the content index follows the most recent save, not the most recent
            // open.
            ensureContentAlias(value, for: identity, defaults: defaults)
            return value
        }
        if let aliasKey = identity.contentAliasKey,
           let value = number(defaults.object(forKey: aliasKey)) {
            let retireLegacy = bindLegacyEntry(to: identity, at: url, defaults: defaults)
            writePrimary(value, for: identity, defaults: defaults)
            guard defaults.synchronize() else { return nil }
            if retireLegacy { removeLegacyEntries(at: url, defaults: defaults) }
            debugLog("adopted content alias for \(identity.description)")
            return value
        }
        return migrateLegacyEntry(for: identity, at: url, defaults: defaults)
    }

    // MARK: - Writing

    /// Writes the position under the identity's primary key and content alias.
    ///
    /// The alias is what lets a later move/rename/copy of the same bytes find the position; the
    /// primary is what keeps the two files independent once one of them saves again.
    @MainActor public static func save(
        _ offset: Double,
        for identity: ReadingPositionIdentity,
        at url: URL,
        defaults: UserDefaults = .standard
    ) {
        markLive(identity)
        let retireLegacy = bindLegacyEntry(to: identity, at: url, defaults: defaults)
        writePrimary(offset, for: identity, defaults: defaults)
        _ = defaults.synchronize()
        if retireLegacy { removeLegacyEntries(at: url, defaults: defaults) }
    }

    /// Carries the reader's live position across an explicit in-app save or replace.
    ///
    /// The new primary (and alias) are written and verified first; the old primary is retired
    /// only after that. A failed verification keeps the old entry, so a failed write can never
    /// leave the reader without the position they had. Content aliases are not retired: they are
    /// a content index, and the old revision's bytes may still exist in a backup or a copy.
    @MainActor @discardableResult
    public static func carry(
        from old: ReadingPositionIdentity?,
        to new: ReadingPositionIdentity,
        offset: Double,
        at url: URL,
        defaults: UserDefaults = .standard
    ) -> Bool {
        markLive(new)
        let retireLegacy = bindLegacyEntry(to: new, at: url, defaults: defaults)
        writePrimary(offset, for: new, defaults: defaults)
        guard defaults.synchronize(),
              number(defaults.object(forKey: new.primaryKey)) == offset else {
            debugLog("could not verify the carried position for \(new.description); old entry kept")
            return false
        }
        if let old, old.primaryKey != new.primaryKey,
           defaults.object(forKey: old.primaryKey) != nil {
            defaults.removeObject(forKey: old.primaryKey)
            defaults.removeObject(forKey: metaKey(forPrimaryKey: old.primaryKey))
            _ = defaults.synchronize()
        }
        if retireLegacy { removeLegacyEntries(at: url, defaults: defaults) }
        return true
    }

    /// Writes the content alias alone, without touching the primary.
    ///
    /// Used after a save reopened the document: the shell learned the new content digest only
    /// then, and the primary carry (done before the reopen) already had the position.
    public static func rememberContentAlias(
        _ offset: Double,
        for identity: ReadingPositionIdentity,
        defaults: UserDefaults = .standard
    ) {
        guard let sha = identity.contentSha256, let aliasKey = identity.contentAliasKey else {
            debugLog("no content digest for \(identity.description); keeping only the canonical path key")
            return
        }
        defaults.set(offset, forKey: aliasKey)
        defaults.set(Date().timeIntervalSince1970, forKey: aliasTimeKey(forContentSha256: sha))
    }

    /// Writes the content alias only when the content has none yet (self-healing the fallback).
    private static func ensureContentAlias(
        _ offset: Double,
        for identity: ReadingPositionIdentity,
        defaults: UserDefaults
    ) {
        guard let aliasKey = identity.contentAliasKey,
              defaults.object(forKey: aliasKey) == nil else { return }
        rememberContentAlias(offset, for: identity, defaults: defaults)
    }

    /// Removes every position key this store wrote for `identity` (not legacy keys).
    ///
    /// Test/cleanup helper. The content alias is shared by identical bytes, so callers that only
    /// want one path forgotten should use ``removePrimary(for:)``.
    public static func remove(
        _ identity: ReadingPositionIdentity,
        defaults: UserDefaults = .standard
    ) {
        removePrimary(for: identity, defaults: defaults)
        if let aliasKey = identity.contentAliasKey {
            defaults.removeObject(forKey: aliasKey)
            if let sha = identity.contentSha256 {
                defaults.removeObject(forKey: aliasTimeKey(forContentSha256: sha))
            }
        }
        _ = defaults.synchronize()
    }

    /// Removes the identity-keyed entry while leaving the shared content alias in place.
    public static func removePrimary(
        for identity: ReadingPositionIdentity,
        defaults: UserDefaults = .standard
    ) {
        defaults.removeObject(forKey: identity.primaryKey)
        defaults.removeObject(forKey: metaKey(forPrimaryKey: identity.primaryKey))
        _ = defaults.synchronize()
    }

    // MARK: - Pruning

    /// Runs the once-per-process launch prune. Checks that exercise pruning call ``prune``.
    @MainActor public static func pruneIfNeeded(defaults: UserDefaults = .standard) {
        guard !didPrune else { return }
        didPrune = true
        prune(defaults: defaults)
    }

    /// Drops document primaries whose recorded path no longer exists and bounds content aliases.
    ///
    /// Never removes a live document, a primary without path metadata (there is not enough
    /// information to judge it), a content alias still referenced by a surviving primary, or a
    /// legacy migration marker. It never writes a legacy key.
    @MainActor public static func prune(defaults: UserDefaults = .standard, now: Date = Date()) {
        let allKeys = Array(defaults.dictionaryRepresentation().keys)
        let fileManager = FileManager.default

        var survivingContent: Set<String> = []
        for key in allKeys where key.hasPrefix(documentPrefix) || key.hasPrefix(pathPrefix) {
            let identityIsLive = livePrimaryKeys.contains(key)
            let path: String?
            var contentSha: String?
            if key.hasPrefix(documentPrefix) {
                let meta = defaults.dictionary(forKey: metaKey(forPrimaryKey: key))
                path = meta?["path"] as? String
                contentSha = meta?["content"] as? String
            } else {
                // The canonical path is the key suffix; it is safe to parse.
                path = String(key.dropFirst(pathPrefix.count))
            }
            let exists = path.map { fileManager.fileExists(atPath: $0) } ?? false
            if identityIsLive || exists {
                if let contentSha { survivingContent.insert(contentSha) }
                continue
            }
            // A document primary without metadata cannot be checked cheaply. Keep it rather than
            // deleting a position for a file that may still exist.
            guard path != nil else { continue }
            defaults.removeObject(forKey: key)
            defaults.removeObject(forKey: metaKey(forPrimaryKey: key))
            debugLog("pruned saved position for missing \(path ?? "path")")
        }
        for key in allKeys where key.hasPrefix(contentPrefix) {
            let sha = String(key.dropFirst(contentPrefix.count))
            if liveContentShas.contains(sha) { survivingContent.insert(sha) }
        }

        var unreferenced: [(key: String, sha: String, time: TimeInterval)] = []
        for key in allKeys where key.hasPrefix(contentPrefix) {
            let sha = String(key.dropFirst(contentPrefix.count))
            guard !survivingContent.contains(sha), !liveContentShas.contains(sha) else { continue }
            let time = number(defaults.object(forKey: aliasTimeKey(forContentSha256: sha))) ?? 0
            if now.timeIntervalSince1970 - time > aliasLifetime {
                defaults.removeObject(forKey: key)
                defaults.removeObject(forKey: aliasTimeKey(forContentSha256: sha))
            } else {
                unreferenced.append((key, sha, time))
            }
        }

        // Keep the total alias count bounded by evicting the oldest unreferenced aliases. A
        // referenced alias is never evicted even when that leaves the count above the limit.
        let aliasCount = defaults.dictionaryRepresentation().keys
            .filter { $0.hasPrefix(contentPrefix) }.count
        var removable = aliasCount - aliasLimit
        if removable > 0 {
            for entry in unreferenced.sorted(by: { $0.time < $1.time }) {
                guard removable > 0 else { break }
                guard defaults.object(forKey: entry.key) != nil else { continue }
                defaults.removeObject(forKey: entry.key)
                defaults.removeObject(forKey: aliasTimeKey(forContentSha256: entry.sha))
                removable -= 1
            }
        }
        _ = defaults.synchronize()
    }

    // MARK: - Internals

    @MainActor private static func markLive(_ identity: ReadingPositionIdentity) {
        livePrimaryKeys.insert(identity.primaryKey)
        if let sha = identity.contentSha256 { liveContentShas.insert(sha) }
    }

    private static func writePrimary(
        _ offset: Double,
        for identity: ReadingPositionIdentity,
        defaults: UserDefaults
    ) {
        defaults.set(offset, forKey: identity.primaryKey)
        if identity.documentId != nil {
            var meta: [String: String] = ["path": identity.canonicalPath]
            if let sha = identity.contentSha256 { meta["content"] = sha }
            defaults.set(meta, forKey: metaKey(forPrimaryKey: identity.primaryKey))
        }
        rememberContentAlias(offset, for: identity, defaults: defaults)
    }

    private static func number(_ object: Any?) -> Double? {
        object as? Double
    }

    /// The raw-path value a build before the content identity stored, if any.
    private static func legacyValue(at url: URL, defaults: UserDefaults) -> Double? {
        for key in legacyKeys(for: url) {
            if let value = number(defaults.object(forKey: key)) { return value }
        }
        return nil
    }

    /// Records that the legacy entry for this path now belongs to `identity`. Returns whether
    /// the caller may remove the legacy keys after its own primary write has landed.
    ///
    /// The marker is written before anything is removed: if the process stops between the marker
    /// and the new primary, the same identity can still finish the migration (the legacy value
    /// is still there), while a different content identity at the same path sees a marker that
    /// names somebody else and must not adopt it. A marker for another identity is left alone:
    /// the leftover legacy key is inert, and deleting another document's migration evidence is
    /// not this path's business.
    private static func bindLegacyEntry(
        to identity: ReadingPositionIdentity,
        at url: URL,
        defaults: UserDefaults
    ) -> Bool {
        let markerKey = migrationMarkerKey(for: url)
        let marker = defaults.string(forKey: markerKey)
        let hasNumericLegacy = legacyKeys(for: url).contains {
            number(defaults.object(forKey: $0)) != nil
        }
        guard marker != nil || hasNumericLegacy else { return false }
        if let marker, marker != identity.primaryKey { return false }
        defaults.set(identity.primaryKey, forKey: markerKey)
        return true
    }

    private static func removeLegacyEntries(at url: URL, defaults: UserDefaults) {
        for key in legacyKeys(for: url) where number(defaults.object(forKey: key)) != nil {
            defaults.removeObject(forKey: key)
        }
        _ = defaults.synchronize()
    }

    private static func migrateLegacyEntry(
        for identity: ReadingPositionIdentity,
        at url: URL,
        defaults: UserDefaults
    ) -> Double? {
        let markerKey = migrationMarkerKey(for: url)
        if let marker = defaults.string(forKey: markerKey), marker != identity.primaryKey {
            // The raw-path entry was consumed by a different content identity. Do not reuse it.
            return nil
        }
        guard let value = legacyValue(at: url, defaults: defaults) else { return nil }
        // Bind first: the durable marker is what prevents a later replacement at this path from
        // re-adopting the raw-path entry if this process stops before the write is verified.
        defaults.set(identity.primaryKey, forKey: markerKey)
        writePrimary(value, for: identity, defaults: defaults)
        guard defaults.synchronize(),
              number(defaults.object(forKey: identity.primaryKey)) == value else {
            debugLog("legacy position for \(identity.description) was not verified; left in place")
            return nil
        }
        removeLegacyEntries(at: url, defaults: defaults)
        debugLog("migrated legacy position for \(identity.description)")
        return value
    }

    private static func debugLog(_ message: String) {
        #if DEBUG
        FileHandle.standardError.write(Data("lyra-reader-position: \(message)\n".utf8))
        #endif
    }
}

/// The canonical form of a document URL: symlinks resolved and path components standardized.
///
/// Deliberately the same normalization the engine uses in `DocumentId.canonical_path`, so a
/// symlink and its target name one key.
public struct ReadingPositionIdentity: Hashable, Sendable {
    public let canonicalPath: String
    /// The engine's `DocumentId`, or `nil` when the engine could not hash the file.
    public let documentId: String?
    /// The SHA-256 half of the `DocumentId`, or `nil` when it is unavailable.
    public let contentSha256: String?

    public init(url: URL, documentId: String? = nil, contentSha256: String? = nil) {
        canonicalPath = Self.canonicalPath(for: url)
        self.documentId = Self.nonEmpty(documentId)
        self.contentSha256 = Self.nonEmpty(contentSha256)
    }

    /// The primary storage key. Without an engine hash (a missing or unreadable file) the
    /// canonical path is the documented fallback, namespaced so it can never be mistaken for a
    /// `DocumentId` entry.
    public var primaryKey: String {
        if let documentId { return ReadingPositionStore.documentKey(documentId) }
        return ReadingPositionStore.pathKey(forCanonicalPath: canonicalPath)
    }

    /// The content fallback key used for a moved/renamed/copied file with the same bytes.
    public var contentAliasKey: String? {
        contentSha256.map(ReadingPositionStore.contentKey(forContentSha256:))
    }

    public var description: String {
        if let documentId { return "document \(documentId.prefix(12))…" }
        return "path \(canonicalPath)"
    }

    static func canonicalPath(for url: URL) -> String {
        url.standardizedFileURL.resolvingSymlinksInPath().path
    }

    private static func nonEmpty(_ value: String?) -> String? {
        guard let value else { return nil }
        let trimmed = value.trimmingCharacters(in: .whitespacesAndNewlines)
        return trimmed.isEmpty ? nil : trimmed
    }
}
