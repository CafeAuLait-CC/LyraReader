import AppKit
import LyraReaderBindings
import SwiftUI

struct AIReadingSidebar: View {
    @ObservedObject var state: AppState
    @ObservedObject var navigation: AIAssistantModel
    @ObservedObject var reading: AIReadingModel
    @ObservedObject private var knowledge: AIDocumentKnowledge
    @State private var overlayVisible = false
    @State private var chatPinned = true
    @State private var summaryPinned = false
    @State private var selectedTaskID: String?
    @State private var search = ""
    @State private var recent = false
    @State private var editing = false
    @State private var noteTitle = ""
    @State private var noteContent = ""
    @State private var noteThoughts = ""
    @State private var summaryTrailingGutter = AIReadingScrollMetrics.initialAdditionalInset
    @State private var notesTrailingGutter = AIReadingScrollMetrics.initialAdditionalInset
    @State private var noteDetailTrailingGutter = AIReadingScrollMetrics.initialAdditionalInset
    let isActive: Bool
    /// Whether the header draws the assistant's own close button. The full-height split pane puts
    /// its close control in the pane's workspace bar, so a second X in the same column would be a
    /// duplicate control (and a duplicate VoiceOver stop).
    let showsCloseButton: Bool
    /// True when the assistant is hosted as a reading surface that is active without
    /// `AppState.aiToolsVisible` (the split pane). The Lyra row and the drawer keep their existing
    /// gating; this only lets the full-height pane do the same work when the row is closed.
    let hostedActive: Bool

    init(state: AppState, navigation: AIAssistantModel, reading: AIReadingModel, isActive: Bool,
         showsCloseButton: Bool = true, hostedActive: Bool = false) {
        self.state = state; self.navigation = navigation; self.reading = reading; self.isActive = isActive
        self.showsCloseButton = showsCloseButton
        self.hostedActive = hostedActive
        _knowledge = ObservedObject(wrappedValue: state.documentKnowledge)
    }
    var body: some View {
        VStack(spacing: 0) {
            if !hostedActive {
                header
                Divider().overlay(LyraReaderTheme.separator)
            }
            if state.document == nil { ContentUnavailableView(aiReadingLabel("Open a document"), systemImage: "doc") }
            else if reading.store.isLoading { ProgressView().frame(maxWidth: .infinity, maxHeight: .infinity) }
            else if let date = reading.store.importDate { historyOffer(date) }
            else {
                if knowledge.isBlocking { readiness }
                if let error = reading.store.error { Text(error).font(.caption).foregroundStyle(LyraReaderTheme.errorFg).padding(12) }
                Group {
                    switch navigation.selectedTab {
                    case .regions: notes
                    case .translation:
                        AITranslationView(state: state, reading: reading,
                            isActive: isActive && (state.aiToolsVisible || hostedActive))
                            .background(AIReadingSidebarMarker())
                    case .chat, .summary: workspace
                    }
                    if let notice = reading.notice {
                        HStack { Image(systemName: "info.circle"); Text(aiReadingLabel(notice)); Spacer(); Button { reading.notice = nil } label: { Image(systemName: "xmark") } }
                            .font(.caption).padding(10).background(LyraReaderTheme.noteBg)
                            .task(id: notice) {
                                do { try await Task.sleep(for: .seconds(4)); reading.notice = nil } catch { }
                            }
                    }
                }
                .background(AIReadingWorkspaceMarker(tab: navigation.selectedTab))
            }
        }
        .environment(\.readingStableTextLayout, true)
        .environment(\.readingThemedLinks, true)
        .environment(\.readerMarkdownTypography, .assistant)
        .background(LyraReaderTheme.panelBg)
        .foregroundStyle(LyraReaderTheme.textPrimary)
        .buttonStyle(.borderless)
        .textFieldStyle(ReaderPanelFieldStyle())
        .task(id: "\(isActive)-\(state.document?.id.uuidString ?? "none")-\(state.document?.url?.path ?? "none")") {
            if state.document == nil { reading.cancelPresentation(); return }
            guard isActive else { return }
            await reading.bind(state)
        }
        .onReceive(NotificationCenter.default.publisher(for: .lyraReadingNoteChanged)) { notification in
            guard let owner = notification.object as? AppState, owner === state else { return }
            reading.importInterleaf(state)
            reading.notice = "Reading note saved"
        }
        .onChange(of: state.regionHistory) { _, _ in reading.importInterleaf(state) }
        .onChange(of: navigation.selectedTab) { _, _ in overlayVisible = false }
        .onChange(of: state.document?.id) { _, _ in
            overlayVisible = false
            selectedTaskID = nil
        }
        .onDisappear { reading.cancelPresentation() }
    }

