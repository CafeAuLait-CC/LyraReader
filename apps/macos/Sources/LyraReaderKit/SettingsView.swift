import AppKit
import SwiftUI

/// The native Settings scene owns the menu command, keyboard shortcuts and
/// lifetime. Only its content and window controls are specific to Lyra.
public struct SettingsView: View {
    @ObservedObject private var registry: ReaderWindowRegistry
    @ObservedObject private var appearance = ReadingAppearanceStore.shared
    @ObservedObject private var route = AISettingsRoute.shared
    @StateObject private var draft = AIConnectionDraft()
    @State private var chrome = SettingsWindowChrome()
    @State private var hovered: AISettingsRoute.Tab?
    @State private var closeHovered = false
    @FocusState private var focused: AISettingsRoute.Tab?
    @Environment(\.controlActiveState) private var activeState

    @AppStorage(AppState.cacheBudgetSettingKey) private var cacheBudgetMB = AppState.defaultTileCacheBudgetMB
    @AppStorage(ReadingLayoutPreferences.layoutKey) private var layoutRaw = ReaderLayoutMode.continuous.rawValue
    @AppStorage(ReadingLayoutPreferences.gapKey) private var pageGapPt = Double(ReadingLayoutPreferences.defaultGapPt)
    @AppStorage(FocusModeChrome.borderPreference) private var showsFocusBorder = true
    @AppStorage(RegionConversationStyle.preferenceKey) private var regionStyle = RegionConversationStyle.parchment.rawValue

    public init(registry: ReaderWindowRegistry) {
        self.registry = registry
    }

