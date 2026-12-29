import AppKit
import Foundation
import LyraReaderBindings
import SwiftUI
@testable import LyraReaderKit

@MainActor
private final class ReadingTaskService: AIChatServicing {
    let base: RustAIChatService
    var starts = 0
    var startedPlans: [AiPlanRecord] = []
    var holdNext = false
    var latestHandle: ReadingTaskHandle?
    init(engine: RustEngine) { base = RustAIChatService(engine: engine, useMockProvider: true) }
    func prepare(_ request: AIMakePlanRequest) async throws -> AiPlanRecord { try await base.prepare(request) }
    func prepareReading(_ request: AIMakePlanRequest, options: AiReadingOptionsRecord) async throws -> AiPlanRecord {
        try await base.prepareReading(request, options: options)
    }
    func start(_ plan: AiPlanRecord, apiKey: String) throws -> any AIChatHandle {
        starts += 1
        startedPlans.append(plan)
        let handle = ReadingTaskHandle(plan: plan)
        handle.suspended = holdNext; holdNext = false; latestHandle = handle
        return handle
    }
}

@MainActor
private final class ReadingTaskHandle: AIChatHandle {
    private var events: [AIStreamEvent]
    private(set) var isFinished = false
    var suspended = false
    init(plan: AiPlanRecord) {
        events = []
        for part in plan.parts {
            events.append(.partStarted(index: Int(part.index), total: Int(part.total), label: part.label))
            if plan.action == .translateSelection {
                for (index, source) in plan.sources.enumerated() where part.userPrompt.contains("[Paragraph \(index);") {
                    events.append(.delta("<!--lyra:\(index)-->Translated synthetic paragraph [p.\(source.page)]\n\n"))
                }
            } else { events.append(.delta("# Synthetic knowledge\n\n## Overview\nA supported idea [p.1].\n\n## Key ideas\n- A reproducible result.")) }
        }
        events.append(.done)
    }
    func poll() -> [AIStreamEvent] {
        guard !suspended else { return [] }
        let result = events; events = []; isFinished = true; return result
    }
    func cancel() { events = []; isFinished = true }
}

private struct TranslationPanelCheckHost: View {
    @ObservedObject var state: AppState
    @ObservedObject var reading: AIReadingModel
    @ObservedObject var navigation: AIAssistantModel
    var body: some View {
        AIReadingSidebar(state: state, navigation: navigation, reading: reading, isActive: state.rightPanelVisible)
    }
}