    private func historyOffer(_ date: Date) -> some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 12) {
                Label(aiReadingLabel("Local AI history found"), systemImage: "clock.arrow.circlepath")
                    .font(.headline)
                Text(aiReadingLabel("Another copy of this PDF has saved summaries, translations or chats. Import the latest history here? The two copies will save changes separately."))
                if let path = reading.store.importPath {
                    Text(path).font(.caption).textSelection(.enabled)
                }
                Text(date.formatted(date: .abbreviated, time: .shortened))
                    .font(.caption).foregroundStyle(LyraReaderTheme.textSecondary)
                if let error = reading.store.error { Text(error).foregroundStyle(LyraReaderTheme.errorFg) }
                HStack {
                    Button(aiReadingLabel("Import history")) {
                        Task { await reading.resolveHistoryImport(true, state: state) }
                    }.buttonStyle(.borderedProminent)
                    Button(aiReadingLabel("Start fresh")) {
                        Task { await reading.resolveHistoryImport(false, state: state) }
                    }.buttonStyle(.bordered)
                }
            }
            .frame(maxWidth: .infinity, alignment: .leading)
            .padding(18)
        }
    }

    private var header: some View {
        HStack(spacing: 8) {
            Image(systemName: navigation.selectedTab.icon).foregroundStyle(LyraReaderTheme.accent)
            Text(aiReadingLabel(navigation.selectedTab.title)).font(.system(size: 14, weight: .semibold))
            Spacer()
            if showsCloseButton, let session = state.readerSession, session.canSplitWithLyra {
                Button { session.splitWithLyra() } label: {
                    Image(systemName: "rectangle.split.2x1").frame(width: 24, height: 28)
                }
                .help("Move to Split View").accessibilityLabel("Move to Split View")
            }
            if showsCloseButton {
                Button { state.toggleRightPanel() } label: { Image(systemName: "xmark") }.accessibilityLabel(aiReadingLabel("Close AI assistant"))
            }
        }.buttonStyle(.plain).padding(.horizontal, 16).frame(height: 46).background(LyraReaderTheme.sidebarBg)
    }
    private var readiness: some View {
        HStack(spacing: 8) {
            ProgressView().controlSize(.small)
            Text(aiReadingLabel(knowledge.phase == .reading ? "Prereading document… AI will be ready shortly." : "Preparing document…"))
                .font(.caption)
            Spacer()
            if knowledge.phase == .reading { Button(aiReadingLabel("Stop")) { knowledge.stopReading() } }
        }.padding(12).background(LyraReaderTheme.accentSoft)
    }

    private var summaryTask: some View {
        let kind = "summary"
        let worker = reading.worker(kind)
        let selected = reading.summarySelection
        let result = reading.result(kind)
        let busy = worker.isPreparing || worker.isSending || worker.phase == .mergePreview || worker.phase == .preview
        return ScrollView {
            VStack(alignment: .leading, spacing: 18) {
                LyraReadingSegmentedPicker(title: "Source", selection: Binding(get: { selected }, set: { value in
                    reading.summarySelection = value
                    if value && reading.excerpt(kind).isEmpty { reading.useSelection(kind, state: state) }
                }), first: "Whole document", second: "Selection", firstIcon: "doc.text", secondIcon: "rectangle.dashed")
                    .disabled(busy)
                if selected {
                    AITranslationExcerpt(text: reading.excerpt(kind), page: reading.selectionPage(kind)) {
                        reading.locateSelection(kind, state: state)
                    }.id(reading.excerpt(kind))
                } else {
                    let pages = state.document?.pageCount ?? 0
                    Label(pages == 1 ? aiReadingLabel("1 page") : String(format: aiReadingLabel("All %d pages"), pages),
                          systemImage: "doc.text").font(.caption).foregroundStyle(LyraReaderTheme.textSecondary)
                }
                HStack {
                    Text(aiReadingLabel("Detail")).font(.caption)
                    Spacer()
                    LyraReaderMenu(title: aiReadingLabel("Detail"), items: ["Brief", "Standard", "Detailed"].map { detail in
                        LyraReaderMenuItem(aiReadingLabel(detail), icon: "text.alignleft", selected: reading.detail == detail) {
                            reading.detail = detail
                        }
                    }) {
                        HStack(spacing: 10) {
                            Text(aiReadingLabel(reading.detail)).font(.system(size: 13)).lineLimit(1)
                                .frame(maxWidth: .infinity, alignment: .leading)
                            Image(systemName: "chevron.down").font(.system(size: 11))
                                .fixedSize()
                                .background(AITranslationControlProbe(id: "summary-detail-chevron-\(reading.detail)"))
                        }.frame(width: 82, height: 28).padding(.horizontal, 8)
                            .background(LyraReaderTheme.fieldBg, in: RoundedRectangle(cornerRadius: 6))
                            .overlay(RoundedRectangle(cornerRadius: 6).strokeBorder(LyraReaderTheme.controlBorder))
                    }.accessibilityHint(aiReadingLabel(reading.detail))
                        .accessibilityIdentifier("summary-detail")
                        .background(AITranslationControlProbe(id: "summary-detail"))
                }
                if busy {
                    HStack {
                        ProgressView().controlSize(.small)
                        Text(aiReadingLabel(worker.isPreparing ? "Preparing source…" : "Summarizing…")).font(.caption)
                        Spacer(); Button(aiReadingLabel("Stop")) { worker.cancelRegionWork() }
                    }
                }
                if !busy, let result, (result.detail != reading.detail || result.language != reading.language) {
                    Label(aiReadingLabel("Settings changed. Generate again to update this result."), systemImage: "arrow.triangle.2.circlepath")
                        .font(.caption).foregroundStyle(LyraReaderTheme.textSecondary)
                }
                if busy && !worker.answer.isEmpty {
                    answer(worker.answer, pages: worker.sentSourcePages)
                } else if let result {
                    Text("\(result.language.isEmpty ? aiReadingLabel("Document language") : result.language) · \(result.model)")
                        .font(.caption2).foregroundStyle(LyraReaderTheme.textSecondary)
                    if !selected { Text(String(format: aiReadingLabel("Text coverage: %d of %d pages"), result.pages.count, state.document?.pageCount ?? 0)).font(.caption2).foregroundStyle(LyraReaderTheme.textSecondary) }
                    if result.status == "sourceChanged" { Text(aiReadingLabel("The document has changed. This result keeps its original source snapshot.")).font(.caption).foregroundStyle(LyraReaderTheme.warningFg) }
                    if result.status == "partial" { Label(aiReadingLabel("Partial result · stopped or interrupted"), systemImage: "pause.circle").font(.caption) }
                    AIReadingSummaryContent(text: result.content, pageCount: state.document?.pageCount ?? 0, pages: result.pages, onJump: { state.gotoPage($0 - 1) })
                    HStack {
                        Button { copy(result.content) } label: { Label(aiReadingLabel("Copy"), systemImage: "doc.on.doc") }
                        Button { reading.keep(result) } label: { Label(aiReadingLabel("Keep in notes"), systemImage: "note.text.badge.plus") }
                    }.controlSize(.small)
                    if !hostedActive && storeVersions(result).count > 1 {
                        DisclosureGroup(aiReadingLabel("Previous results")) {
                            ForEach(Array(storeVersions(result).dropFirst().enumerated()), id: \.offset) { _, old in
                                answer(old.content, pages: old.pages).padding(.vertical, 8)
                            }
                        }.font(.caption)
                    }
                } else if !busy {
                    VStack(alignment: .leading, spacing: 8) {
                        Text(aiReadingLabel("Get the shape of this document")).font(.system(size: 18, weight: .semibold))
                        Text(aiReadingLabel("An overview, key ideas and links back to the source."))
                            .font(.callout).foregroundStyle(LyraReaderTheme.textSecondary)
                    }.padding(.vertical, 12)
                }
                if let error = worker.errorMessage {
                    Text(error).font(.caption).foregroundStyle(knowledge.isBlocking ? LyraReaderTheme.textSecondary : LyraReaderTheme.errorFg).textSelection(.enabled)
                }
                if !reading.settings.canUseAI { Text(aiReadingLabel("Connect an AI provider in Settings to continue.")).font(.caption) }
                Button {
                    reading.run(kind, state: state, force: reading.result(kind) != nil)
                } label: {
                    Label(aiReadingLabel(result == nil ? (selected ? "Summarize selection" : "Summarize document") : "Regenerate"), systemImage: result == nil ? "sparkles" : "arrow.clockwise")
                }.buttonStyle(ReaderPanelButtonStyle(prominent: true))
                    .disabled(busy || knowledge.isBlocking || !reading.store.isAvailable || !reading.settings.canUseAI || selected && reading.excerpt(kind).isEmpty)
            }.padding(.vertical, 18).padding(.horizontal, AIReadingScrollMetrics.horizontalInset)
                .padding(.trailing, summaryTrailingGutter).frame(maxWidth: .infinity, alignment: .leading)
                .background(AIReadingScrollMemory(key: "\(state.document?.id.uuidString ?? "none"):\(kind)", reading: reading,
                    onGutterChange: { summaryTrailingGutter = $0 }))
        }.id(kind).task(id: summarySelectionObservation) {
            guard summarySelectionObservation.enabled else { return }
            // Coalesce pointer movement; only this visible selection preview follows the canvas.
            do { try await Task.sleep(for: .milliseconds(80)) } catch { return }
            guard !Task.isCancelled else { return }
            reading.refreshSummarySelection(state)
        }
    }
    private var summarySelectionObservation: AIReadingSelectionObservation {
        let enabled = isActive && (state.aiToolsVisible || hostedActive) && navigation.selectedTab == .summary
            && reading.summarySelection && !reading.store.isLoading && selectedTaskID == nil
        return AIReadingSelectionObservation(document: state.document?.id,
            selection: enabled ? state.selection : nil, enabled: enabled)
    }
    @ViewBuilder private var prereadingControl: some View {
        if knowledge.record != nil && knowledge.phase != .failed {
            Label(aiReadingLabel("Preread complete"), systemImage: "checkmark.circle")
                .font(.caption).foregroundStyle(LyraReaderTheme.textSecondary)
                .fixedSize().help(aiReadingLabel("This document has already been read."))
        } else if !knowledge.isBlocking {
            let enabled = reading.settings.canUseAI && !reading.isBusy && state.document?.url != nil
            Button {
                overlayVisible = false
                let instance = state.document?.id
                Task { @MainActor in
                    guard state.document?.id == instance else { return }
                    await reading.requestPrereading(state: state)
                }
            } label: {
                HStack(spacing: 4) {
                    Image(systemName: "book")
                    Text(aiReadingLabel("Preread"))
                }
                .font(.system(size: 12, weight: .medium))
                .foregroundStyle(enabled ? LyraReaderTheme.accent : LyraReaderTheme.textSecondary)
                .fixedSize().frame(height: 28).contentShape(Rectangle())
            }
            .disabled(!enabled)
            .help(aiReadingLabel(reading.settings.canUseAI ? "Preread this document…" : "Connect Lyra AI in Settings to preread."))
            .accessibilityLabel(aiReadingLabel("Preread this document…"))
            .background(AITranslationControlProbe(id: "preread-document"))
        }
    }

    /// Keep the detail view mounted while the sidebar opens or changes from a
    /// column to an overlay. This preserves the text editor, draft and scroll.
    private var workspace: some View {
        GeometryReader { proxy in
            let chat = navigation.selectedTab == .chat
            let canPin = hostedActive && proxy.size.width >= 570
            let expanded = canPin ? (chat ? chatPinned : summaryPinned) : overlayVisible
            let column: CGFloat = canPin ? 190 : min(256, proxy.size.width * 0.8)
            VStack(spacing: 0) {
                HStack(spacing: 10) {
                    Button {
                        if !canPin { overlayVisible.toggle() }
                        else if chat { chatPinned.toggle() }
                        else { summaryPinned.toggle() }
                    } label: {
                        Image(systemName: "sidebar.left")
                            .foregroundStyle(expanded ? LyraReaderTheme.accent : LyraReaderTheme.iconSecondary)
                            .frame(width: 26, height: 28).contentShape(Rectangle())
                    }
                    .help(aiReadingLabel(chat ? "Conversation sidebar" : "Summary sidebar"))
                    .accessibilityLabel(aiReadingLabel(chat ? "Conversation sidebar" : "Summary sidebar"))
                    .accessibilityAddTraits(expanded ? .isSelected : [])
                    .background(AITranslationControlProbe(id: "sidebar-toggle"))
                    Text(state.document?.title ?? "")
                        .font(.callout.weight(.medium)).lineLimit(1).truncationMode(.middle)
                        .foregroundStyle(LyraReaderTheme.textSecondary)
                    Spacer(minLength: 0)
                    prereadingControl
                    if chat {
                        Button {
                            reading.newSession(pageCount: state.document?.pageCount ?? 0)
                            overlayVisible = false
                        } label: {
                            Image(systemName: "square.and.pencil")
                                .frame(width: 26, height: 28).contentShape(Rectangle())
                        }
                        .help(aiReadingLabel("New conversation"))
                        .accessibilityLabel(aiReadingLabel("New conversation"))
                        .disabled(reading.chat.isSending || reading.chat.isPreparing ||
                                  (reading.chat.chatTurns.isEmpty && reading.chat.chatQuestion.isEmpty))
                    }
                }
                .buttonStyle(.plain)
                .padding(.horizontal, 12).frame(height: 42)
                ZStack(alignment: .leading) {
                    workspaceDetail
                        .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .top)
                        .padding(.leading, canPin && expanded ? column : 0)
                        .accessibilityHidden(!canPin && expanded)
                    if !canPin && expanded {
                        LyraReaderTheme.historyScrim
                            .onTapGesture { overlayVisible = false }
                            .accessibilityHidden(true)
                    }
                    if expanded {
                        historyList(chat: chat)
                            .frame(width: column)
                            .background(AITranslationControlProbe(id: "history-list"))
                            .background(LyraReaderTheme.sidebarBg)
                            .overlay(alignment: .trailing) { LyraReaderTheme.separator.frame(width: 1) }
                            .transition(.move(edge: .leading))
                    }
                }
                .clipped()
                .animation(.easeInOut(duration: 0.16), value: expanded)
            }
            .onChange(of: canPin) { _, _ in overlayVisible = false }
        }
    }

    @ViewBuilder private var workspaceDetail: some View {
        if navigation.selectedTab == .chat {
            AIDocumentChatView(state: state, model: reading.chat,
                onKeep: { reading.keepChat($0) }, onAsk: { reading.askChat(state: state) },
                onLocate: { reading.locate(page: UInt32($0.page), excerpt: $0.snippet, state: state) })
                .id(reading.sessionID)
                .disabled(knowledge.isBlocking)
        } else if let selectedTaskID,
                  let result = reading.store.taskHistory("summary").first(where: { $0.id == selectedTaskID }) {
            savedSummary(result).id(selectedTaskID)
        } else {
            summaryTask.background(AIReadingSidebarMarker())
        }
    }

    private func historyList(chat: Bool) -> some View {
        let records = chat ? reading.sessions : reading.store.taskHistory("summary")
        return ScrollView {
            LazyVStack(alignment: .leading, spacing: 4) {
                Text(aiReadingLabel(chat ? "Conversations" : "Summaries"))
                    .font(.caption.weight(.semibold)).foregroundStyle(LyraReaderTheme.textSecondary)
                    .padding(.horizontal, 8).padding(.vertical, 6)
                if !chat {
                    Button { selectedTaskID = nil; overlayVisible = false } label: {
                        Label(aiReadingLabel("Current task"), systemImage: "doc.text")
                            .frame(maxWidth: .infinity, alignment: .leading).padding(8)
                            .background(selectedTaskID == nil ? LyraReaderTheme.accentSoft : Color.clear,
                                        in: RoundedRectangle(cornerRadius: 7))
                    }
                    if records.isEmpty {
                        Text(aiReadingLabel("No saved task results")).font(.caption)
                            .foregroundStyle(LyraReaderTheme.textSecondary).padding(8)
                    }
                }
                ForEach(records, id: \.id) { record in
                    let active = chat ? record.id == reading.sessionID : record.id == selectedTaskID
                    Button {
                        if chat {
                            if !active { reading.openSession(record.id, pageCount: state.document?.pageCount ?? 0) }
                        } else { selectedTaskID = record.id }
                        overlayVisible = false
                    } label: {
                        VStack(alignment: .leading, spacing: 4) {
                            Text(historyTitle(record))
                                .font(.callout.weight(active ? .medium : .regular)).lineLimit(2)
                            if !chat {
                                Text(record.content).lineLimit(2).font(.caption)
                                    .foregroundStyle(LyraReaderTheme.textSecondary)
                            }
                            Text(Date(timeIntervalSince1970: Double(record.modified) / 1000),
                                 format: .dateTime.month().day().hour().minute())
                                .font(.caption2).foregroundStyle(LyraReaderTheme.textSecondary)
                        }
                        .frame(maxWidth: .infinity, alignment: .leading).padding(8)
                        .background(active ? LyraReaderTheme.accentSoft : Color.clear,
                                    in: RoundedRectangle(cornerRadius: 7))
                        .contentShape(Rectangle())
                    }
                    .disabled(chat && !active && (reading.chat.isSending || reading.chat.isPreparing))
                    .accessibilityAddTraits(active ? .isSelected : [])
                    .background(AITranslationControlProbe(id: record.id))
                }
            }.buttonStyle(.plain).padding(8)
        }
    }

    private func historyTitle(_ record: AiReadingRecord) -> String {
        guard record.kind == "conversation" else { return aiReadingLabel(record.title) }
        guard record.title == "New conversation" else { return record.title }
        return record.question.isEmpty ? aiReadingLabel("New conversation") : record.question
    }

    private func savedSummary(_ selected: AiReadingRecord) -> some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 16) {
                Button { selectedTaskID = nil } label: {
                    Label(aiReadingLabel("Current task"), systemImage: "chevron.left")
                }
                Text(aiReadingLabel(selected.title)).font(.headline)
                Text([selected.language.isEmpty ? aiReadingLabel("Document language") : selected.language,
                      aiReadingLabel(selected.detail), selected.model].joined(separator: " · "))
                    .font(.caption).foregroundStyle(LyraReaderTheme.textSecondary)
                if selected.status == "sourceChanged" {
                    Text(aiReadingLabel("The source document has changed. This result retains its original source snapshot."))
                        .font(.caption).foregroundStyle(LyraReaderTheme.textSecondary)
                }
                AIReadingSummaryContent(text: selected.content, pageCount: state.document?.pageCount ?? 0,
                                        pages: selected.pages, onJump: { state.gotoPage($0 - 1) })
                HStack {
                    Button(aiReadingLabel("Keep in notes")) { reading.keep(selected) }
                    Button(aiReadingLabel("Copy result")) { copy(selected.content) }
                }
                DisclosureGroup(aiReadingLabel("Saved source")) {
                    Text(selected.excerpt).font(.caption).lineLimit(12).textSelection(.enabled)
                }
            }.padding(18).frame(maxWidth: .infinity, alignment: .leading)
        }
    }

    private func storeVersions(_ result: AiReadingRecord) -> [AiReadingRecord] {
        reading.store.taskHistory(result.kind, sourceID: result.sourceId)
    }
    private func answer(_ text: String, pages: [UInt32]) -> some View {
        AIAnswerView(text: text, pageCount: state.document?.pageCount ?? 0,
                     verifiedPages: Set(pages.map(Int.init)), onJump: { state.gotoPage($0 - 1) })
    }
    private var notes: some View {
        Group {
            if let id = reading.selectedNoteID, let note = reading.store.records.first(where: { $0.id == id }) {
                noteDetail(note)
            } else {
                VStack(spacing: 12) {
                    VStack(spacing: 12) {
                        HStack {
                            TextField(aiReadingLabel("Search reading notes"), text: $search)
                            Button { copy(reading.store.notes(query: search, recent: recent).map { "# \($0.title)\n\n\($0.content)\n\n\($0.thoughts)" }.joined(separator: "\n\n---\n\n")) }
                                label: { Image(systemName: "doc.on.doc") }.help(aiReadingLabel("Copy reading notes"))
                                .accessibilityLabel(aiReadingLabel("Copy reading notes"))
                        }
                        LyraReadingSegmentedPicker(title: "Sort", selection: $recent, first: "Page order", second: "Recent", firstIcon: "list.number", secondIcon: "clock")
                    }.padding(.trailing, AIReadingScrollMetrics.gutterWidth)
                        .padding(.horizontal, AIReadingScrollMetrics.horizontalInset)
                    let notes = reading.store.notes(query: search, recent: recent)
                    if notes.isEmpty {
                        ContentUnavailableView(aiReadingLabel(search.isEmpty ? "Keep the ideas you discover" : "No matching notes"), systemImage: "note.text",
                            description: Text(aiReadingLabel(search.isEmpty ? "Save a summary, a Chat answer, or finish an Interleaf discussion." : "Try another search or clear the search field.")))
                            .padding(.trailing, AIReadingScrollMetrics.gutterWidth)
                            .padding(.horizontal, AIReadingScrollMetrics.horizontalInset)
                            .frame(maxWidth: .infinity, maxHeight: .infinity)
                    } else {
                        ScrollView {
                            LazyVStack(alignment: .leading, spacing: 0) {
                                ForEach(notes, id: \.id) { note in
                                    Button { reading.selectedNoteID = note.id; editing = false } label: {
                                        VStack(alignment: .leading, spacing: 6) {
                                            Text(sourceLabel(note)).font(.caption2).foregroundStyle(LyraReaderTheme.textSecondary)
                                            Text(note.title).font(.system(size: 14, weight: .semibold)).foregroundStyle(LyraReaderTheme.textPrimary)
                                            Text(note.content).font(.caption).lineLimit(3).foregroundStyle(LyraReaderTheme.textSecondary)
                                        }.frame(maxWidth: .infinity, alignment: .leading).padding(.vertical, 14)
                                    }.buttonStyle(.plain)
                                    Divider().overlay(LyraReaderTheme.separator)
                                }
                            }.padding(.horizontal, AIReadingScrollMetrics.horizontalInset)
                                .padding(.trailing, notesTrailingGutter).frame(maxWidth: .infinity, alignment: .leading)
                                .background(AIReadingScrollMemory(key: "\(state.document?.id.uuidString ?? "none"):notes", reading: reading,
                                    onGutterChange: { notesTrailingGutter = $0 }))
                        }
                    }
                }.padding(.vertical, 16)
                    .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .top)
            }
        }
    }
    private func isWholeDocumentNote(_ note: AiReadingRecord) -> Bool {
        reading.store.records.contains { $0.id == note.sourceId && $0.kind == "summary" && $0.sourceId == "document" }
    }
    private func sourceLabel(_ note: AiReadingRecord) -> String {
        if isWholeDocumentNote(note) { return aiReadingLabel("Summary · Whole document") }
        let kind = note.sourceId.hasPrefix("interleaf:") ? "Interleaf" :
            (reading.store.records.first(where: { $0.id == note.sourceId })?.kind == "summary" ? "Summary" : "Chat")
        return kind + " · " + note.pages.map { "p. \($0)" }.joined(separator: ", ")
    }
    private func noteDetail(_ note: AiReadingRecord) -> some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 18) {
                HStack {
                    Button { reading.selectedNoteID = nil; editing = false } label: { Label(aiReadingLabel("All notes"), systemImage: "chevron.left") }
                    Spacer(); Text(aiReadingLabel("Saved")).font(.caption).foregroundStyle(LyraReaderTheme.textSecondary)
                }
                if editing {
                    TextField(aiReadingLabel("Title"), text: $noteTitle)
                    Text(aiReadingLabel("Key ideas")).font(.headline)
                    TextEditor(text: $noteContent).frame(minHeight: 220).padding(6).background(LyraReaderTheme.fieldBg)
                    Text(aiReadingLabel("My thoughts")).font(.headline)
                    TextEditor(text: $noteThoughts).frame(minHeight: 100).padding(6).background(LyraReaderTheme.noteBg)
                    HStack {
                        Button(aiReadingLabel("Save changes")) {
                            var updated = note; updated.title = noteTitle; updated.content = noteContent; updated.thoughts = noteThoughts
                            updated.modified = UInt64(Date().timeIntervalSince1970 * 1000)
                            reading.store.put(updated); editing = false
                        }.buttonStyle(ReaderPanelButtonStyle(prominent: true))
                        Button(aiReadingLabel("Cancel")) { editing = false }
                    }
                } else {
                    Text(note.title).font(.title3.weight(.semibold)).textSelection(.enabled)
                    Text(sourceLabel(note)).font(.caption).foregroundStyle(LyraReaderTheme.textSecondary)
                    Button(aiReadingLabel("Edit note")) {
                        let current = reading.store.records.first(where: { $0.id == note.id }) ?? note
                        noteTitle = current.title; noteContent = current.content; noteThoughts = current.thoughts; editing = true
                    }
                    if let entry = state.currentRegionHistory.first(where: { $0.id.uuidString == note.conversationId }),
                       entry.allTurns.count > Int(note.coveredTurns), reading.store.suggestion(note.id) == nil {
                        if reading.updatingNoteID == note.id {
                            HStack { ProgressView().controlSize(.small); Text(aiReadingLabel("Updating ideas…")); Spacer(); Button(aiReadingLabel("Stop")) { reading.stopNoteUpdate() } }
                        } else {
                            Button(aiReadingLabel("Update from conversation")) { reading.updateNote(note, state: state) }
                                .disabled(reading.updatingNoteID != nil || knowledge.isBlocking)
                        }
                    }
                    if let suggestion = reading.store.suggestion(note.id) {
                        DisclosureGroup(aiReadingLabel("Conversation updated · review new ideas")) {
                            answer(suggestion.content, pages: suggestion.pages)
                            HStack {
                                Button(aiReadingLabel("Apply suggestion")) { reading.store.applySuggestion(note.id, apply: true) }
                                Button(aiReadingLabel("Keep current note")) { reading.store.applySuggestion(note.id, apply: false) }
                            }
                        }.padding(12).background(LyraReaderTheme.fieldBg, in: RoundedRectangle(cornerRadius: 8))
                    }
                    Text(aiReadingLabel("Key ideas")).font(.headline)
                    answer(note.content, pages: note.pages)
                    Text(aiReadingLabel("My thoughts")).font(.headline)
                    AIReadingTextInput(text: Binding(get: {
                        reading.store.records.first(where: { $0.id == note.id })?.thoughts ?? note.thoughts
                    }, set: { text in
                        guard var updated = reading.store.records.first(where: { $0.id == note.id }) else { return }
                        updated.thoughts = text; updated.modified = UInt64(Date().timeIntervalSince1970 * 1000)
                        reading.store.put(updated)
                    }), placeholder: aiReadingLabel("Add your own thoughts…"))
                        .id(note.id).frame(height: 112)
                        .background(LyraReaderTheme.noteBg, in: RoundedRectangle(cornerRadius: 8))
                    if note.status == "sourceChanged" { Text(aiReadingLabel("The source document has changed. The saved knowledge and source snapshot are preserved.")).font(.caption).foregroundStyle(LyraReaderTheme.warningFg) }
                    if isWholeDocumentNote(note) {
                        Button(aiReadingLabel("Locate whole document")) { state.gotoPage(0) }
                    } else {
                        if !note.excerpt.isEmpty { DisclosureGroup(aiReadingLabel("Source")) { Text(note.excerpt).font(.caption).lineLimit(8).textSelection(.enabled) } }
                        ScrollView(.horizontal, showsIndicators: false) {
                            HStack {
                                ForEach(note.pages, id: \.self) { page in Button("p. \(page)") { reading.locate(page: page, excerpt: note.excerpt, state: state) } }
                            }
                        }
                    }
                    if !note.question.isEmpty {
                        DisclosureGroup(aiReadingLabel("View conversation")) {
                            Text(note.question).font(.callout).textSelection(.enabled)
                            if !note.sourceId.hasPrefix("interleaf:"), let source = reading.store.records.first(where: { $0.id == note.sourceId }) {
                                answer(source.content, pages: source.pages)
                            }
                        }
                    }
                    if let entry = state.currentRegionHistory.first(where: { $0.id.uuidString == note.conversationId }) {
                        Button(aiReadingLabel("Continue at source")) { _ = state.reopenRegionCard(from: entry) }
                    } else if !note.conversationId.isEmpty {
                        Button(aiReadingLabel("Continue conversation")) { reading.openSession(note.conversationId, pageCount: state.document?.pageCount ?? 0); navigation.selectedTab = .chat }
                    }
                }
            }.padding(.vertical, 18).padding(.horizontal, AIReadingScrollMetrics.horizontalInset)
                .padding(.trailing, noteDetailTrailingGutter).frame(maxWidth: .infinity, alignment: .leading)
                .background(AIReadingScrollMemory(key: "\(state.document?.id.uuidString ?? "none"):note-\(note.id)", reading: reading,
                    onGutterChange: { noteDetailTrailingGutter = $0 }))
        }
    }
    private func copy(_ text: String) { NSPasteboard.general.clearContents(); NSPasteboard.general.setString(text, forType: .string); reading.notice = "Copied" }
}

private struct AIReadingSidebarMarker: NSViewRepresentable {
    func makeNSView(context: Context) -> AIAssistantPanelMarkerView { AIAssistantPanelMarkerView(frame: .zero) }
    func updateNSView(_ nsView: AIAssistantPanelMarkerView, context: Context) { }
}
