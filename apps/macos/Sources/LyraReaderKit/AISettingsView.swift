import SwiftUI
import LyraReaderBindings

/// One draft per Settings window. Navigating between sections should not
/// discard edits, and closing the window must forget an unsubmitted key.
@MainActor final class AIConnectionDraft: ObservableObject {
    @Published var baseURL = ""
    @Published var model = ""
    @Published var temperature = AISettingsStore.defaultTemperature
    @Published var maxTokens = AISettingsStore.defaultMaxTokens
    @Published var reasoningMode = AISettingsStore.defaultReasoningMode
    @Published var reasoningEncoding = AISettingsStore.defaultReasoningEncoding
    @Published var modelAcceptsImages = AISettingsStore.defaultModelAcceptsImages
    @Published var keyDraft = ""
    private var loaded = false

    func load(_ store: AISettingsStore) {
        guard !loaded else { return }
        baseURL = store.baseURL
        model = store.model
        temperature = store.temperature
        maxTokens = store.maxTokens
        reasoningMode = store.reasoningMode
        reasoningEncoding = store.reasoningEncoding
        modelAcceptsImages = store.modelAcceptsImages
        loaded = true
    }

    func reset() {
        keyDraft = ""
        loaded = false
    }
}

public struct AISettingsView: View {
    @ObservedObject private var store: AISettingsStore
    @ObservedObject private var route = AISettingsRoute.shared
    @StateObject private var draft: AIConnectionDraft
    @StateObject private var connectionTest: AIConnectionTestModel
    @FocusState private var baseURLFocused: Bool
    @State private var savedMessage: String?
    @State private var advanced = false

    public init(store: AISettingsStore, connectionTest: AIConnectionTestModel? = nil) {
        self.init(store: store, draft: AIConnectionDraft(), connectionTest: connectionTest)
    }

    init(store: AISettingsStore, draft: AIConnectionDraft, connectionTest: AIConnectionTestModel? = nil) {
        self.store = store
        _draft = StateObject(wrappedValue: draft)
        _connectionTest = StateObject(wrappedValue: connectionTest ?? AIConnectionTestModel())
    }

    public var body: some View {
        VStack(spacing: 0) {
            SettingsPage {
                LyraReadingSegmentedPicker(title: "Connection", selection: Binding(
                    get: { store.connectionMode == .chatGPT },
                    set: { store.connectionMode = $0 ? .chatGPT : .apiKey }
                ), first: "API key", second: "ChatGPT plan", firstIcon: "key", secondIcon: "person.crop.circle")
                if store.connectionMode == .chatGPT {
                    ChatGPTConnectionView(accounts: store.chatGPT)
                } else {
                    provider
                    SettingsRule()
                    DisclosureGroup(isExpanded: $advanced) {
                        advancedOptions.padding(.top, 14)
                    } label: {
                        Text(aiReadingLabel("Model options")).font(.system(size: 14, weight: .semibold))
                    }
                }
            }
            if store.connectionMode == .apiKey { actions }
        }
        .onAppear {
            draft.load(store)
            focusBaseURLIfRequested()
        }
        .onChange(of: route.pendingBaseURLFocus) { _, pending in
            if pending { focusBaseURLIfRequested() }
        }
        .onChange(of: store.connectionMode) { _, mode in
            if mode != .apiKey { connectionTest.cancel() }
        }
        .onDisappear { connectionTest.cancel() }
    }