    public var body: some View {
        // The Settings scene can restore its title and background after the
        // AppKit probe runs, particularly when reopening a retained window.
        if #available(macOS 15, *) {
            settingsContent.toolbar(removing: .title)
        } else {
            settingsContent
        }
    }

    private var settingsContent: some View {
        HStack(spacing: 0) {
            sidebar
            LyraReaderTheme.separator.frame(width: 1)
            VStack(spacing: 0) {
                header
                switch route.selectedTab {
                case .reading: SettingsPage(spacing: 15) { reading }
                case .performance: SettingsPage { performance }
                case .ai: AISettingsView(store: .shared, draft: draft)
                case .workflow: AIWorkflowSettings(store: .shared)
                case .requests: AIRequestSettings()
                case .localHistory: LocalLyraHistorySettings(registry: registry)
                }
            }
            .frame(maxWidth: .infinity, maxHeight: .infinity)
            .background(LyraReaderTheme.panelBg)
        }
        .frame(minWidth: 736, idealWidth: 816, maxWidth: 1080, minHeight: 480, idealHeight: 608, maxHeight: 900)
        .background(SettingsWindowProbe(chrome: chrome))
        .ignoresSafeArea()
        .toolbarBackground(.hidden, for: .windowToolbar)
        .foregroundStyle(LyraReaderTheme.textPrimary)
        .tint(LyraReaderTheme.accent)
        .preferredColorScheme(appearance.mode.colorScheme)
        .onReceive(NotificationCenter.default.publisher(for: NSWindow.willCloseNotification)) { note in
            if let window = note.object as? NSWindow, window === chrome.window { draft.reset() }
        }
        .onDisappear { draft.reset() }
    }

    private var sidebar: some View {
        VStack(alignment: .leading, spacing: 4) {
            HStack(spacing: 10) {
                Button { chrome.window?.performClose(nil) } label: {
                    Image(systemName: "xmark")
                        .font(.system(size: 13, weight: .medium))
                        .foregroundStyle(closeHovered ? LyraReaderTheme.accentHover : LyraReaderTheme.iconPrimary)
                        .frame(width: 30, height: 30)
                        .background(closeHovered ? LyraReaderTheme.accentSoft : .clear, in: Circle())
                        .contentShape(Rectangle())
                }
                .buttonStyle(.plain)
                .onHover { closeHovered = $0 }
                .accessibilityLabel(aiReadingLabel("Close settings"))
                .help(aiReadingLabel("Close settings"))
                .accessibilityIdentifier("settings.close")
                Text(aiReadingLabel("Settings")).font(.system(size: 18, weight: .semibold))
            }
            .padding(.leading, 5)
            .frame(maxWidth: .infinity, minHeight: 68, alignment: .leading)
            .background(ReaderWindowDragArea())
            navigationItem(.reading, icon: "book")
            navigationItem(.performance, icon: "speedometer")
            Text("Lyra AI")
                .font(.system(size: 13, weight: .semibold))
                .foregroundStyle(LyraReaderTheme.textSecondary)
                .padding(.leading, 12).padding(.top, 20).padding(.bottom, 4)
            navigationItem(.ai, icon: "cable.connector")
            navigationItem(.workflow, icon: "slider.horizontal.3")
            navigationItem(.requests, icon: "clock.arrow.circlepath")
            navigationItem(.localHistory, icon: "externaldrive")
            Spacer(minLength: 0)
        }
        .padding(.horizontal, 12)
        .frame(width: 210)
        .background(LyraReaderTheme.sidebarBg)
        .onMoveCommand { direction in
            let items: [AISettingsRoute.Tab] = [.reading, .performance, .ai, .workflow, .requests, .localHistory]
            guard direction == .up || direction == .down,
                  let current = items.firstIndex(of: focused ?? route.selectedTab) else { return }
            let next = current + (direction == .up ? -1 : 1)
            guard items.indices.contains(next) else { return }
            focused = items[next]
            route.selectedTab = items[next]
        }
    }

    private func navigationItem(_ item: AISettingsRoute.Tab, icon: String) -> some View {
        let selected = route.selectedTab == item
        let inactive = activeState == .inactive
        let fill = inactive ? LyraReaderTheme.inactiveSelectionBg : LyraReaderTheme.selectedBg
        let ink = inactive ? LyraReaderTheme.inactiveSelectionFg : LyraReaderTheme.selectedFg
        return Button { route.selectedTab = item } label: {
            HStack(spacing: 10) {
                Image(systemName: icon).font(.system(size: 16)).frame(width: 20)
                    .foregroundStyle(selected ? ink : LyraReaderTheme.iconPrimary)
                Text(item.title).font(.system(size: 15, weight: selected ? .semibold : .regular))
                    .lineLimit(1)
            }
            .padding(.horizontal, 12)
            .frame(maxWidth: .infinity, minHeight: 44, alignment: .leading)
            .foregroundStyle(selected ? ink : LyraReaderTheme.textPrimary)
            .background(selected ? fill : hovered == item ? LyraReaderTheme.hoverBg : .clear,
                        in: RoundedRectangle(cornerRadius: 8))
            .contentShape(Rectangle())
        }
        .buttonStyle(.plain)
        .onHover { hovered = $0 ? item : nil }
        .focused($focused, equals: item)
        .accessibilityAddTraits(selected ? .isSelected : [])
        .accessibilityIdentifier("settings.\(item)")
    }

    private var header: some View {
        HStack(spacing: 0) {
            Text(route.selectedTab.title)
                .font(.system(size: 22, weight: .semibold))
                .accessibilityAddTraits(.isHeader)
            Spacer()
        }
        .padding(.leading, 30).padding(.trailing, 18)
        .frame(height: 68)
        .background(ReaderWindowDragArea())
    }

    @ViewBuilder private var reading: some View {
        SettingsGroup("Appearance") {
            HStack(alignment: .top, spacing: 12) {
                ForEach(PaperAppearance.allCases) { mode in
                    PaperChoice(mode: mode, selected: mode == appearance.mode) { appearance.mode = mode }
                }
            }
        }
        SettingsRule()
        SettingsGroup("Page layout") {
            LyraReadingSegmentedPicker(title: "Page layout", selection: Binding(
                get: { layoutRaw == ReaderLayoutMode.facing.rawValue },
                set: { facing in
                    layoutRaw = (facing ? ReaderLayoutMode.facing : .continuous).rawValue
                    registry.applyReadingLayoutSetting()
                }), first: "Continuous", second: "Facing Pages", firstIcon: "rectangle.portrait",
                secondIcon: "book")
            HStack(spacing: 18) {
                Text(aiReadingLabel("Page gap"))
                Slider(value: Binding(get: { pageGapPt }, set: { pageGapPt = $0.rounded() }), in: pageGapRange)
                    .accessibilityLabel(aiReadingLabel("Page gap"))
                    .accessibilityValue("\(Int(pageGapPt.rounded())) pt")
                    .onChange(of: pageGapPt) { _, _ in registry.applyReadingLayoutSetting() }
                Text("\(Int(pageGapPt.rounded())) pt").monospacedDigit()
                    .frame(width: 44, alignment: .trailing)
            }
            SettingsHint("Facing pages show the first page alone, then pages 2 and 3 together.")
            HStack(spacing: 18) {
                Text(aiReadingLabel("Focus Mode"))
                Spacer()
                LyraReadingSegmentedPicker(title: "Focus Mode", selection: Binding(
                    get: { !showsFocusBorder },
                    set: { showsFocusBorder = !$0 }
                ), first: "Narrow Border", second: "Borderless")
                .frame(maxWidth: 280)
            }
        }
        SettingsRule()
        SettingsGroup("Region conversations") {
            HStack(alignment: .top, spacing: 12) {
                ForEach(RegionConversationStyle.allCases) { style in
                    SettingsPreviewChoice(caption: aiReadingLabel(style.title),
                                          selected: regionStyle == style.rawValue,
                                          choose: { regionStyle = style.rawValue }) {
                        RegionConversationPreview(parchment: style == .parchment)
                    }
                    .accessibilityIdentifier("settings.region.\(style.rawValue)")
                }
            }
            .help(aiReadingLabel("Change the look of region conversations without changing their contents."))
        }
    }

    @ViewBuilder private var performance: some View {
        SettingsGroup("Page cache") {
            HStack {
                Text(aiReadingLabel("Cache budget"))
                Spacer()
                Text("\(cacheBudgetMB) MB").monospacedDigit()
                Stepper(aiReadingLabel("Cache budget"), value: $cacheBudgetMB, in: 16...1024, step: 16)
                    .labelsHidden().accessibilityValue("\(cacheBudgetMB) MB")
                    .onChange(of: cacheBudgetMB) { _, _ in registry.applyCacheBudgetSetting() }
            }
            SettingsHint("A larger cache keeps more nearby pages ready for scrolling. Visible pages stay in memory even if they exceed the budget.")
        }
        SettingsRule()
        SettingsGroup("Rendering engine") {
            Text(registry.settingsState.engine.version)
                .font(.system(size: 12, design: .monospaced))
                .foregroundStyle(LyraReaderTheme.textSecondary)
                .fixedSize(horizontal: false, vertical: true)
                .textSelection(.enabled)
        }
    }

    private var pageGapRange: ClosedRange<Double> {
        Double(ReadingLayoutPreferences.gapRange.lowerBound)...Double(ReadingLayoutPreferences.gapRange.upperBound)
    }
}

