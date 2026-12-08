import CryptoKit
import Foundation
import LyraReaderKit

extension ReaderChecks {
    /// The stored reading position follows the engine's document identity instead of a raw path.
    ///
    /// The engine's `DocumentId` is the canonical path plus the SHA-256 of the bytes, so it makes
    /// a symlink and its target one document and keeps a replaced file from inheriting the old
    /// position. A position should also survive a copy/rename of unchanged bytes, which changes
    /// the path half; that is the content alias. The historical `readingPosition:<raw path>` key
    /// is migrated once, and an explicit in-app save carries the live position to the new
    /// DocumentId before the old entry is retired.
    ///
    /// Every state in this suite writes to an isolated `UserDefaults` suite, so its bytes (and
    /// therefore its content aliases) cannot collide with another suite's copy of a fixture.
    @MainActor static func readingPositionIdentityChecks(root: URL) async throws {
        let scratch = FileManager.default.temporaryDirectory
            .appendingPathComponent("lyra-reading-position-\(UUID().uuidString)")
        try FileManager.default.createDirectory(at: scratch, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: scratch) }

        // The runner points every state in this process at one throwaway suite; this suite only
        // needs to read the same store the states write.
        let defaults = AppState.readingPositionDefaults

        let fixture = root.appendingPathComponent("tests/fixtures/multipage.pdf")
        guard FileManager.default.fileExists(atPath: fixture.path) else {
            require(false, "the multipage reading-position fixture exists")
            return
        }
        let signedFixture = root.appendingPathComponent("tests/fixtures/signed-signature.pdf")

        /// A copy whose bytes are unique to this suite, so a content alias can never cross suites.
        func uniqueCopy(_ source: URL, _ name: String) throws -> URL {
            var bytes = try Data(contentsOf: source)
            bytes.append(Data("\n% lyra-reading-position-\(UUID().uuidString)\n".utf8))
            let url = scratch.appendingPathComponent(name)
            try bytes.write(to: url)
            return url
        }
        func plainCopy(_ source: URL, _ name: String) throws -> URL {
            let url = scratch.appendingPathComponent(name)
            try FileManager.default.copyItem(at: source, to: url)
            return url
        }
        func makeState() throws -> AppState {
            let state = AppState(engine: try RustEngine())
            state.setViewportSize(CGSize(width: 800, height: 500))
            return state
        }
        func identity(_ url: URL, _ state: AppState) -> ReadingPositionIdentity {
            ReadingPositionIdentity(
                url: url,
                documentId: state.document?.documentId,
                contentSha256: state.document?.contentSha256
            )
        }
        func identity(_ url: URL, documentId: String?, contentSha256: String? = nil) -> ReadingPositionIdentity {
            ReadingPositionIdentity(url: url, documentId: documentId, contentSha256: contentSha256)
        }
        /// The paper coordinate the save/flush logic persists (edge padding excluded).
        func paperOffset(_ state: AppState) -> CGFloat {
            state.scrollYPt - AppState.zoomPresetInsetPt / state.zoomFactor
        }
        func primary(_ identity: ReadingPositionIdentity) -> Double? {
            ReadingPositionStore.primaryOffset(for: identity, defaults: defaults)
        }
        func alias(_ identity: ReadingPositionIdentity) -> Double? {
            ReadingPositionStore.contentAliasOffset(for: identity, defaults: defaults)
        }
        func forget(_ identity: ReadingPositionIdentity) {
            ReadingPositionStore.remove(identity, defaults: defaults)
        }
        func forgetLegacy(_ url: URL) {
            for key in ReadingPositionStore.legacyKeys(for: url) {
                defaults.removeObject(forKey: key)
            }
            defaults.removeObject(forKey: ReadingPositionStore.migrationMarkerKey(for: url))
        }

        // ── 1. A symlink and its target are one document ─────────────────────────────────────
        let target = try uniqueCopy(fixture, "target.pdf")
        let link = scratch.appendingPathComponent("link.pdf")
        try FileManager.default.createSymbolicLink(at: link, withDestinationURL: target)

