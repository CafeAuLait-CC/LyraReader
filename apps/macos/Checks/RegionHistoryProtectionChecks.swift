import AppKit
import Foundation
import LyraReaderBindings
import LyraReaderKit

extension ReaderChecks {
    /// Fixtures derive only from the committed synthetic capture. Every assertion uses the
    /// production codec and AppState cache path; JSONSerialization is only input construction.
    @MainActor
    static func regionHistoryProtectionChecks(root: URL) async throws {
        let scratch = FileManager.default.temporaryDirectory.appendingPathComponent("lyra-region-protection-\(UUID())")
        let evidence = ProcessInfo.processInfo.environment["LYRA_READER_REGION_EVIDENCE_DIR"].map { URL(fileURLWithPath: $0) }
        if let evidence { try FileManager.default.createDirectory(at: evidence, withIntermediateDirectories: true) }
        func capture(_ name: String, _ bytes: Data) throws {
            if let evidence { try bytes.write(to: evidence.appendingPathComponent(name)) }
        }
        let oldCache = DocumentEditCache.rootOverride
        let oldEnvironment = ProcessInfo.processInfo.environment["LYRA_READER_DOCUMENT_CACHE_DIR"]
        let isolatedCache = scratch.appendingPathComponent("cache")
        DocumentEditCache.rootOverride = isolatedCache
        setenv("LYRA_READER_DOCUMENT_CACHE_DIR", isolatedCache.path, 1)
        defer {
            DocumentEditCache.rootOverride = oldCache
            if let oldEnvironment { setenv("LYRA_READER_DOCUMENT_CACHE_DIR", oldEnvironment, 1) }
            else { unsetenv("LYRA_READER_DOCUMENT_CACHE_DIR") }
            try? FileManager.default.removeItem(at: scratch)
        }
        try FileManager.default.createDirectory(at: scratch, withIntermediateDirectories: true)
        let source = scratch.appendingPathComponent("synthetic.pdf")
        try FileManager.default.copyItem(at: root.appendingPathComponent("tests/fixtures/text-page.pdf"), to: source)
        let directory = DocumentEditCache.directory(for: source)
        try FileManager.default.createDirectory(at: directory, withIntermediateDirectories: true)
        let file = directory.appendingPathComponent("region-conversations-v1.json")
        let fixture = try Data(contentsOf: root.appendingPathComponent("tests/fixtures/region-history/legacy-synthetic.json"))
        var legacy = (try JSONSerialization.jsonObject(with: fixture) as! [[String: Any]])[0]
        legacy.removeValue(forKey: "turns"); legacy.removeValue(forKey: "knowledgeNote")
        var multi = legacy
        multi["id"] = "00000002-1111-4222-8333-000000000002"
        multi["captureSha256"] = String(repeating: "a", count: 64)
        multi["knowledgeNote"] = "Synthetic note"
        multi["draftQuestion"] = "Unsent draft"
        multi["turns"] = (0..<12).map { index in
            ["id": String(format: "00000003-1111-4222-8333-%012d", index),
             "question": "q\(index)", "answer": "a\(index)", "state": "finished",
             "createdAt": 804000001.25 + Double(index), "sourcePages": [1]] as [String: Any]
        }
        var foreign = multi
        foreign["id"] = "00000004-1111-4222-8333-000000000004"
        foreign["futurePayload"] = ["version": 99]
        var foreignTurn = multi
        foreignTurn["id"] = "00000005-1111-4222-8333-000000000005"
        var turns = foreignTurn["turns"] as! [[String: Any]]
        turns[0]["futureTurn"] = "keep verbatim"; foreignTurn["turns"] = turns
        func raw(_ value: [String: Any]) throws -> String {
            String(decoding: try JSONSerialization.data(withJSONObject: value, options: [.sortedKeys]), as: UTF8.self)
        }
        let legacyRaw = try raw(legacy), multiRaw = try raw(multi)
        let foreignRaw = try raw(foreign), foreignTurnRaw = try raw(foreignTurn)
        let original = Data("[\n\(legacyRaw),\(foreignRaw),\(multiRaw),\(foreignTurnRaw)\n]\n".utf8)
        try original.write(to: file)
        try capture("input.json", original)
        let state = AppState(engine: try RustEngine())
        require(state.open(url: source), "protected synthetic region document opens")
        // This is deliberately called before load completes: it must never publish empty data.
        state.flushPendingWrites()
        await state.waitForRegionHistoryWrites()
        let afterLoad = try Data(contentsOf: file)
        require(afterLoad == original, "pending load never overwrites saved notes")
        require(state.currentRegionHistory.count == 2 && state.regionRefusalMessage != nil,
                "foreign entry and nested turn stay protected while known records remain readable")
        guard let legacyEntry = state.currentRegionHistory.first(where: { $0.turns.isEmpty }),
              let entry = state.currentRegionHistory.first(where: { $0.turns.count == 12 }) else {
            fail("FAIL: shared production decoder did not recover old and current records")
        }
        require(legacyEntry.allTurns.count == 1 && legacyEntry.allTurns == legacyEntry.allTurns,
                "old single-turn cache loads with stable fallback identity")
        state.flushPendingWrites(); await state.waitForRegionHistoryWrites()
        let afterNoop = try Data(contentsOf: file)
        require(afterNoop == original, "host identity migration and no-op persistence retain complete input bytes")
        guard let card = state.reopenRegionCard(from: entry) else { fail("FAIL: known saved region reopens") }
        require(card.allTurns == entry.turns && card.question == "Unsent draft", "real host restores all twelve turns and draft")
        card.knowledgeNote = "Edited synthetic note"
        state.flushPendingWrites(); await state.waitForRegionHistoryWrites()
        let saved = try Data(contentsOf: file)
        try capture("published.json", saved)
        let savedText = String(decoding: saved, as: UTF8.self)
        let migratedLegacyRaw = String(legacyRaw.dropLast()) + ",\"regionNumber\":\(legacyEntry.regionNumber!)}"
        require(savedText.contains(migratedLegacyRaw) && savedText.contains(foreignRaw) && savedText.contains(foreignTurnRaw),
                "editing one note changes legacy raw only by its owned number migration and preserves both foreign slots")
        let previous = try Data(contentsOf: directory.appendingPathComponent("region-conversations-v1.previous.json"))
        try capture("previous.json", previous)
        require(previous == original,
                "verified previous revision retains exact original bytes")
        let next = AppState(engine: try RustEngine())
        require(next.open(url: source), "saved protected history opens in a fresh host")
        await next.waitForRegionHistoryWrites()
        let edited = next.currentRegionHistory.first(where: { $0.id == entry.id })!
        require(edited.knowledgeNote == "Edited synthetic note" && edited.turns == entry.turns
                    && edited.captureSha256 == entry.captureSha256 && edited.attachment == entry.attachment,
                "fresh production reader preserves Date CGRect PNG UUID source pages and capture revision")
        let clearHost = AppState(engine: try RustEngine())
        require(clearHost.open(url: source), "clear rollback fixture opens")
        await clearHost.waitForRegionHistoryWrites()
        let cardEngine = try RustEngine()
        let cardDeleteHost = AppState(engine: cardEngine)
        require(cardDeleteHost.open(url: source), "open-card deletion fixture opens")
        await cardDeleteHost.waitForRegionHistoryWrites()
        let suite = "lyra-region-protection-\(UUID())"
        let defaults = UserDefaults(suiteName: suite)!
        defer { defaults.removePersistentDomain(forName: suite) }
        let settings = AISettingsStore(defaults: defaults, keyStore: InMemoryAPIKeyStore(key: "mock-key"))
        _ = settings.save(baseURL: "http://127.0.0.1:11434/v1", model: "mock-model", temperature: 0.2, maxTokens: 900, apiKey: nil)
        cardDeleteHost.regionAssistantFactory = { AIAssistantModel(settings: settings) }
        cardDeleteHost.regionChatServiceOverride = { RustAIChatService(engine: cardEngine, useMockProvider: true) }
        let deletingCard = cardDeleteHost.reopenRegionCard(from: edited)!
        deletingCard.question = "A deterministic mock follow-up"
        await deletingCard.send(context: cardDeleteHost.aiReaderContext!)
        require(deletingCard.askedQuestion == "A deterministic mock follow-up", "deterministic mock request starts before deletion")
        deletingCard.question = "Draft while generating"
        let external = saved + Data(" \n".utf8)
        try external.write(to: file)
        cardDeleteHost.deleteRegionHistoryEntry(id: deletingCard.id)
        card.knowledgeNote = "Must not overwrite external data"
        state.flushPendingWrites(); await state.waitForRegionHistoryWrites()
        print("NOTICE: failed publication diagnostic: \(state.regionRefusalMessage ?? "none")")
        let afterConflict = try Data(contentsOf: file)
        require(afterConflict == external && state.regionRefusalMessage != nil,
                "external rewrite blocks real host publication and remains visible")
        state.deleteRegionHistoryEntry(id: card.id)
        require(state.regionCards.contains(where: { $0.id == card.id }) && card.knowledgeNote == "Must not overwrite external data",
                "deleting an already protected open card keeps its readable unsaved draft")
        try capture("external-input.json", external)
        try capture("external-rejected.json", afterConflict)
        next.deleteRegionHistoryEntry(id: legacyEntry.id)
        await next.waitForRegionHistoryWrites()
        require(next.currentRegionHistory.contains(where: { $0.id == legacyEntry.id }),
                "failed delete restores the visible saved entry")
        clearHost.clearRegionHistory(); await clearHost.waitForRegionHistoryWrites()
        require(clearHost.currentRegionHistory.contains(where: { $0.id == legacyEntry.id }) && card.knowledgeNote == "Must not overwrite external data",
                "failed clear restores saved entries and preserves the unsaved open-card draft")
        try await eventually("failed deletion closes the native card without losing its captured draft") { cardDeleteHost.regionCards.isEmpty }
        await cardDeleteHost.waitForRegionHistoryWrites()
        require(cardDeleteHost.currentRegionHistory.contains(where: {
            $0.id == deletingCard.id && $0.draftQuestion == "Draft while generating" && $0.allTurns.count >= 12
        }) && cardDeleteHost.regionRefusalMessage != nil,
                "failed open-card deletion retains cancelled conversation and its unsent draft")
        func recoveryFiles() throws -> [URL] {
            try FileManager.default.contentsOfDirectory(at: directory, includingPropertiesForKeys: nil)
                .filter { $0.lastPathComponent.hasPrefix("region-conversations-v1.recovery-")
                    && $0.pathExtension == "json" && !$0.lastPathComponent.hasSuffix(".previous.json") }
        }
        func recoveryEntries(_ url: URL) throws -> [AIRegionHistoryEntry] {
            let revision = try LyraRegionHistory.validated(bytes: Data(contentsOf: url))
            return try revision.snapshot(documentKey: "recovery-readback").entries.map {
                try JSONDecoder().decode(AIRegionHistoryEntry.self, from: $0)
            }
        }
        let initialRecoveries = try recoveryFiles()
        guard let recoveryURL = try initialRecoveries.first(where: { url in
            try recoveryEntries(url).contains(where: { $0.id == card.id && $0.knowledgeNote == "Must not overwrite external data" })
        }) else { fail("FAIL: failed publication did not save a verified recovery draft") }
        let initialRecovery = try Data(contentsOf: recoveryURL)
        card.knowledgeNote = "Latest draft after protection"
        card.question = "Latest unsent question at termination"
        state.flushPendingWrites()
        // Exercise the actual synchronous termination drain before allowing main callbacks.
        state.finishPendingRegionHistoryWritesForTermination()
        let durableRecovery = try Data(contentsOf: recoveryURL)
        let durableEntries = try recoveryEntries(recoveryURL)
        require(durableEntries.contains(where: { $0.id == card.id && $0.knowledgeNote == "Latest draft after protection"
                    && $0.draftQuestion == "Latest unsent question at termination" }),
                "termination drain verifies the latest draft even after source publication was frozen")
        let recoveryPreviousURL = recoveryURL.deletingPathExtension().appendingPathExtension("previous.json")
        let recoveryPrevious = try Data(contentsOf: recoveryPreviousURL)
        require(recoveryPrevious == initialRecovery, "recovery updates retain their own exact verified previous revision")
        await state.waitForRegionHistoryWrites()
        let sourceAfterRecovery = try Data(contentsOf: file)
        require(sourceAfterRecovery == external, "durable recovery never replaces the source or external rewrite")
        try capture("recovery-initial.json", initialRecovery)
        try capture("recovery-termination.json", durableRecovery)
        try capture("recovery-previous.json", recoveryPrevious)
        // A recovery backup failure must preserve the verified copy and report that the new
        // draft is only in memory. It must never claim this newer draft can be recovered.
        try FileManager.default.removeItem(at: recoveryPreviousURL)
        try FileManager.default.createDirectory(at: recoveryPreviousURL, withIntermediateDirectories: false)
        card.knowledgeNote = "Recovery publication must fail"
        state.flushPendingWrites(); state.finishPendingRegionHistoryWritesForTermination()
        await state.waitForRegionHistoryWrites()
        let rejectedRecovery = try Data(contentsOf: recoveryURL)
        require(rejectedRecovery == durableRecovery && card.knowledgeNote == "Recovery publication must fail"
                    && state.regionRefusalMessage?.contains("latest recovery draft could not be saved") == true,
                "recovery failure is visible and keeps the previous verified copy plus the in-memory draft")
        try capture("recovery-failure-rejected.json", rejectedRecovery)
        try FileManager.default.removeItem(at: recoveryPreviousURL)
        try recoveryPrevious.write(to: recoveryPreviousURL)
        state.closeAllRegionCards(); await state.waitForRegionHistoryWrites()
        try saved.write(to: file)
        let backupURL = directory.appendingPathComponent("region-conversations-v1.previous.json")
        try FileManager.default.removeItem(at: backupURL)
        try FileManager.default.createDirectory(at: backupURL, withIntermediateDirectories: false)
        let backupHost = AppState(engine: try RustEngine())
        require(backupHost.open(url: source), "backup failure fixture opens")
        await backupHost.waitForRegionHistoryWrites()
        backupHost.deleteRegionHistoryEntry(id: legacyEntry.id)
        backupHost.deleteRegionHistoryEntry(id: entry.id)
        await backupHost.waitForRegionHistoryWrites()
        let afterBackupFailure = try Data(contentsOf: file)
        require(afterBackupFailure == saved && backupHost.currentRegionHistory.count == 2 && backupHost.regionRefusalMessage != nil,
                "queued deletions after backup failure restore both visible entries and preserve source bytes")
        try capture("backup-failure-rejected.json", afterBackupFailure)
        try FileManager.default.removeItem(at: backupURL)
        let queuedHost = AppState(engine: try RustEngine())
        require(queuedHost.open(url: source), "queued recovery fixture opens")
        await queuedHost.waitForRegionHistoryWrites()
        let queuedCard = queuedHost.reopenRegionCard(from: edited)!
        queuedCard.question = "Unpublished A before queued deletion"
        let queuedExternal = saved + Data("  \n".utf8)
        try queuedExternal.write(to: file)
        // Do not yield this actor until the real termination drain has finished all I/O.
        // Rollback callbacks cannot rescue a draft erased by a later queued recovery write.
        queuedHost.flushPendingWrites()
        queuedHost.deleteRegionHistoryEntry(id: queuedCard.id)
        queuedHost.deleteRegionHistoryEntry(id: legacyEntry.id)
        queuedHost.clearRegionHistory()
        queuedHost.flushPendingWrites()
        queuedHost.finishPendingRegionHistoryWritesForTermination()
        let queuedRecoveryFiles = try recoveryFiles()
        let queuedDrafts = try queuedRecoveryFiles.flatMap(recoveryEntries)
        require(queuedDrafts.contains(where: { $0.id == queuedCard.id && $0.draftQuestion == "Unpublished A before queued deletion" }),
                "multiple failed queued deletions and empty flush cannot erase an unpublished draft before termination callbacks")
        guard let queuedRecoveryURL = try queuedRecoveryFiles.first(where: { url in
            try recoveryEntries(url).contains(where: { $0.draftQuestion == "Unpublished A before queued deletion" })
        }) else { fail("FAIL: queued recovery evidence missing") }
        try capture("queued-deletion-recovery.json", Data(contentsOf: queuedRecoveryURL))
        await queuedHost.waitForRegionHistoryWrites()

        for kind in ["bad-uuid", "bad-base64", "wrong-image-size", "non-png", "truncated"] {
            var damaged = multi
            if kind == "bad-uuid" { damaged["id"] = "broken" }
            if kind == "bad-base64" || kind == "wrong-image-size" || kind == "non-png" {
                var attachment = damaged["attachment"] as! [String: Any]
                if kind == "bad-base64" { attachment["png"] = "%%%" }
                if kind == "wrong-image-size" { attachment["pixelWidth"] = 123 }
                if kind == "non-png" { attachment["png"] = Data("not PNG".utf8).base64EncodedString() }
                damaged["attachment"] = attachment
            }
            let bytes = Data((kind == "truncated" ? "[\(legacyRaw),{\"id\":" : "[\(legacyRaw),\(try raw(damaged))]").utf8)
            try bytes.write(to: file)
            try capture("\(kind)-input.json", bytes)
            let host = AppState(engine: try RustEngine())
            require(host.open(url: source), "\(kind) source document remains readable")
            await host.waitForRegionHistoryWrites()
            require(host.currentRegionHistory.count == 1 && host.regionRefusalMessage != nil,
                    "\(kind) retains valid sibling with visible protection")
            host.clearRegionHistory(); host.flushPendingWrites(); await host.waitForRegionHistoryWrites()
            let protectedBytes = try Data(contentsOf: file)
            try capture("\(kind)-rejected.json", protectedBytes)
            require(protectedBytes == bytes, "\(kind) cannot overwrite original through clear or flush")
        }
        try original.write(to: file)
        let recovered = AppState(engine: try RustEngine())
        require(recovered.open(url: source), "restored original reopens")
        await recovered.waitForRegionHistoryWrites()
        require(recovered.currentRegionHistory.count == 2, "restoring original recovers both known records")
        recovered.deleteRegionHistoryEntry(id: legacyEntry.id)
        recovered.deleteRegionHistoryEntry(id: entry.id)
        await recovered.waitForRegionHistoryWrites()
        let afterQueuedDeletes = try Data(contentsOf: file)
        let remaining = try LyraRegionHistory(bytes: afterQueuedDeletes).snapshot(documentKey: "synthetic-host")
        require(recovered.currentRegionHistory.isEmpty && remaining.entries.isEmpty && remaining.foreignCount == 2,
                "queued successful deletions advance one baseline and preserve both foreign slots")
        try capture("queued-deletions-published.json", afterQueuedDeletes)
        let recoveryCache = scratch.appendingPathComponent("recovery-readback-cache")
        DocumentEditCache.rootOverride = recoveryCache
        setenv("LYRA_READER_DOCUMENT_CACHE_DIR", recoveryCache.path, 1)
        let recoveredDirectory = DocumentEditCache.directory(for: source)
        try FileManager.default.createDirectory(at: recoveredDirectory, withIntermediateDirectories: true)
        try durableRecovery.write(to: recoveredDirectory.appendingPathComponent("region-conversations-v1.json"))
        let recoveryHost = AppState(engine: try RustEngine())
        require(recoveryHost.open(url: source), "verified recovery draft opens through a fresh isolated production host")
        await recoveryHost.waitForRegionHistoryWrites()
        require(recoveryHost.currentRegionHistory.contains(where: { $0.id == card.id
            && $0.knowledgeNote == "Latest draft after protection" && $0.draftQuestion == "Latest unsent question at termination" }),
                "fresh host reads the latest verified recovery without merging or replacing the original cache")
    }
}