private extension AISettingsRoute.Tab {
    var title: String {
        switch self {
        case .reading: aiReadingLabel("Reading")
        case .performance: aiReadingLabel("Performance")
        case .ai: aiReadingLabel("Connection")
        case .workflow: aiReadingLabel("Reading workflow")
        case .requests: aiReadingLabel("Request history")
        case .localHistory: aiReadingLabel("Local Lyra records")
        }
    }
}

private struct PaperChoice: View {
    let mode: PaperAppearance
    let selected: Bool
    let choose: () -> Void
    private var caption: String {
        switch mode {
        case .original: aiReadingLabel("Original")
        case .warm: aiReadingLabel("Warm paper")
        case .night: aiReadingLabel("Night")
        case .nightWhite: aiReadingLabel("Night · White paper")
        }
    }

    var body: some View {
        SettingsPreviewChoice(caption: caption, selected: selected, choose: choose) {
            ZStack(alignment: .topLeading) {
                RoundedRectangle(cornerRadius: 7).fill(LyraReaderTheme.canvasBg)
                VStack(spacing: 0) {
                    LyraReaderTheme.toolbarBg.frame(height: 14)
                    HStack(spacing: 0) {
                        LyraReaderTheme.sidebarBg.frame(width: 21)
                        VStack(alignment: .leading, spacing: 4) {
                            Text("Aa").font(.system(size: 20, weight: .medium, design: .serif))
                            ForEach([0.94, 1.0, 0.72], id: \.self) { fraction in
                                GeometryReader { g in
                                    Capsule().fill().opacity(0.44).frame(width: g.size.width * fraction)
                                }.frame(height: 2)
                            }
                        }
                        .foregroundStyle(Color(nsColor: mode.displayColor(.black)))
                        .padding(.horizontal, 9).padding(.vertical, 7)
                        .background(Color(nsColor: mode.displayColor(.white)))
                        .padding(.horizontal, 8).padding(.top, 6)
                    }
                }
            }
            .environment(\.colorScheme, mode.colorScheme)
        }
    }
}

private struct RegionConversationPreview: View {
    let parchment: Bool