        let targetState = try makeState()
        require(targetState.open(url: target), "the symlink target opens")
        targetState.scroll(toFraction: 0.55)
        let targetPaper = paperOffset(targetState)
        require(targetPaper > 0, "the target has a reading position worth restoring")
        require(targetState.flushPendingPositionSave(), "the target's position saves")
        let targetIdentity = identity(target, targetState)
        require(abs((primary(targetIdentity) ?? -1) - Double(targetPaper)) < 0.5,
                "the position is stored under the target's DocumentId")

        let linkState = try makeState()
        require(linkState.open(url: link), "the symlink opens")
        require(linkState.document?.documentId == targetState.document?.documentId,
                "a symlink and its target share one engine DocumentId")
        require(abs(paperOffset(linkState) - targetPaper) < 0.5,
                "opening the symlink restores the target's position")
        require(linkState.document?.contentSha256 == targetState.document?.contentSha256,
                "the exposed content SHA is shared by the symlink and its target")

        // The exposed digest is the content half the engine hashed for the DocumentId: the
        // SHA-256 of the bytes it opened, not a second, differently-sourced hash.
        let openedBytes = try Data(contentsOf: target)
        let openedSha = SHA256.hash(data: openedBytes)
            .map { String(format: "%02x", $0) }.joined()
        require(targetState.document?.contentSha256 == openedSha,
                "the exposed content SHA is the SHA-256 of the opened bytes")

        forget(targetIdentity)
        forgetLegacy(target)
        forgetLegacy(link)

        // When the engine cannot hash a file (a missing or unreadable document), the canonical
        // path is the documented fallback identity: the position still persists and is never
        // mistaken for a DocumentId entry. No banner is shown for this best-effort case.
        let unhashable = scratch.appendingPathComponent("unhashable.pdf")
        let fallbackIdentity = ReadingPositionIdentity(url: unhashable)
        require(fallbackIdentity.primaryKey.hasPrefix(ReadingPositionStore.pathPrefix),
                "without a DocumentId the canonical path is the primary key")
        require(fallbackIdentity.contentAliasKey == nil,
                "without bytes there is no content alias")
        ReadingPositionStore.save(42, for: fallbackIdentity, at: unhashable, defaults: defaults)
        require(ReadingPositionStore.primaryOffset(for: fallbackIdentity, defaults: defaults) == 42,
                "the canonical-path fallback persists a position")
        ReadingPositionStore.remove(fallbackIdentity, defaults: defaults)
        require(ReadingPositionStore.primaryOffset(for: fallbackIdentity, defaults: defaults) == nil,
                "the fallback position can be removed")

        // ── 2. Copy/rename with unchanged bytes restores; different bytes do not ─────────────
        let original = try uniqueCopy(fixture, "original.pdf")
        let originalState = try makeState()
        require(originalState.open(url: original), "the original opens")
        originalState.scroll(toFraction: 0.45)
        let originalPaper = paperOffset(originalState)
        require(originalState.flushPendingPositionSave(), "the original's position saves")
        let originalIdentity = identity(original, originalState)

        let copied = scratch.appendingPathComponent("copied.pdf")
        try FileManager.default.copyItem(at: original, to: copied)
        let copyState = try makeState()
        require(copyState.open(url: copied), "a byte-identical copy opens")
        let copyIdentity = identity(copied, copyState)
        require(copyIdentity.primaryKey != originalIdentity.primaryKey,
                "the copy has a different path, so a different DocumentId")
        require(abs(paperOffset(copyState) - originalPaper) < 0.5,
                "a copy with unchanged bytes restores the original's position")
        require(copyIdentity.contentSha256 == originalIdentity.contentSha256,
                "the copy shares the original's content identity")
        require(primary(copyIdentity) != nil,
                "adopting the alias writes the copy's own primary entry")

        copyState.scroll(toFraction: 0.8)
        let copyPaper = paperOffset(copyState)
        require(copyState.flushPendingPositionSave(), "the copy's own position saves")
        require(abs((primary(originalIdentity) ?? -1) - Double(originalPaper)) < 0.5,
                "the copy's save leaves the original's entry intact")
        require(abs((primary(copyIdentity) ?? -1) - Double(copyPaper)) < 0.5,
                "the copy saves under its own DocumentId")