    private var provider: some View {
        SettingsGroup("OpenAI-compatible provider") {
            Grid(alignment: .leading, horizontalSpacing: 16, verticalSpacing: 12) {
                GridRow {
                    Text(aiReadingLabel("Base URL"))
                    TextField("https://api.openai.com/v1", text: $draft.baseURL)
                        .focused($baseURLFocused).accessibilityLabel(aiReadingLabel("Base URL"))
                }
                GridRow {
                    Text(aiReadingLabel("Model"))
                    TextField(aiReadingLabel("Model name"), text: $draft.model)
                }
                GridRow {
                    Text(aiReadingLabel("API key"))
                    SecureField(aiReadingLabel(store.hasKey ? "Leave blank to keep the saved key" : "API key"),
                                text: $draft.keyDraft)
                }
            }
            HStack {
                Label(aiReadingLabel(store.hasKey ? "Key saved in macOS Keychain" : "No saved key"),
                      systemImage: store.hasKey ? "key.fill" : "key")
                    .foregroundStyle(store.hasKey ? LyraReaderTheme.successFg : LyraReaderTheme.textSecondary)
                Spacer()
                if store.hasKey {
                    Button(aiReadingLabel("Clear Key")) {
                        if store.clearKey() {
                            draft.keyDraft = ""
                            savedMessage = aiReadingLabel("Key removed from Keychain.")
                        } else { savedMessage = store.invalidSettingsMessage }
                    }.buttonStyle(.plain).foregroundStyle(LyraReaderTheme.errorFg)
                }
            }.font(.system(size: 12))
            SettingsHint("Enter the provider URL without /chat/completions. API keys are stored only in macOS Keychain.")
            if let endpoint = try? inspectAiBaseUrl(baseUrl: draft.baseURL) {
                Label(aiReadingLabel(endpoint.isLocal
                    ? "Page text stays on this Mac."
                    : "Page text leaves this Mac when you send a request."),
                      systemImage: endpoint.isLocal ? "desktopcomputer" : "network")
                    .font(.system(size: 12))
                    .foregroundStyle(endpoint.isLocal ? LyraReaderTheme.successFg : LyraReaderTheme.warningFg)
            }
        }
    }

    private var actions: some View {
        VStack(alignment: .leading, spacing: 10) {
            SettingsRule()
            if let text = connectionTest.statusText {
                Text(text).font(.caption).foregroundStyle(connectionTestStatusColor)
                    .fixedSize(horizontal: false, vertical: true).textSelection(.enabled)
                    .padding(.horizontal, 30)
            }
            if let message = savedMessage ?? store.invalidSettingsMessage {
                Text(message).font(.caption)
                    .foregroundStyle(message == aiReadingLabel("Saved.") || message == aiReadingLabel("Key removed from Keychain.")
                                     ? LyraReaderTheme.successFg : LyraReaderTheme.errorFg)
                    .fixedSize(horizontal: false, vertical: true).padding(.horizontal, 30)
            }
            HStack(spacing: 10) {
                AIConnectionTestButton(isRunning: connectionTest.isRunning) { testConnection() }
                    .fixedSize().padding(.horizontal, 12).frame(height: 32)
                    .background(LyraReaderTheme.fieldBg, in: RoundedRectangle(cornerRadius: 6))
                    .overlay(RoundedRectangle(cornerRadius: 6).strokeBorder(LyraReaderTheme.controlBorder))
                if connectionTest.isRunning {
                    ProgressView().controlSize(.small)
                    Button(aiReadingLabel("Cancel")) { connectionTest.cancel() }.buttonStyle(.plain)
                }
                Spacer()
                Button(aiReadingLabel("Save")) { save() }
                    .buttonStyle(ReaderPanelButtonStyle(prominent: true)).frame(width: 92)
                    .keyboardShortcut(.defaultAction)
            }.padding(.horizontal, 30)
        }
        .padding(.bottom, 14).background(LyraReaderTheme.toolbarBg)
    }