extension ReaderChecks {
    @MainActor static func aiReadingWorkspaceChecks(root: URL) async throws {
        let scratch = FileManager.default.temporaryDirectory.appendingPathComponent("lyra-ai-workspace-\(UUID())")
        try FileManager.default.createDirectory(at: scratch, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: scratch) }
        // Other checks open byte-identical fixtures. Only copies in this test should offer an import.
        let previousCache = DocumentEditCache.rootOverride
        DocumentEditCache.rootOverride = scratch.appendingPathComponent("Documents")
        defer { DocumentEditCache.rootOverride = previousCache }
        let source = scratch.appendingPathComponent("synthetic.pdf")
        try FileManager.default.copyItem(at: root.appendingPathComponent("tests/fixtures/text-page.pdf"), to: source)
        let domain = "lyra-ai-workspace-\(UUID())"
        let defaults = UserDefaults(suiteName: domain)!
        defer { defaults.removePersistentDomain(forName: domain) }
        let settings = AISettingsStore(defaults: defaults, keyStore: InMemoryAPIKeyStore(key: "mock"))
        require(!settings.reviewBeforeSending && settings.prereadingPolicy == "ask", "reading workflow defaults to direct tasks and a prereading choice")
        settings.prereadingPolicy = "never"
        _ = settings.save(baseURL: "http://localhost:11434/v1", model: "mock", temperature: 0.2, maxTokens: 512, apiKey: nil)
        let engine = try RustEngine()
        let state = AppState(engine: engine)
        state.setViewportSize(CGSize(width: 700, height: 500))
        require(state.open(url: source), "the workspace fixture opens")
        let reading = AIReadingModel(settings: settings, audit: AIAuditTrail.shared)
        let service = ReadingTaskService(engine: engine)
        reading.serviceOverride = service
        await reading.bind(state)
        require(reading.store.error == nil, "the Rust workspace loads through native I/O")
        reading.run("summary", state: state)
        try await eventually("one summary action completes and persists", { reading.result("summary") != nil })
        try await eventually("completed Summary publishes its shared understanding before other AI tools resume", {
            state.documentKnowledge.phase == .ready
        })
        require(service.starts == 1, "one click sends the complete summary task without an inline preview")
        let summary = reading.result("summary")!
        require(summary.pages == [1] && summary.content.contains("supported idea"), "saved results retain actual source coverage")
        let sourceRects = try await engine.locateAIReadingSource(page: 0, text: summary.originals[0])
        require(!sourceRects.isEmpty, "saved source paragraphs resolve back to real PDF text geometry")
        reading.keep(summary); reading.keep(summary)
        require(reading.store.notes(query: "", recent: false).count == 1, "saving the same result twice keeps one note")
        var note = reading.store.notes(query: "", recent: false)[0]
        note.thoughts = "My independent annotation"
        note.content = "My corrected knowledge"
        reading.store.put(note); reading.keep(summary)
        require(reading.store.notes(query: "independent", recent: false).first?.content == "My corrected knowledge", "saving again preserves personal thoughts and hand edits")
        reading.run("translation", state: state)
        try await eventually("document translation completes as one user task", { reading.result("translation") != nil })
        let translated = reading.result("translation")!
        let blocks = try aiTranslationBlocks(originals: translated.originals, pages: translated.originalPages, response: translated.content)
        require(!blocks.isEmpty && blocks.allSatisfy { !$0.translation.isEmpty }, "all translated paragraphs retain their originals and page anchors")
        let sent = service.starts
        reading.showOriginal.toggle()
        require(service.starts == sent, "showing original text sends no request")
        let textPage = try await engine.textPage(0)
        func select(_ range: ClosedRange<Int>, capture: Bool = true) async throws {
            state.clearSelection()
            try await eventually("synthetic page has a canvas placement", { !state.canvasPageFrames.isEmpty })
            let placement = state.canvasPageFrames.first { $0.index == 0 }!
            func point(_ index: Int) -> CGPoint {
                let character = textPage.chars[index]
                return CGPoint(x: placement.leftPt + character.xPt + min(1, character.widthPt / 2),
                               y: placement.topPt + character.yPt + max(1, character.heightPt / 2))
            }
            try await eventually("the canvas accepts the selected source", {
                state.beginSelection(at: point(range.lowerBound))
                return state.selection != nil
            })
            state.extendSelection(to: point(range.upperBound))
            require(state.selectedPassageText?.isEmpty == false, "the selected passage is available through the real canvas")
            if capture { reading.changeTranslationSource(selection: true, state: state) }
        }
        try await select(0...15)
        reading.run("translation", state: state)
        try await eventually("the first selected translation is saved", { reading.result("translation") != nil })
        let firstSelection = reading.result("translation")!
        try await select(80...110)
        require(reading.result("translation") == nil, "a new selection starts a draft without deleting earlier results")
        reading.run("translation", state: state)
        try await eventually("the second selected translation is saved", { reading.result("translation") != nil })
        let secondSelection = reading.result("translation")!
        require(secondSelection.sourceId != firstSelection.sourceId && reading.store.taskHistory("translation").count == 3,
                "whole-document and distinct selected translations remain independently accessible")
        let beforeHistory = service.starts
        reading.openTranslation(firstSelection)
        require(reading.result("translation")?.id == firstSelection.id && reading.excerpt("translation") == firstSelection.excerpt,
                "opening history restores its result and its source snapshot together")
        require(service.starts == beforeHistory, "opening an earlier translation sends no request")
        reading.changeTranslationSource(selection: true, state: state)
        let currentPreview = reading.excerpt("translation")
        reading.translationLanguage = "German"
        reading.retranslate(firstSelection, state: state)
        try await eventually("retranslating a saved passage creates another retained result", {
            reading.result("translation").map { $0.id != firstSelection.id } ?? false
        })
        require(service.startedPlans.last?.sources.map(\.snippet) == firstSelection.originals,
                "retranslation uses the saved first selection even while the canvas still selects the second")
        require(reading.excerpt("translation") == currentPreview && reading.translationLanguage == "German"
                && reading.result("translation")?.language == firstSelection.language,
                "retranslating an inline result keeps its saved language without changing the next translation's preview")
        require(reading.store.taskHistory("translation").count == 4,
                "retranslation preserves every earlier run, including the previous result for this scope")
        let session = reading.sessionID
        reading.chat.restoreChat((0..<10).map { AIChatTurn(question: "Question \($0)", answer: "Answer \($0)", pageCount: 1, state: .finished) }, draft: "Unsent draft")
        reading.saveChat()
        reading.newSession(pageCount: 1)
        reading.openSession(session, pageCount: 1)
        require(reading.chat.chatTurns.count == 10 && reading.chat.chatQuestion == "Unsent draft", "new sessions retain complete earlier history and drafts")
        await reading.store.flush()
        let restored = AIReadingStore()
        await restored.load(document: source, identity: state.aiReaderContext!.documentKey)
        require(restored.records.filter { $0.kind == "message" }.count == 10, "a new native store restores all persisted chat messages")
        require(restored.notes(query: "independent", recent: true).count == 1, "native relaunch restores edited notes and searchable personal thoughts")
        require(restored.taskHistory("translation").count == 4 && restored.taskHistory("translation").contains { $0.id == firstSelection.id },
                "native disk restoration retains every translation and its original identity")
        require(restored.translationHistory(selection: false).map(\.id) == [translated.id]
                && restored.translationHistory(selection: true).count == 3
                && restored.translationHistory(selection: true).contains { $0.id == secondSelection.id },
                "disk restoration keeps whole-document and all selected-passage timelines separate")
        let relaunched = AIReadingModel(settings: settings, audit: AIAuditTrail.shared)
        relaunched.serviceOverride = service
        await relaunched.bind(state)
        require(relaunched.result("translation")?.id == reading.result("translation")?.id && relaunched.translationSelection,
                "a new presentation opens the latest saved selection translation without requiring a new selection")
        require(relaunched.result("summary")?.id == summary.id && relaunched.sessionID == session
                && relaunched.chat.chatTurns.map(\.question) == reading.chat.chatTurns.map(\.question)
                && relaunched.chat.chatQuestion == "Unsent draft", "launch restores the summary and the last populated conversation")
        relaunched.cancelPresentation()
        await relaunched.store.flush()
        try await translationPresentationChecks(state: state, reading: reading,
            select: { try await select($0, capture: false) }, service: service)
        try await captureReadingWorkspace(state: state, reading: reading)
        settings.reviewBeforeSending = true
        let beforeReview = service.starts
        reading.run("summary", state: state, force: true)
        try await eventually("optional review pauses before provider I/O", { reading.summary.phase == .preview })
        reading.cancelPresentation()
        try await Task.sleep(for: .milliseconds(150))
        require(service.starts == beforeReview, "cancelling a review closes its window without sending")
        settings.reviewBeforeSending = false
        let stale = AIAssistantModel(settings: settings)
        stale.attach(service: service, context: state.aiReaderContext)
        await stale.prepare(action: .summarizeDocument, context: state.aiReaderContext!,
            reading: AiReadingOptionsRecord(kind: "summary", detail: "Standard"))
        let beforeChange = service.starts
        _ = settings.save(baseURL: "http://localhost:1234/v1", model: "another-mock", temperature: 0.2, maxTokens: 512, apiKey: "mock-new")
        stale.send()
        require(stale.phase == .failed && service.starts == beforeChange,
                "changing provider settings cannot send an earlier reviewed plan with the new connection")
        try await readingHistoryIdentityChecks(source: source, settings: settings, service: service)
        print("PASS: reading workspace tasks, source maps, note deduplication, edits, full sessions and disk restoration")
    }

    @MainActor private static func readingHistoryIdentityChecks(source: URL, settings: AISettingsStore,
                                                               service: ReadingTaskService) async throws {
        let folder = source.deletingLastPathComponent().appendingPathComponent("other")
        try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        let copy = folder.appendingPathComponent(source.lastPathComponent)
        try FileManager.default.copyItem(at: source, to: copy)
        let alias = folder.appendingPathComponent("alias.pdf")
        try FileManager.default.createSymbolicLink(at: alias, withDestinationURL: source)
        require(DocumentEditCache.documentIdentity(for: alias) == DocumentEditCache.documentIdentity(for: source)
                && DocumentEditCache.documentIdentity(for: copy) != DocumentEditCache.documentIdentity(for: source),
                "symlinks share one identity and byte-identical copies have independent identities")
        let state = AppState(engine: try RustEngine())
        let reading = AIReadingModel(settings: settings, audit: .shared)
        reading.serviceOverride = service
        let starts = service.starts
        require(state.newTab(url: copy), "open an identical copy")
        await reading.bind(state)
        require(reading.store.importDate != nil && reading.store.records.isEmpty && reading.chat.chatTurns.isEmpty,
                "the copy asks before exposing any history")
        await reading.resolveHistoryImport(true, state: state)
        require(reading.store.error == nil && reading.store.importDate == nil && reading.result("summary") != nil
                && reading.result("translation") != nil && reading.chat.chatTurns.count == 10,
                "confirmed import restores all three histories without a request")
        reading.chat.chatQuestion = "Draft entered just before closing"
        state.closeTab(state.activeTabIndex!)
        let reopened = AIReadingStore()
        await reopened.load(document: copy, identity: "reopened")
        require(reopened.importDate == nil && reopened.records.contains { $0.question == "Draft entered just before closing" },
                "a fast tab close and reopen saves the draft before debounce")
        let original = AIReadingStore()
        await original.load(document: source, identity: "original")
        require(!original.records.contains { $0.question == "Draft entered just before closing" },
                "the imported copy never writes to the original")
        let moved = folder.appendingPathComponent("moved.pdf")
        try FileManager.default.moveItem(at: copy, to: moved)
        let independent = AIReadingStore()
        await independent.load(document: moved, identity: "moved")
        require(independent.importDate != nil && independent.records.isEmpty, "an external move prompts before import")
        let resolved = await independent.resolveHistoryImport(false)
        require(resolved, "independent start succeeds")
        await independent.load(document: moved, identity: "moved-again")
        require(independent.importDate == nil && independent.records.isEmpty, "a declined import stays independent on reopen")
        var changed = try Data(contentsOf: moved)
        changed.append(Data("\n% different bytes\n".utf8))
        try changed.write(to: copy, options: .atomic)
        await reopened.load(document: copy, identity: "replacement")
        require(reopened.importDate == nil && reopened.records.isEmpty, "replacement bytes do not inherit a same-name history")
        let carried = folder.appendingPathComponent("carried")
        try FileManager.default.createDirectory(at: carried, withIntermediateDirectories: true)
        let originalCache = DocumentEditCache.directory(for: source)
        try DocumentEditCache.copyForRename(from: originalCache, to: carried)
        let workspace = carried.appendingPathComponent(AIReadingStore.fileName)
        require(FileManager.default.fileExists(atPath: workspace.path), "in-app renaming carries the AI workspace")
        DocumentEditCache.carryDocumentState(from: originalCache, to: carried)
        require(FileManager.default.contentsEqual(atPath: workspace.path,
            andPath: originalCache.appendingPathComponent(AIReadingStore.fileName).path), "in-place saves carry all AI records")
        try await localLyraRecordChecks(source: source, moved: moved, settings: settings, service: service)
        require(service.starts == starts, "all history operations are local")
    }

    @MainActor private static func localLyraRecordChecks(source: URL, moved: URL, settings: AISettingsStore,
                                                         service: ReadingTaskService) async throws {
        let files = FileManager.default
        let cache = DocumentEditCache.directory(for: source)
        let missing = DocumentEditCache.directory(for: moved)
        let bytes = try Data(contentsOf: source)
        try files.moveItem(at: moved, to: moved.appendingPathExtension("away"))
        let state = AppState(engine: try RustEngine())
        let panel = AIReadingModel(settings: settings, audit: .shared)
        panel.serviceOverride = service
        require(state.newTab(url: source), "open the original for record management")
        await panel.bind(state)
        require(!panel.chat.chatTurns.isEmpty && !panel.store.notes(query: "", recent: false).isEmpty,
                "the open copy has saved conversations and reading notes")
        panel.chat.chatQuestion = "Pending draft"
        panel.saveChat()
        let recovery = "region-conversations-v1.recovery-\(UUID().uuidString)"
        let backups = ["region-conversations-v1.previous.json", recovery + ".json", recovery + ".previous.json",
                       "summaries.previous.json", "document-knowledge-v1.json", "translations.json"]
        for name in backups + ["unrelated.txt"] {
            try Data("synthetic".utf8).write(to: cache.appendingPathComponent(name))
        }
        let root = DocumentEditCache.root
        let link = root.appendingPathComponent(String(repeating: "f", count: 64))
        try files.createSymbolicLink(at: link, withDestinationURL: cache)
        let rows = try LocalLyraHistory.scan(root: root, recent: [:])
        guard let available = rows.first(where: { $0.id == cache.lastPathComponent }),
              let gone = rows.first(where: { $0.id == missing.lastPathComponent }) else {
            fail("FAIL: local records contain both present and moved PDFs")
        }
        require(available.source == .present && available.name == source.lastPathComponent &&
                gone.source == .missing && gone.name == moved.lastPathComponent &&
                !rows.contains { $0.id == link.lastPathComponent }, "settings resolve paths and ignore symlink directories")
        let route = AISettingsRoute.shared
        let before = route.selectedTab
        route.selectedTab = .localHistory
        defer { route.selectedTab = before }
        let host = NSHostingView(rootView: SettingsView(registry: ReaderWindowRegistry()))
        let window = NSWindow(contentRect: CGRect(x: 0, y: 0, width: 736, height: 480),
                              styleMask: [.titled], backing: .buffered, defer: false)
        window.contentView = host; window.setContentSize(NSSize(width: 736, height: 480)); window.orderFrontRegardless()
        defer { window.orderOut(nil); window.contentView = nil }
        try await Task.sleep(for: .milliseconds(300))
        try captureReadingInteraction(host, name: "local-records")
        try gone.delete(states: [state], assistants: [])
        require(!files.fileExists(atPath: missing.appendingPathComponent(AIReadingStore.fileName).path)
                && !panel.chat.chatTurns.isEmpty, "deleting a missing source leaves the open copy alone")
        try available.delete(states: [state], assistants: [])
        require(panel.store.records.isEmpty && panel.chat.chatTurns.isEmpty && panel.chat.chatQuestion.isEmpty,
                "deletion clears live notes, results, chat and drafts")
        state.closeTab(state.activeTabIndex!)
        try await Task.sleep(for: .milliseconds(500))
        await panel.store.flush()
        let remaining = try LocalLyraHistory.scan(root: root, recent: [:])
        let after = try Data(contentsOf: source)
        require(!remaining.contains { $0.id == available.id || $0.id == gone.id } &&
                remaining.contains { other in rows.contains { $0.id == other.id } } &&
                backups.allSatisfy { !files.fileExists(atPath: cache.appendingPathComponent($0).path) } &&
                files.fileExists(atPath: cache.appendingPathComponent("unrelated.txt").path) && bytes == after,
                "closing cannot recreate deleted records and preserves other copies, unrelated files and the PDF")
    }

    @MainActor private static func translationPresentationChecks(state: AppState, reading: AIReadingModel,
        select: (ClosedRange<Int>) async throws -> Void, service: ReadingTaskService) async throws {
        let previousSummaryScope = reading.summarySelection, previousDetail = reading.detail
        defer { reading.summarySelection = previousSummaryScope; reading.detail = previousDetail }
        func find(_ view: NSView) -> [AITranslationControlMarker] {
            (view as? AITranslationControlMarker).map { [$0] } ?? view.subviews.flatMap(find)
        }
        _ = NSApplication.shared
        let window = NSWindow(contentRect: CGRect(x: 0, y: 0, width: 414, height: 900), styleMask: [.titled], backing: .buffered, defer: false)
        defer { window.orderOut(nil); window.contentView = nil }
        let long = String(repeating: "A synthetic selected passage retains its opening and can expand to show the rest. ", count: 12)
        let excerpt = NSHostingView(rootView: ScrollView {
            AITranslationExcerpt(text: long, page: 1, onLocate: {}).padding(18)
        }.background(LyraReaderTheme.panelBg).foregroundStyle(LyraReaderTheme.textPrimary).preferredColorScheme(.light))
        window.contentView = excerpt; window.setContentSize(NSSize(width: 414, height: 900)); window.makeKeyAndOrderFront(nil)
        NSApplication.shared.activate(ignoringOtherApps: true)
        try await Task.sleep(for: .milliseconds(150))
        func click(_ id: String, in host: NSView) {
            host.layoutSubtreeIfNeeded()
            guard let marker = find(host).first(where: { $0.id == id }) else { fail("FAIL: missing native translation control \(id)") }
            let rect = marker.convert(marker.bounds, to: nil)
            for type in [NSEvent.EventType.leftMouseDown, .leftMouseUp] {
                window.sendEvent(NSEvent.mouseEvent(with: type, location: CGPoint(x: rect.midX, y: rect.midY),
                    modifierFlags: [], timestamp: ProcessInfo.processInfo.systemUptime, windowNumber: window.windowNumber,
                    context: nil, eventNumber: 1, clickCount: 1, pressure: type == .leftMouseUp ? 0 : 1)!)
            }
        }
        try await eventually("long selected passages expose More", {
            excerpt.layoutSubtreeIfNeeded(); return find(excerpt).contains { $0.id == "excerpt-more" }
        })
        let collapsed = find(excerpt).first { $0.id == "excerpt-card" }!.bounds.height
        try captureReadingInteraction(excerpt, name: "translation-excerpt-collapsed")
        click("excerpt-more", in: excerpt)
        try await eventually("More expands the actual source text", {
            excerpt.layoutSubtreeIfNeeded()
            return find(excerpt).first { $0.id == "excerpt-card" }!.bounds.height > collapsed + 100
        })
        try captureReadingInteraction(excerpt, name: "translation-excerpt-expanded")
        // The expanded card's "Less" action is a native overlay placed from measured line
        // geometry; the height above can grow a layout pass before that overlay exists. Wait for
        // the real control instead of clicking a view that has not been placed yet.
        try await eventually("the expanded excerpt exposes its Less control", {
            excerpt.layoutSubtreeIfNeeded()
            return find(excerpt).contains { $0.id == "excerpt-more" }
        })
        click("excerpt-more", in: excerpt)
        try await eventually("Less restores the compact source card", {
            excerpt.layoutSubtreeIfNeeded()
            return abs(find(excerpt).first { $0.id == "excerpt-card" }!.bounds.height - collapsed) < 2
        })
        let navigation = AIAssistantModel(settings: reading.settings); navigation.selectedTab = .translation
        state.aiToolsVisible = false; state.rightPanelVisible = false
        let host = NSHostingView(rootView: TranslationPanelCheckHost(state: state, reading: reading, navigation: navigation)
            .preferredColorScheme(.light))
        window.contentView = host
        func renderedSummaryExcerpt() -> NSTextView? {
            host.layoutSubtreeIfNeeded()
            guard let card = find(host).first(where: { $0.id == "excerpt-card" }) else { return nil }
            let area = host.convert(card.bounds, from: card)
            func textViews(_ view: NSView) -> [NSTextView] {
                (view as? NSTextView).map { [$0] } ?? view.subviews.flatMap(textViews)
            }
            return textViews(host).first { text in
                let rect = host.convert(text.bounds, from: text)
                return !text.isHiddenOrHasHiddenAncestor && area.contains(rect.origin)
            }
        }
        let count = service.starts
        reading.showOriginal = false
        try await eventually("saved translations appear directly in the result feed", {
            host.layoutSubtreeIfNeeded()
            let ids = Set(reading.store.taskHistory("translation").map(\.id))
            return find(host).filter { ids.contains($0.id) }.count >= 2
        })
        require(!find(host).contains { $0.id == "history" }, "translation results need no separate history screen")
        click("show-original", in: host)
        try await eventually("the Lyra checkbox toggles original paragraphs", { reading.showOriginal })
        try captureReadingInteraction(host, name: "translation-inline-history")
        click("language", in: host)
        try await eventually("the destination picker opens the shared Lyra menu panel", {
            NSApplication.shared.windows.contains { $0.isVisible && $0.accessibilityLabel() == "Toolbar commands" }
        })
        let menu = NSApplication.shared.windows.first { $0.isVisible && $0.accessibilityLabel() == "Toolbar commands" }!
        let languageAnchor = find(host).first { $0.id == "language" }!
        try captureReadingInteraction(host, name: "translation-menu-open-host")
        try await eventuallyExplaining("the language menu aligns right even when space remains on the right", {
            "menu \(menu.frame), button \(window.convertToScreen(languageAnchor.convert(languageAnchor.bounds, to: nil)))"
        }, {
            host.layoutSubtreeIfNeeded()
            return abs(menu.frame.maxX - window.convertToScreen(languageAnchor.convert(languageAnchor.bounds, to: nil)).maxX) <= 1
        })
        try await Task.sleep(for: .milliseconds(150))
        if let content = menu.contentView { try captureReadingInteraction(content, name: "translation-language-menu") }
        for _ in 0..<3 {
            menu.sendEvent(NSEvent.keyEvent(with: .keyDown, location: .zero, modifierFlags: [],
                timestamp: ProcessInfo.processInfo.systemUptime, windowNumber: menu.windowNumber, context: nil,
                characters: "\u{F701}", charactersIgnoringModifiers: "\u{F701}", isARepeat: false, keyCode: 125)!)
            try await Task.sleep(for: .milliseconds(60))
        }
        menu.sendEvent(NSEvent.keyEvent(with: .keyDown, location: .zero, modifierFlags: [],
            timestamp: ProcessInfo.processInfo.systemUptime, windowNumber: menu.windowNumber, context: nil,
            characters: "\r", charactersIgnoringModifiers: "\r", isARepeat: false, keyCode: 36)!)
        try await eventually("Lyra menu keyboard navigation selects Japanese", { reading.translationLanguage == "Japanese" })
        require(AITranslationLanguage.display(reading.translationLanguage).code == "JP", "the destination field uses its short code")
        require(service.starts == count, "expansion, checkbox and language selection never call a provider")

        let inactiveExcerpt = reading.excerpt("translation")
        try await select(130...155)
        try await Task.sleep(for: .milliseconds(180))
        require(reading.excerpt("translation") == inactiveExcerpt, "a closed translation tool ignores reading selections")
        state.toggleRightPanel()
        try await eventually("opening the translation tool captures the current selection", {
            reading.excerpt("translation") == state.selectedPassageText
        })
        try await select(160...190)
        try await eventually("the active translation preview follows a new selection automatically", {
            reading.excerpt("translation") == state.selectedPassageText
        })
        require(service.starts == count, "automatic selection capture sends no AI request")
        click("segment-Whole document", in: host)
        try await eventually("the shared source picker switches Translate to the whole document", { !reading.translationSelection })
        try await eventually("the document feed hides every selected-passage result", {
            host.layoutSubtreeIfNeeded()
            let ids = Set(find(host).map(\.id))
            return reading.store.translationHistory(selection: false).allSatisfy { ids.contains($0.id) }
                && reading.store.translationHistory(selection: true).allSatisfy { !ids.contains($0.id) }
        })
        click("segment-Selection", in: host)
        try await eventually("the shared source picker returns to the selected passage", { reading.translationSelection })
        try await eventually("the selection feed restores earlier passages without document results", {
            host.layoutSubtreeIfNeeded()
            let ids = Set(find(host).map(\.id))
            return reading.store.translationHistory(selection: true).contains { ids.contains($0.id) }
                && reading.store.translationHistory(selection: false).allSatisfy { !ids.contains($0.id) }
        })
        require(service.starts == count, "switching translation timelines sends no AI requests")
        let captured = reading.excerpt("translation")
        let before = reading.store.taskHistory("translation").count
        service.holdNext = true
        click("generate", in: host)
        try await eventually("Translate explicitly starts one frozen task", { service.starts == count + 1 && reading.translation.isSending })
        let originals = service.startedPlans.last!.sources.map(\.snippet)
        try await select(210...235)
        try await eventually("a new preview can update while an older selection is translating", {
            reading.excerpt("translation") == state.selectedPassageText && reading.excerpt("translation") != captured
        })
        service.latestHandle?.suspended = false
        try await eventually("the frozen task finishes as another inline result", { reading.store.taskHistory("translation").count == before + 1 })
        require(reading.store.taskHistory("translation").first?.originals == originals,
                "changing the preview cannot replace the in-flight task's source")
        require(service.starts == count + 1, "selection changes during translation do not enqueue another request")
        let preview = reading.excerpt("translation")
        navigation.selectedTab = .summary
        reading.notice = nil
        try await Task.sleep(for: .milliseconds(100))
        try await eventually("Summary exposes the same Lyra source picker", {
            host.layoutSubtreeIfNeeded(); return find(host).contains { $0.id == "segment-Selection" }
        })
        click("segment-Selection", in: host)
        try await eventually("Summary's selection preview captures the current canvas", {
            reading.summarySelection && reading.excerpt("summary") == state.selectedPassageText
        })
        try await select(245...270)
        try await eventually("the active Summary preview follows a new selection without a button", {
            reading.excerpt("summary") == state.selectedPassageText
        })
        try await eventuallyExplaining("Summary renders the newly selected source after debounce", {
            "rendered \(String(describing: renderedSummaryExcerpt()?.string)), captured \(reading.excerpt("summary"))"
        }, { renderedSummaryExcerpt()?.string == state.selectedPassageText })
        let sourceFont = renderedSummaryExcerpt()?.attributedString().attribute(.font, at: 0, effectiveRange: nil) as? NSFont
        require(sourceFont?.pointSize == 13, "Summary uses the same 13-point native selection typography as Translate")
        try captureReadingInteraction(host, name: "summary-selection-card")
        require(reading.excerpt("translation") == preview && service.starts == count + 1,
                "Summary preview updates neither translation sources nor provider usage")
        func chevronInset(_ detail: String) -> CGFloat? {
            host.layoutSubtreeIfNeeded()
            guard let arrow = find(host).first(where: { $0.id == "summary-detail-chevron-\(detail)" }),
                  let field = find(host).first(where: { $0.id == "summary-detail" }) else { return nil }
            return host.convert(field.bounds, from: field).maxX - host.convert(arrow.bounds, from: arrow).midX
        }
        try await eventually("the detail field exposes its chevron", { chevronInset(reading.detail) != nil })
        guard let initialChevronInset = chevronInset(reading.detail) else { fail("FAIL: missing initial detail chevron") }
        for (detail, moves) in [("Brief", 0), ("Detailed", 2), ("Standard", 1)] {
            click("summary-detail", in: host)
            try await eventually("Summary detail opens the shared Lyra menu", {
                NSApplication.shared.windows.contains { $0.isVisible && $0.accessibilityLabel() == "Toolbar commands" }
            })
            let detailMenu = NSApplication.shared.windows.first { $0.isVisible && $0.accessibilityLabel() == "Toolbar commands" }!
            let detailAnchor = find(host).first { $0.id == "summary-detail" }!
            let detailBounds = window.convertToScreen(detailAnchor.convert(detailAnchor.bounds, to: nil))
            require(abs(detailMenu.frame.maxX - detailBounds.maxX) <= 1,
                    "the detail menu aligns its right edge with its trigger (menu \(detailMenu.frame), button \(detailBounds))")
            try await Task.sleep(for: .milliseconds(120))
            if let content = detailMenu.contentView {
                try captureReadingInteraction(content, name: "summary-detail-menu-\(detail.lowercased())")
            }
            for _ in 0..<moves {
                detailMenu.sendEvent(NSEvent.keyEvent(with: .keyDown, location: .zero, modifierFlags: [],
                    timestamp: ProcessInfo.processInfo.systemUptime, windowNumber: detailMenu.windowNumber, context: nil,
                    characters: "\u{F701}", charactersIgnoringModifiers: "\u{F701}", isARepeat: false, keyCode: 125)!)
            }
            detailMenu.sendEvent(NSEvent.keyEvent(with: .keyDown, location: .zero, modifierFlags: [],
                timestamp: ProcessInfo.processInfo.systemUptime, windowNumber: detailMenu.windowNumber, context: nil,
                characters: "\r", charactersIgnoringModifiers: "\r", isARepeat: false, keyCode: 36)!)
            try await eventually("the Lyra detail menu selects \(detail) using the keyboard", { reading.detail == detail })
            // A synthetic click bypasses WindowServer activation. Restore the host
            // after the nonactivating panel closes before injecting another click.
            try await eventually("the detail menu closes after selection", { !detailMenu.isVisible })
            window.makeKey()
            window.displayIfNeeded()
            try await eventually("the detail field renders \(detail)", { chevronInset(detail) != nil })
            require(chevronInset(detail).map { abs($0 - initialChevronInset) <= 1 } == true,
                    "the detail chevron stays fixed when switching to \(detail)")
        }
        require(service.starts == count + 1, "changing Summary detail never starts an AI task")
        let visible = window.screen!.visibleFrame
        let point = CGPoint(x: visible.midX, y: visible.midY)
        let contextMenu = NSMenu(title: "Synthetic context")
        contextMenu.addItem(NSMenuItem(title: "Synthetic command", action: nil, keyEquivalent: ""))
        LyraReaderMenuPresenter.shared.show(menu: contextMenu, at: point, in: window, owner: host)
        let contextPanel = NSApplication.shared.windows.first { $0.isVisible && $0.accessibilityLabel() == "Document commands" }!
        require(abs(contextPanel.frame.minX - point.x) <= 1, "document context menus retain their pointer origin")
        LyraReaderMenuPresenter.shared.dismiss(owner: host)
        LyraReaderMenuPresenter.shared.show(items: [LyraReaderMenuItem("Synthetic command", icon: "doc", action: {})],
            below: CGRect(x: visible.minX + 10, y: visible.midY, width: 24, height: 24), in: window, owner: host, dismiss: {})
        let edgePanel = NSApplication.shared.windows.first { $0.isVisible && $0.accessibilityLabel() == "Toolbar commands" }!
        require(abs(edgePanel.frame.minX - visible.minX - 5) <= 1 && visible.contains(edgePanel.frame),
                "right-aligned dropdowns remain on screen beside a left-edge button")
        LyraReaderMenuPresenter.shared.dismiss(owner: host)
        state.clearSelection()
        try await eventually("clearing the canvas removes Summary's stale source", {
            reading.excerpt("summary").isEmpty && reading.selectionPage("summary") == nil
        })
        try await eventually("Summary renders its empty-selection prompt", {
            renderedSummaryExcerpt()?.string == aiReadingLabel("Select a passage in the document.")
        })
        try await select(270...290)
        try await eventually("Summary accepts a new source after clearing", { reading.excerpt("summary") == state.selectedPassageText })
        try await select(280...305)
        let expectedSummarySource = state.selectedPassageText!
        let summaryCount = reading.store.taskHistory("summary").count
        service.holdNext = true
        reading.run("summary", state: state)
        try await eventually("Generate starts exactly one Summary from the latest canvas", {
            service.starts == count + 2 && reading.summary.isSending
        })
        let summaryOriginals = service.startedPlans.last!.sources.map(\.snippet)
        require(summaryOriginals == [expectedSummarySource], "Summary Generate captures the latest source even before debounce finishes")
        try await select(245...270)
        try await eventually("a new Summary preview can update during an earlier task", { reading.excerpt("summary") == state.selectedPassageText })
        service.latestHandle?.suspended = false
        try await eventually("the frozen Summary finishes without losing its captured source", { reading.store.taskHistory("summary").count == summaryCount + 1 })
        require(reading.store.taskHistory("summary").first?.originals == summaryOriginals,
                "changing Summary's preview cannot replace an in-flight task's source")
        let summaryPreview = reading.excerpt("summary")
        click("segment-Whole document", in: host)
        try await eventually("Summary's shared picker returns to whole document", { !reading.summarySelection })
        try await select(280...305)
        try await Task.sleep(for: .milliseconds(180))
        require(reading.excerpt("summary") == summaryPreview, "whole-document Summary does not track selection changes")
        click("segment-Selection", in: host)
        try await eventually("returning to Summary Selection refreshes its source", { reading.excerpt("summary") == state.selectedPassageText })
        state.aiToolsVisible = false
        let closedSummary = reading.excerpt("summary")
        try await select(245...270)
        try await Task.sleep(for: .milliseconds(180))
        require(reading.excerpt("summary") == closedSummary, "closing the Lyra row stops Summary selection tracking")
        state.toggleRightPanel()
        try await eventually("reopening Summary refreshes the current selection", { reading.excerpt("summary") == state.selectedPassageText })
        let summaryFrozen = reading.excerpt("summary")
        navigation.selectedTab = .chat
        try await select(280...305)
        try await Task.sleep(for: .milliseconds(180))
        require(reading.excerpt("translation") == preview && reading.excerpt("summary") == summaryFrozen,
                "Chat does not keep updating Summary or translation selections")
        navigation.selectedTab = .regions; reading.selectedNoteID = nil
        try await eventually("reading notes expose the same Lyra sorting picker", {
            host.layoutSubtreeIfNeeded(); return find(host).contains { $0.id == "segment-Recent" }
        })
        click("segment-Recent", in: host)
        try await Task.sleep(for: .milliseconds(70))
        try captureReadingInteraction(host, name: "notes-sort-sliding")
        try await Task.sleep(for: .milliseconds(150))
        try captureReadingInteraction(host, name: "notes-sort-recent")
        require(service.starts == count + 2, "source and note-order controls never request AI")
        navigation.selectedTab = .translation
        try await eventually("returning to Translate refreshes the preview without sending", { reading.excerpt("translation") == state.selectedPassageText })
        state.aiToolsVisible = false
        let closed = reading.excerpt("translation")
        try await select(310...335)
        try await Task.sleep(for: .milliseconds(180))
        require(!state.rightPanelVisible && reading.excerpt("translation") == closed,
                "closing the Lyra row stops automatic translation selection tracking")
        func textViews(_ view: NSView) -> [NSTextView] {
            (view as? NSTextView).map { [$0] } ?? view.subviews.flatMap(textViews)
        }
        for (name, content) in [
            ("aligned", "<!--lyra:0-->Supported [p.1].\n<!--lyra:1-->Unsupported [p.2]."),
            ("unaligned", "Supported [p.1]. Unsupported [p.2].")
        ] {
            let sourceCheck = NSHostingView(rootView: ScrollView {
                VStack(alignment: .leading) {
                    AITranslationBlocks(originals: ["First source", "Unsent source"], pages: [1, 2], content: content,
                        showOriginal: false, verifiedPages: [1], pageCount: 2, onLocate: { _, _ in }, onJump: { _ in })
                }.padding(18)
            }.environment(\.readingStableTextLayout, true))
            window.contentView = sourceCheck
            try await eventually("\(name) translation renders its citation fixture", {
                sourceCheck.layoutSubtreeIfNeeded()
                return textViews(sourceCheck).contains { $0.string.contains("Unsupported") }
            })
            var links = Set<String>()
            for view in textViews(sourceCheck) {
                guard let storage = view.textStorage else { continue }
                storage.enumerateAttribute(.link, in: NSRange(location: 0, length: storage.length)) { value, _, _ in
                    if let url = value as? URL { links.insert(url.absoluteString) }
                }
            }
            require(links.contains("lyra-reader-page://1") && !links.contains("lyra-reader-page://2"),
                    "\(name) translation links only actual sent pages, not the complete planned source map")
            let rendered = textViews(sourceCheck).first { $0.string.contains("Supported") }!.attributedString()
            let font = rendered.attribute(.font, at: 0, effectiveRange: nil) as? NSFont
            let paragraph = rendered.attribute(.paragraphStyle, at: 0, effectiveRange: nil) as? NSParagraphStyle
            require(font?.pointSize == 14 && paragraph?.lineSpacing == 5,
                    "translated paragraphs use the larger reading font and relaxed line spacing")
        }
    }

    @MainActor private static func captureReadingWorkspace(state: AppState, reading: AIReadingModel) async throws {
        let directory = ProcessInfo.processInfo.environment["LYRA_AI_EVIDENCE"]
        if let directory { try FileManager.default.createDirectory(atPath: directory, withIntermediateDirectories: true) }
        let originals = ["The synthetic experiment measures repeatability across several independent trials. We report the complete procedure, compare the measurements, and discuss the remaining limitations.",
                         "The second synthetic paragraph describes a control condition and the evidence needed to interpret the result."]
        var translated = AiReadingRecord.make(kind: "translation", title: "Selected passage",
            content: "<!--lyra:0-->合成实验通过多次独立试验衡量可重复性。我们报告完整流程、比较测量结果，并讨论仍然存在的局限。\n\n<!--lyra:1-->第二段合成文本描述对照条件，以及解释结果所需的证据。",
            sourceID: "selection:1:0:15", pages: [1], excerpt: originals.joined(separator: "\n\n"), language: "Simplified Chinese")
        translated.originals = originals; translated.originalPages = [1, 1]
        reading.store.put(translated); reading.openTranslation(translated); reading.showOriginal = true
        let navigation = AIAssistantModel(settings: reading.settings)
        for dark in [false, true] {
            let host = NSHostingView(rootView: AIReadingSidebar(state: state, navigation: navigation, reading: reading, isActive: false)
                .preferredColorScheme(dark ? .dark : .light))
            let window = NSWindow(contentRect: CGRect(x: 0, y: 0, width: 414, height: 900), styleMask: [.titled], backing: .buffered, defer: false)
            window.contentView = host; window.setContentSize(NSSize(width: 414, height: 900)); window.orderFrontRegardless()
            for (name, tab) in [("summary", AIAssistantTab.summary), ("translation", .translation), ("chat", .chat), ("notes", .regions), ("note-detail", .regions)] {
                navigation.selectedTab = tab
                reading.selectedNoteID = name == "note-detail" ? reading.store.notes(query: "", recent: false).first?.id : nil
                try await Task.sleep(for: .milliseconds(150))
                host.layoutSubtreeIfNeeded()
                if name == "translation" {
                    func markers(_ view: NSView) -> [AITranslationControlMarker] {
                        (view as? AITranslationControlMarker).map { [$0] } ?? view.subviews.flatMap(markers)
                    }
                    let views = markers(host)
                    guard let entry = views.first(where: { $0.id == translated.id }),
                          let original = views.first(where: { $0.id == "original-preview-\(translated.id)-0" }) else {
                        fail("FAIL: the saved translation exposes its entry and original source")
                    }
                    let entryRect = host.convert(entry.bounds, from: entry)
                    let sourceRect = host.convert(original.bounds, from: original)
                    require(sourceRect.minY - entryRect.minY <= 13,
                            "saved translation entries start with their source rather than repeated type/language/time metadata")
                }
                if let prefix = ["summary": "A supported idea", "translation": "合成实验", "chat": "Answer", "note-detail": "My corrected knowledge"][name] {
                    try await eventually("\(name) renders its semantic-ink fixture in \(dark ? "dark" : "light") mode", {
                        host.layoutSubtreeIfNeeded()
                        return markdownTextViews(host).contains { $0.string.hasPrefix(prefix) }
                    })
                    let output = markdownTextViews(host).first { $0.string.hasPrefix(prefix) }!
                    let color = output.attributedString().attribute(.foregroundColor, at: 0, effectiveRange: nil) as? NSColor
                    var rgb: [CGFloat] = []
                    output.effectiveAppearance.performAsCurrentDrawingAppearance {
                        if let resolved = color?.usingColorSpace(.sRGB) { rgb = [resolved.redComponent, resolved.greenComponent, resolved.blueComponent] }
                    }
                    let expected = (dark ? [241, 236, 227] : [48, 43, 37]).map { CGFloat($0) / 255 }
                    require(rgb.count == 3 && zip(rgb, expected).allSatisfy { abs($0 - $1) < 0.005 },
                            "\(name) output uses Lyra primary ink in \(dark ? "dark" : "light") mode")
                }
                if let directory, let bitmap = host.bitmapImageRepForCachingDisplay(in: host.bounds) {
                    host.cacheDisplay(in: host.bounds, to: bitmap)
                    try bitmap.representation(using: .png, properties: [:])?.write(to: URL(fileURLWithPath: directory)
                        .appendingPathComponent("reading-\(name)-414-\(dark ? "dark" : "light").png"))
                }
            }
            navigation.selectedTab = .translation
            window.setContentSize(NSSize(width: 320, height: 900))
            try await Task.sleep(for: .milliseconds(150))
            try captureReadingInteraction(host, name: "translation-320-\(dark ? "dark" : "light")")
            window.orderOut(nil); window.contentView = nil
        }
        try mathInkIsolationChecks()
    }

    @MainActor private static func markdownTextViews(_ view: NSView) -> [NSTextView] {
        (view as? NSTextView).map { [$0] } ?? view.subviews.flatMap(markdownTextViews)
    }

    @MainActor private static func mathInkIsolationChecks() throws {
        let expression = "\\frac{x}{2}"
        guard case .success(let original) = ReaderMathRenderer.render(expression, fontSize: 18),
              case .success(let themed) = ReaderMathRenderer.render(expression, fontSize: 18,
                  ink: NSColor(srgbRed: 48 / 255, green: 43 / 255, blue: 37 / 255, alpha: 1)),
              case .success(let repeated) = ReaderMathRenderer.render(expression, fontSize: 18),
              let originalData = original.image.tiffRepresentation,
              let themedData = themed.image.tiffRepresentation,
              let repeatedData = repeated.image.tiffRepresentation,
              let bitmap = themed.image.cgImage(forProposedRect: nil, context: nil, hints: nil),
              bitmap.width < 512, bitmap.height < 512,
              let space = CGColorSpace(name: CGColorSpace.sRGB),
              let context = CGContext(data: nil, width: bitmap.width, height: bitmap.height,
                  bitsPerComponent: 8, bytesPerRow: 0, space: space,
                  bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue) else { fail("FAIL: mathematics ink fixtures render") }
        require(originalData == repeatedData && originalData != themedData,
                "themed mathematics cannot contaminate the default renderer cache used by Interleaf")
        context.draw(bitmap, in: CGRect(x: 0, y: 0, width: bitmap.width, height: bitmap.height))
        guard let data = context.data else { fail("FAIL: mathematics pixels are readable") }
        let bytes = data.assumingMemoryBound(to: UInt8.self)
        var samples = 0, matches = true
        for y in 0..<bitmap.height {
            for x in 0..<bitmap.width {
                let offset = y * context.bytesPerRow + x * 4
                if bytes[offset + 3] > 250 {
                    samples += 1
                    matches = matches && zip([48, 43, 37], 0..<3).allSatisfy {
                        abs(Int(bytes[offset + $1]) - $0) <= 1
                    }
                }
            }
        }
        require(samples > 0 && matches, "AI mathematics glyphs and rules use the same warm primary ink as text")
        guard case .failure = ReaderMathRenderer.render(String(repeating: "x", count: 1200), fontSize: 18,
            ink: NSColor(srgbRed: 48 / 255, green: 43 / 255, blue: 37 / 255, alpha: 1)) else {
            fail("FAIL: oversized mathematics is refused before bitmap allocation")
        }
        print("PASS: oversized mathematics is refused before bitmap allocation")
    }
}