        let moved = scratch.appendingPathComponent("moved.pdf")
        try FileManager.default.moveItem(at: copied, to: moved)
        let movedState = try makeState()
        require(movedState.open(url: moved), "the renamed copy opens")
        let movedIdentity = identity(moved, movedState)
        require(abs(paperOffset(movedState) - copyPaper) < 0.5,
                "a rename with unchanged bytes restores the copy's position")
        require(movedState.document?.documentId != copyState.document?.documentId,
                "the rename changed the path half of the DocumentId")

        let originalAgain = try makeState()
        require(originalAgain.open(url: original), "the original reopens after the copy saved")
        require(abs(paperOffset(originalAgain) - originalPaper) < 0.5,
                "the original keeps its own position; the content alias did not overwrite it")

        // Replacing the renamed file with different bytes gives it a new content identity and
        // therefore no entry: the same path must not inherit the old bytes' position.
        var replacedBytes = try Data(contentsOf: original)
        replacedBytes.append(Data("\n% lyra-replaced-\(UUID().uuidString)\n".utf8))
        try replacedBytes.write(to: moved)
        let replacedState = try makeState()
        require(replacedState.open(url: moved), "the replaced file opens")
        let replacedIdentity = identity(moved, replacedState)
        require(replacedIdentity.contentSha256 != movedIdentity.contentSha256,
                "the replacement has different bytes")
        require(replacedState.scrollYPt == 0,
                "a different revision at the same path does not inherit the position")
        require(primary(replacedIdentity) == nil,
                "no position is written for the new content by restoring the old one")

        forget(originalIdentity)
        forget(copyIdentity)
        forget(movedIdentity)
        forget(replacedIdentity)
        forgetLegacy(copied)

        // ── 3. Legacy raw-path migration: once, bound to an identity, never for other bytes ──
        let legacyDocument = try uniqueCopy(fixture, "legacy.pdf")
        let legacyKey = "readingPosition:" + legacyDocument.path
        defaults.set(123.0, forKey: legacyKey)
        let neverOpened = scratch.appendingPathComponent("never-opened.pdf")
        let neverOpenedKey = "readingPosition:" + neverOpened.path
        defaults.set(456.0, forKey: neverOpenedKey)

        let migrated = try makeState()
        require(migrated.open(url: legacyDocument), "the legacy-position document opens")
        let migratedIdentity = identity(legacyDocument, migrated)
        require(abs(paperOffset(migrated) - 123) < 1,
                "the legacy raw-path position is restored on the first lookup")
        require(abs((primary(migratedIdentity) ?? -1) - 123) < 0.5,
                "the legacy value is adopted under the current DocumentId")
        require(defaults.object(forKey: legacyKey) == nil,
                "the migrated legacy key is retired for the path that is open")
        require((defaults.object(forKey: neverOpenedKey) as? Double) == 456,
                "legacy keys for paths that are not open are left untouched")
        require(defaults.string(forKey: ReadingPositionStore.migrationMarkerKey(for: legacyDocument))
                    == migratedIdentity.primaryKey,
                "the migration is durably bound to the identity that consumed it")
        ReadingPositionStore.prune(defaults: defaults)
        require(defaults.object(forKey: legacyKey) == nil,
                "pruning never resurrects a retired legacy key")

        // Exactly once: a leftover raw-path entry must not override the identity key, and because
        // the marker names the first identity, it must not be adopted by a replacement either.
        defaults.set(999.0, forKey: legacyKey)
        let sameAgain = try makeState()
        require(sameAgain.open(url: legacyDocument), "the migrated document opens again")
        require(abs(paperOffset(sameAgain) - 123) < 1,
                "the identity key wins over a leftover raw-path entry")

        var replacementBytes = try Data(contentsOf: legacyDocument)
        replacementBytes.append(Data("\n% lyra-legacy-replaced-\(UUID().uuidString)\n".utf8))
        try replacementBytes.write(to: legacyDocument)
        let replaced = try makeState()
        require(replaced.open(url: legacyDocument), "the replacement of the migrated document opens")
        let replacedLegacyIdentity = identity(legacyDocument, replaced)
        require(replaced.scrollYPt == 0,
                "a different content identity does not use the raw-path entry")
        require(primary(replacedLegacyIdentity) == nil,
                "the raw-path entry is not copied to the replacement's identity")