    private var advancedOptions: some View {
        VStack(alignment: .leading, spacing: 12) {
            Toggle(aiReadingLabel("Model accepts image input (vision)"), isOn: $draft.modelAcceptsImages)
                .toggleStyle(.switch).controlSize(.small)
            SettingsHint(draft.modelAcceptsImages
                ? "Region questions include the selected image and extracted text."
                : "Region questions send extracted text only. Enable images only for models that support them.")
            SettingsRule()
            Picker(aiReadingLabel("Reasoning"), selection: $draft.reasoningMode) {
                ForEach(AIReasoningMode.allCases) { Text(aiReadingLabel($0.title)).tag($0) }
            }
            Picker(aiReadingLabel("Encoding"), selection: $draft.reasoningEncoding) {
                ForEach(AIReasoningEncoding.allCases) { Text(aiReadingLabel($0.title)).tag($0) }
            }
            Text(previewSettings.reasoningSummary).font(.caption).foregroundStyle(LyraReaderTheme.textSecondary)
            Text(previewSettings.reasoningFieldDescription).font(.caption).foregroundStyle(LyraReaderTheme.textSecondary)
            if let message = AISettingsStore.reasoningValidationMessage(
                mode: draft.reasoningMode, encoding: draft.reasoningEncoding
            ) {
                Text(message).font(.caption).foregroundStyle(LyraReaderTheme.errorFg)
            }
            SettingsRule()
            HStack {
                Text(aiReadingLabel("Temperature"))
                Slider(value: $draft.temperature, in: 0...2, step: 0.1)
                    .accessibilityLabel(aiReadingLabel("Temperature"))
                Text(String(format: "%.1f", draft.temperature)).monospacedDigit().frame(width: 34)
            }
            HStack {
                Text(aiReadingLabel("Max tokens"))
                Spacer()
                Text("\(draft.maxTokens)").monospacedDigit()
                Stepper(aiReadingLabel("Max tokens"), value: $draft.maxTokens, in: 64...8192, step: 64)
                    .labelsHidden().accessibilityValue("\(draft.maxTokens)")
            }
            SettingsHint("Providers may ignore or limit temperature and max_tokens.")
        }
    }

    private var connectionTestStatusColor: Color {
        if connectionTest.isSuccess {
            return LyraReaderTheme.successFg
        }
        if case .failure = connectionTest.status {
            return LyraReaderTheme.errorFg
        }
        return LyraReaderTheme.textSecondary
    }

    /// Consume a request from the offline hint. The field takes focus after the tab has been
    /// installed, so the reader can type a local URL immediately.
    private func focusBaseURLIfRequested() {
        guard route.pendingBaseURLFocus else { return }
        route.consumeBaseURLFocus()
        Task { @MainActor in
            baseURLFocused = true
        }
    }

    private var previewSettings: AIProviderSettings {
        AIProviderSettings(
            baseURL: draft.baseURL,
            model: draft.model,
            temperature: draft.temperature,
            maxTokens: draft.maxTokens,
            reasoningMode: draft.reasoningMode,
            reasoningEncoding: draft.reasoningEncoding,
            vision: draft.modelAcceptsImages
        )
    }

    /// Test the endpoint/model currently in the form, with a key typed here or the stored key.
    /// The key is read only for this call; neither the model nor this view retains it.
    private func testConnection() {
        savedMessage = nil
        let typedKey = draft.keyDraft.trimmingCharacters(in: .whitespacesAndNewlines)
        let key: String
        if typedKey.isEmpty {
            do {
                key = try store.readKey() ?? ""
            } catch {
                connectionTest.reportFailure(AIReadableError.message(error))
                return
            }
        } else {
            key = typedKey
        }
        connectionTest.start(settings: previewSettings, apiKey: key)
    }

    private func save() {
        let succeeded = store.save(
            baseURL: draft.baseURL,
            model: draft.model,
            temperature: draft.temperature,
            maxTokens: draft.maxTokens,
            apiKey: draft.keyDraft,
            reasoningMode: draft.reasoningMode,
            reasoningEncoding: draft.reasoningEncoding,
            modelAcceptsImages: draft.modelAcceptsImages
        )
        if succeeded {
            draft.reset()
            draft.load(store)
            savedMessage = aiReadingLabel("Saved.")
        } else {
            savedMessage = store.invalidSettingsMessage
        }
    }
}

struct AIWorkflowSettings: View {
    @ObservedObject var store: AISettingsStore