    var body: some View {
        VStack(alignment: .leading, spacing: 5) {
            HStack(spacing: 4) {
                LyraAIIcon().frame(width: 11, height: 11).foregroundStyle(LyraReaderTheme.accent)
                Text("Lyra").font(.system(size: 9, weight: .semibold))
                Spacer()
                Image(systemName: "ellipsis")
                Image(systemName: "chevron.up")
            }
            .font(.system(size: 7, weight: .semibold))
            .foregroundStyle(LyraReaderTheme.textPrimary)
            VStack(alignment: .leading, spacing: 3) {
                Capsule().frame(height: 2)
                Capsule().frame(width: 96, height: 2)
            }
            .foregroundStyle(LyraReaderTheme.textSecondary.opacity(0.45))
            HStack(spacing: 5) {
                RoundedRectangle(cornerRadius: parchment ? 1 : 4)
                    .fill(parchment ? LyraReaderTheme.raisedBg.opacity(0.45) : LyraReaderTheme.fieldBg)
                    .overlay(alignment: .bottom) {
                        if parchment {
                            LyraReaderTheme.controlBorder.frame(height: 0.7)
                        } else {
                            RoundedRectangle(cornerRadius: 4).strokeBorder(LyraReaderTheme.controlBorder, lineWidth: 0.7)
                        }
                    }
                Image(systemName: "arrow.up").font(.system(size: 8, weight: .bold))
                    .foregroundStyle(LyraReaderTheme.onAccent)
                    .frame(width: 16, height: 14)
                    .background(LyraReaderTheme.accent, in: RoundedRectangle(cornerRadius: 4))
            }
            .frame(height: 14)
        }
        .padding(.leading, 11).padding(.trailing, 16).padding(.vertical, 9)
        .frame(maxWidth: 178)
        .background(RegionConversationBackground(parchment: parchment))
        .frame(maxWidth: .infinity, maxHeight: .infinity)
        .background(LyraReaderTheme.canvasBg)
        .accessibilityHidden(true)
    }
}

private struct SettingsPreviewChoice<Preview: View>: View {
    let caption: String
    let selected: Bool
    let choose: () -> Void
    @ViewBuilder let preview: Preview
    @State private var hovered = false

    var body: some View {
        Button(action: choose) {
            VStack(spacing: 8) {
                preview
                    .frame(maxWidth: .infinity)
                    .frame(height: 82)
                    .clipShape(RoundedRectangle(cornerRadius: 7))
                    .overlay(RoundedRectangle(cornerRadius: 7).strokeBorder(
                        selected ? LyraReaderTheme.accent : hovered ? LyraReaderTheme.controlBorder : LyraReaderTheme.border,
                        lineWidth: selected ? 2 : 1))
                Text(caption).font(.system(size: 12, weight: selected ? .semibold : .regular))
                    .foregroundStyle(selected ? LyraReaderTheme.accent : LyraReaderTheme.textPrimary)
                    .lineLimit(2).multilineTextAlignment(.center)
            }.contentShape(Rectangle())
        }
        .buttonStyle(.plain).onHover { hovered = $0 }
        .accessibilityLabel(caption)
        .accessibilityAddTraits(selected ? .isSelected : [])
    }
}

struct SettingsPage<Content: View>: View {
    var spacing: CGFloat = 20
    @ViewBuilder var content: Content
    var body: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: spacing) { content }
                .frame(maxWidth: .infinity, alignment: .leading)
                .padding(.horizontal, 30).padding(.top, 6).padding(.bottom, 28)
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity)
        .textFieldStyle(ReaderPanelFieldStyle())
    }
}

struct SettingsGroup<Content: View>: View {
    let title: String
    @ViewBuilder let content: Content
    init(_ title: String, @ViewBuilder content: () -> Content) {
        self.title = title
        self.content = content()
    }
    var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            Text(aiReadingLabel(title)).font(.system(size: 14, weight: .semibold))
                .accessibilityAddTraits(.isHeader)
            content
        }.frame(maxWidth: .infinity, alignment: .leading)
    }
}

struct SettingsRule: View {
    var body: some View { LyraReaderTheme.separator.frame(height: 1) }
}

struct SettingsHint: View {
    let key: String
    init(_ key: String) { self.key = key }
    var body: some View {
        Text(aiReadingLabel(key)).font(.system(size: 12)).lineSpacing(2)
            .foregroundStyle(LyraReaderTheme.textSecondary).fixedSize(horizontal: false, vertical: true)
    }
}

@MainActor private final class SettingsWindowChrome {
    weak var window: NSWindow?
}

private struct SettingsWindowProbe: NSViewRepresentable {
    let chrome: SettingsWindowChrome
    func makeNSView(context: Context) -> Probe { Probe() }
    func updateNSView(_ view: Probe, context: Context) {
        view.chrome = chrome
        view.configure()
    }
    final class Probe: NSView {
        weak var chrome: SettingsWindowChrome?
        override func hitTest(_ point: NSPoint) -> NSView? { nil }
        override func viewDidMoveToWindow() {
            super.viewDidMoveToWindow()
            configure()
        }
        func configure() {
            guard let window else { return }
            chrome?.window = window
            window.titleVisibility = .hidden
            window.titlebarAppearsTransparent = true
            window.titlebarSeparatorStyle = .none
            for kind in [NSWindow.ButtonType.closeButton, .miniaturizeButton, .zoomButton] {
                window.standardWindowButton(kind)?.isHidden = true
            }
        }
    }
}