        forget(migratedIdentity)
        forget(replacedLegacyIdentity)
        forgetLegacy(legacyDocument)
        forgetLegacy(neverOpened)
        defaults.removeObject(forKey: neverOpenedKey)

        // ── 4. An explicit save carries the position; a failed save keeps it ────────────────
        let saveDocument = try uniqueCopy(fixture, "save.pdf")
        let saver = try makeState()
        require(saver.open(url: saveDocument), "the save-carry document opens")
        saver.scroll(toFraction: 0.5)
        require(saver.flushPendingPositionSave(), "the pre-save position saves")
        let positionBeforeSave = paperOffset(saver)
        let oldSaveIdentity = identity(saveDocument, saver)
        require(abs((primary(oldSaveIdentity) ?? -1) - Double(positionBeforeSave)) < 0.5,
                "the pre-save position is stored under the pre-save DocumentId")

        require(saver.placeStickyNote(page: 0, at: CGPoint(x: 120, y: 120)),
                "an annotation is placed before the save")
        saver.updateEditingText("Carries the reading position")
        _ = saver.commitTextEditing()
        let saved = await saver.replaceOriginalWithSavedAnnotations()
        require(saved, "the annotation save replaces the original")
        require(abs(paperOffset(saver) - positionBeforeSave) < 0.5,
                "the reader does not jump after saving")
        let newSaveIdentity = identity(saveDocument, saver)
        require(newSaveIdentity.primaryKey != oldSaveIdentity.primaryKey,
                "the saved bytes have a new DocumentId")
        require(abs((primary(newSaveIdentity) ?? -1) - Double(positionBeforeSave)) < 0.5,
                "the current position is carried to the new DocumentId")
        require(primary(oldSaveIdentity) == nil,
                "the old identity entry is retired only after the new one is written")
        require(abs((alias(newSaveIdentity) ?? -1) - Double(positionBeforeSave)) < 0.5,
                "the new content gets an alias for a later move or rename")

        // A properties save takes the other path through the shell: it must write the new entry
        // before reopening, so the ordinary restore (not a special case in the open path) puts
        // the reader back without a jump.
        let propertiesDocument = try uniqueCopy(fixture, "properties.pdf")
        let propertiesState = try makeState()
        require(propertiesState.open(url: propertiesDocument), "the properties document opens")
        propertiesState.scroll(toFraction: 0.35)
        let propertiesPaper = paperOffset(propertiesState)
        let propertiesOldIdentity = identity(propertiesDocument, propertiesState)
        propertiesState.loadDocumentInfo(force: true)
        try await eventually("the document information loads",
                             { propertiesState.documentInfo != nil })
        propertiesState.updateDocumentProperty(.title, text: "Reading position carry")
        require(propertiesState.canReplaceOriginalWithDocumentProperties,
                "the properties write is available")
        let propertiesSaved = await propertiesState.replaceOriginalWithProperties()
        require(propertiesSaved, "the properties save replaces the original")
        require(abs(paperOffset(propertiesState) - propertiesPaper) < 0.5,
                "the reader does not jump after a properties save")
        let propertiesNewIdentity = identity(propertiesDocument, propertiesState)
        require(abs((primary(propertiesNewIdentity) ?? -1) - Double(propertiesPaper)) < 0.5,
                "the properties save carries the position to the new DocumentId")
        require(primary(propertiesOldIdentity) == nil,
                "the properties save retires the old identity entry")

        // A write refused before it touches the file must leave the old entry and position alone.
        let signed = try plainCopy(signedFixture, "signed.pdf")
        let signedState = try makeState()
        require(signedState.open(url: signed), "the signed document opens")
        require(signedState.isReadOnlyDocument, "the signed document is read-only")
        signedState.scroll(toFraction: 0.4)
        let signedPaper = paperOffset(signedState)
        let signedIdentity = identity(signed, signedState)
        require(signedState.flushPendingPositionSave(), "the signed document's position saves")
        let signedReplaced = await signedState.replaceOriginalWithSavedAnnotations()
        require(!signedReplaced, "a read-only document refuses the in-place save")
        require(abs((primary(signedIdentity) ?? -1) - Double(signedPaper)) < 0.5,
                "a failed save keeps the old identity's position")
        require(abs(paperOffset(signedState) - signedPaper) < 0.5,
                "a failed save leaves the reader where they were")