    private func strategyPicker(_ title: String, _ strategy: Binding<AIPaperStrategy>) -> some View {
        HStack {
            Text(aiReadingLabel(title))
            Spacer()
            Picker(aiReadingLabel(title), selection: strategy) {
                ForEach(AIPaperStrategy.allCases, id: \.self) { option in
                    Text(aiReadingLabel(option.label)).tag(option)
                }
            }.labelsHidden().pickerStyle(.menu).frame(width: 160)
        }
    }

    var body: some View {
        SettingsPage {
            SettingsGroup("Request review") {
                Toggle(aiReadingLabel("Review before sending"), isOn: $store.reviewBeforeSending)
                    .toggleStyle(.switch).controlSize(.small)
                SettingsHint("Review sidebar tasks and Interleaf questions in a separate window before sending.")
            }
            SettingsRule()
            SettingsGroup("Document prereading") {
                Picker(aiReadingLabel("Document prereading"), selection: $store.prereadingPolicy) {
                    Text(aiReadingLabel("Ask for each document")).tag("ask")
                    Text(aiReadingLabel("Preread before using AI")).tag("always")
                    Text(aiReadingLabel("Do not preread")).tag("never")
                }.labelsHidden().pickerStyle(.radioGroup)
                SettingsHint("During prereading, other AI requests wait. A ready status appears when you can continue.")
            }
            SettingsRule()
            SettingsGroup("Chat and Interleaf") {
                strategyPicker("Chat strategy", $store.chatStrategy)
                strategyPicker("Interleaf strategy", $store.interleafStrategy)
                SettingsHint("Smart skips the paper for greetings and rewrites in Chat. Interleaf starts with your selections and may include a few nearby lines.")
                SettingsHint("Full text first includes the paper when it fits. On demand starts with your question, conversation and any selections, then reads passages only when requested by the model.")
                HStack {
                    Text(aiReadingLabel("Model context window"))
                    Spacer()
                    Picker(aiReadingLabel("Model context window"), selection: $store.contextOverride) {
                        Text(aiReadingLabel("Automatic")).tag(0)
                        ForEach([2048, 4096, 8192, 16384, 32768, 65536, 128000, 200000, 256000, 400000, 1000000, 2000000], id: \.self) { n in
                            Text("\(n) tokens").tag(n)
                        }
                    }.labelsHidden().frame(width: 160)
                }
                SettingsHint("The model can request up to two more rounds of text. When review is enabled, you approve each request.")
                Text(aiReadingLabel("Current window") + " · \(store.paperWindow) tokens")
                    .font(.caption).foregroundStyle(LyraReaderTheme.textSecondary)
            }
            SettingsRule()
            SettingsGroup("Output language") {
                TextField(aiReadingLabel("Document language"), text: $store.outputLanguage)
                    .accessibilityLabel(aiReadingLabel("Output language"))
                SettingsHint("Leave blank to use the document language.")
            }
        }
    }
}

struct AIRequestSettings: View {
    @ObservedObject private var audit = AIAuditTrail.shared
    var body: some View {
        if audit.records.isEmpty {
            VStack(spacing: 12) {
                Image(systemName: "clock.arrow.circlepath")
                    .font(.system(size: 30, weight: .light)).foregroundStyle(LyraReaderTheme.iconSecondary)
                Text(aiReadingLabel("No requests recorded.")).foregroundStyle(LyraReaderTheme.textSecondary)
            }.frame(maxWidth: .infinity, maxHeight: .infinity)
        } else {
            SettingsPage {
                ForEach(Array(audit.records.prefix(20).enumerated()), id: \.offset) { index, record in
                    if index > 0 { SettingsRule() }
                    VStack(alignment: .leading, spacing: 6) {
                        HStack {
                            Text(record.action.label).fontWeight(.medium)
                            Spacer()
                            Text(record.at.formatted()).font(.caption)
                        }
                        Text("\(record.host) · \(record.model) · \(record.outcome.label)")
                            .foregroundStyle(LyraReaderTheme.textSecondary)
                    }.textSelection(.enabled)
                }
            }
        }
    }
}