        forget(oldSaveIdentity)
        forget(newSaveIdentity)
        forget(propertiesOldIdentity)
        forget(propertiesNewIdentity)
        forget(signedIdentity)

        // ── 5. Round-trip, content clamp, and the tab/window snapshot ───────────────────────
        let roundTrip = try uniqueCopy(fixture, "round-trip.pdf")
        let roundTripFirst = try makeState()
        require(roundTripFirst.open(url: roundTrip), "the round-trip document opens")
        roundTripFirst.gotoPage(1)
        roundTripFirst.scroll(byScreenPoints: 150)
        let roundTripPaper = paperOffset(roundTripFirst)
        let roundTripPage = roundTripFirst.currentPage
        require(roundTripFirst.flushPendingPositionSave(), "the round-trip position saves")

        let roundTripSecond = try makeState()
        require(roundTripSecond.open(url: roundTrip), "the round-trip document reopens")
        require(abs(paperOffset(roundTripSecond) - roundTripPaper) < 0.5,
                "the current page/scroll round-trips through the identity key")
        require(roundTripSecond.currentPage == roundTripPage,
                "the restored position lands on the saved page")
        let roundTripIdentity = identity(roundTrip, roundTripSecond)

        // A position saved on a page that the content no longer has must clamp to the end, not
        // restore to a negative or past-the-end offset.
        let bottomState = try makeState()
        require(bottomState.open(url: roundTrip), "a probe opens for the clamp reference")
        bottomState.scroll(toFraction: 1)
        let bottom = bottomState.scrollYPt
        _ = bottomState.flushPendingPositionSave()
        ReadingPositionStore.save(1_000_000, for: roundTripIdentity, at: roundTrip, defaults: defaults)
        let clampedState = try makeState()
        require(clampedState.open(url: roundTrip), "the document reopens with an oversized position")
        require(abs(clampedState.scrollYPt - bottom) < 0.5,
                "an oversized saved position clamps to the content end")
        require(clampedState.scrollYPt >= 0, "the clamped position is never negative")

        let tabA = try uniqueCopy(fixture, "tab-a.pdf")
        let tabB = try uniqueCopy(fixture, "tab-b.pdf")
        let tabs = try makeState()
        require(tabs.newTab(url: tabA), "the first snapshot tab opens")
        let tabAIdentity = identity(tabA, tabs)
        require(tabs.newTab(url: tabB), "the second snapshot tab opens")
        let tabBIdentity = identity(tabB, tabs)
        tabs.gotoPage(2)
        tabs.scroll(byScreenPoints: 80)
        let tabPaper = paperOffset(tabs)
        let tabPage = tabs.currentPage
        let activeIndex = tabs.activeTabIndex
        require(activeIndex != nil, "a tab is active")
        tabs.selectTab(0)
        tabs.selectTab(activeIndex ?? 0)
        require(abs(paperOffset(tabs) - tabPaper) < 0.5,
                "a tab snapshot round-trips the scroll position")
        require(tabs.currentPage == tabPage, "a tab snapshot round-trips the current page")
        let transfer = tabs.prepareTabTransfer(at: activeIndex ?? 0)
        require(transfer != nil, "the tab can be prepared for a move to another window")
        if let transfer {
            require(abs(Double(transfer.scrollYPt) - Double(tabPaper)) < 0.5,
                    "the window-transfer snapshot carries the same paper position")
            require(transfer.currentPage == tabPage, "the transfer snapshot carries the page")
        }

        _ = tabs.flushPendingPositionSave()
        forget(roundTripIdentity)
        forget(tabAIdentity)
        forget(tabBIdentity)
        forgetLegacy(tabA)
        forgetLegacy(tabB)

        // ── 6. Bounded storage: pruning removes dead entries, never a live one ──────────────
        let pruneSuite = "lyrareader.reading-position-prune.\(UUID().uuidString)"
        guard let pruneDefaults = UserDefaults(suiteName: pruneSuite) else {
            require(false, "an isolated prune defaults suite can be created")
            return
        }
        pruneDefaults.removePersistentDomain(forName: pruneSuite)
        defer { pruneDefaults.removePersistentDomain(forName: pruneSuite) }

        let deadPath = scratch.appendingPathComponent("pruned.pdf")
        try Data("%PDF-1.7 pruned".utf8).write(to: deadPath)
        let deadIdentity = identity(deadPath, documentId: "dead-\(UUID().uuidString)",
                                    contentSha256: String(repeating: "a", count: 64))
        pruneDefaults.set(11.0, forKey: deadIdentity.primaryKey)
        pruneDefaults.set(
            ["path": deadPath.path, "content": deadIdentity.contentSha256 ?? ""],
            forKey: ReadingPositionStore.metaKey(forPrimaryKey: deadIdentity.primaryKey))
        pruneDefaults.set(11.0, forKey: deadIdentity.contentAliasKey ?? "")
        try FileManager.default.removeItem(at: deadPath)
        ReadingPositionStore.prune(defaults: pruneDefaults)
        require(ReadingPositionStore.primaryOffset(for: deadIdentity, defaults: pruneDefaults) == nil,
                "pruning drops a primary whose path no longer exists")

        let staleSha = String(repeating: "b", count: 64)
        let staleIdentity = identity(deadPath, documentId: nil, contentSha256: staleSha)
        ReadingPositionStore.rememberContentAlias(3, for: staleIdentity, defaults: pruneDefaults)
        ReadingPositionStore.prune(
            defaults: pruneDefaults,
            now: Date().addingTimeInterval(ReadingPositionStore.aliasLifetime + 60))
        require(ReadingPositionStore.contentAliasOffset(for: staleIdentity, defaults: pruneDefaults)
                    == nil,
                "an unreferenced content alias past its lifetime is pruned")

        let livePath = try uniqueCopy(fixture, "live.pdf")
        let liveState = try makeState()
        require(liveState.open(url: livePath), "the live document opens")
        let liveIdentity = identity(livePath, liveState)
        ReadingPositionStore.save(21, for: liveIdentity, at: livePath, defaults: pruneDefaults)
        try FileManager.default.removeItem(at: livePath)
        ReadingPositionStore.prune(
            defaults: pruneDefaults,
            now: Date().addingTimeInterval(ReadingPositionStore.aliasLifetime + 60))
        require(ReadingPositionStore.primaryOffset(for: liveIdentity, defaults: pruneDefaults) != nil,
                "pruning never removes the open document's entry")
        require(ReadingPositionStore.contentAliasOffset(for: liveIdentity, defaults: pruneDefaults)
                    != nil,
                "pruning keeps the alias a surviving primary references")

        let legacyOnlyPath = scratch.appendingPathComponent("legacy-only.pdf")
        let legacyOnlyKey = "readingPosition:" + legacyOnlyPath.path
        pruneDefaults.set(9.0, forKey: legacyOnlyKey)
        ReadingPositionStore.prune(defaults: pruneDefaults)
        require((pruneDefaults.object(forKey: legacyOnlyKey) as? Double) == 9,
                "pruning leaves a legacy key for a path that is not open alone")
        require(pruneDefaults.object(forKey: ReadingPositionIdentity(url: legacyOnlyPath).primaryKey)
                    == nil,
                "pruning never invents a new key from a legacy entry")

        let capBase = scratch.appendingPathComponent("alias-cap.pdf")
        for index in 0..<(ReadingPositionStore.aliasLimit + 8) {
            let sha = String(format: "%064x", index + 1)
            let capped = identity(capBase, documentId: nil, contentSha256: sha)
            ReadingPositionStore.rememberContentAlias(Double(index), for: capped,
                                                      defaults: pruneDefaults)
        }
        ReadingPositionStore.prune(defaults: pruneDefaults)
        let aliasKeys = pruneDefaults.dictionaryRepresentation().keys
            .filter { $0.hasPrefix(ReadingPositionStore.contentPrefix) }
        require(aliasKeys.count <= ReadingPositionStore.aliasLimit,
                "content aliases stay bounded (\(aliasKeys.count) ≤ \(ReadingPositionStore.aliasLimit))")

        print("Reading position identity checks passed")
    }
}
