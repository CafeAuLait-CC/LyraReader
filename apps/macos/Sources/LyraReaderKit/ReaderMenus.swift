import AppKit
import SwiftUI

/// The link between the two visible tabs is also the split's command button.
struct SplitTabMenu: View {
    let session: ReaderSession

    var body: some View {
        LyraReaderMenu(title: "Split View", items: [
            .init("Swap", icon: "arrow.left.arrow.right", shortcut: "⌃⌘\\",
                  action: session.swapSplitPanes),
            .init("Unsplit", icon: "rectangle", shortcut: "⇧⌘\\",
                  action: session.closeSplit)
        ], leading: true) {
            Image(systemName: "link")
                .font(.system(size: 11, weight: .semibold))
                .foregroundStyle(LyraReaderTheme.accent)
                .rotationEffect(.degrees(45))
                .frame(width: 26, height: 19)
                .background(LyraReaderTheme.toolbarBg, in: RoundedRectangle(cornerRadius: 6))
                .overlay {
                    RoundedRectangle(cornerRadius: 6)
                        .strokeBorder(LyraReaderTheme.accent.opacity(0.45))
                }
        }
    }
}

/// One menu per window, including Home and a two-document split.
struct ReaderMainMenu: View {
    @ObservedObject var state: AppState
    @ObservedObject private var recents = RecentDocumentStore.shared
    @Environment(\.openSettings) private var openSettings

    var body: some View {
        LyraReaderMenu(title: "Lyra menu", items: commands, leading: true) {
            ReadingGlasses().stroke(LyraReaderTheme.accent, lineWidth: 1.5)
                .frame(width: 24, height: 12)
        }
        .padding(.leading, 6)
    }

    private var commands: [LyraReaderMenuItem] {
        [
            .init("Open File…", icon: "folder", shortcut: "⌘O") { state.showFileImporter = true },
            .init("Open Recent", icon: "clock", submenu: recentItems),
            .separator("preferences"),
            .init("Settings…", icon: "gearshape", shortcut: "⌘,") { openSettings() },
            .init("About LyraReader", icon: "info.circle") { NSApp.orderFrontStandardAboutPanel(nil) },
            .separator("quit"),
            .init("Quit LyraReader", icon: "power", shortcut: "⌘Q") { NSApp.terminate(nil) }
        ]
    }

    private var recentItems: [LyraReaderMenuItem] {
        let entries = recents.entries.prefix(15)
        let names = Dictionary(grouping: entries, by: { $0.url.lastPathComponent })
        return entries.map { entry in
            let url = entry.url
            let duplicate = (names[url.lastPathComponent]?.count ?? 0) > 1
            let name = duplicate ? url.deletingLastPathComponent().lastPathComponent + "/" + url.lastPathComponent : url.lastPathComponent
            var item = LyraReaderMenuItem(name, icon: "doc", help: url.path) {
                if let index = state.tabs.firstIndex(where: { $0.url.standardizedFileURL == url.standardizedFileURL }) {
                    state.selectTab(index)
                } else if let session = state.readerSession {
                    let opener = session.state === state ? session.opener : session.split?.secondaryOpener
                    _ = opener?.openDocuments([url])
                }
            }
            item.id = url.absoluteString
            return item
        }
    }
}

/// The two round rims and arched bridge of Lyra’s glasses, seen straight on.
private struct ReadingGlasses: Shape {
    func path(in rect: CGRect) -> Path {
        let diameter = min(rect.height - 2, rect.width * 0.38)
        let left = CGRect(x: rect.minX + 1, y: rect.midY - diameter / 2, width: diameter, height: diameter)
        let right = left.offsetBy(dx: rect.width - diameter - 2, dy: 0)
        var path = Path()
        path.addEllipse(in: left)
        path.addEllipse(in: right)
        path.move(to: CGPoint(x: left.maxX, y: rect.midY))
        path.addQuadCurve(to: CGPoint(x: right.minX, y: rect.midY),
                          control: CGPoint(x: rect.midX, y: rect.midY - 2.8))
        return path
    }
}

struct ReaderViewSettings: View {
    @ObservedObject var state: AppState
    @State private var presented = false
    @State private var readingText = false

    var body: some View {
        Button { presented.toggle() } label: {
            HStack(spacing: 5) {
                Image(systemName: "book")
                Image(systemName: "chevron.down").font(.system(size: 8, weight: .semibold))
            }.padding(.horizontal, 4)
        }
        .lyraToolStyle(selected: presented)
        .help("View settings").accessibilityLabel("View settings")
        .popover(isPresented: $presented, arrowEdge: .bottom) {
            ReaderViewOptions(state: state, presented: $presented, readingText: $readingText)
        }
        .sheet(isPresented: $readingText) {
            PageTextSheet(state: state, page: max(0, state.currentPage - 1))
        }
    }
}

struct ReaderViewOptions: View {
    @ObservedObject var state: AppState
    @ObservedObject private var appearance = ReadingAppearanceStore.shared
    @Binding var presented: Bool
    @Binding var readingText: Bool

    var body: some View {
        VStack(alignment: .leading, spacing: 10) {
            heading("Page layout")
            HStack(spacing: 6) {
                tile("Single", selected: !state.pageOverviewVisible && state.layoutMode == .continuous) {
                    Image(systemName: "doc")
                } action: { layout(.continuous) }
                tile("Facing", selected: !state.pageOverviewVisible && state.layoutMode == .facing) {
                    Image(systemName: "book")
                } action: { layout(.facing) }
                tile("Overview", selected: state.pageOverviewVisible) {
                    Image(systemName: "square.grid.2x2")
                } action: { presented = false; state.pageOverviewVisible.toggle() }
            }
            .disabled(state.document == nil)
            command("Continuous Scrolling", icon: "rectangle.split.1x2", checked: state.continuousScrolling) {
                state.setContinuousScrolling(!state.continuousScrolling)
            }
            .disabled(state.document == nil)
            Divider()
            heading("Paper appearance")
            HStack(spacing: 6) {
                ForEach(PaperAppearance.allCases) { mode in
                    tile(mode.shortLabel, selected: appearance.mode == mode) {
                        Text("Aa").font(.system(size: 15, design: .serif))
                            .foregroundStyle(mode == .night ? Color.white : .black)
                            .frame(width: 36, height: 21)
                            .background(mode.sampleColor, in: RoundedRectangle(cornerRadius: 4))
                            .overlay(RoundedRectangle(cornerRadius: 4).stroke(LyraReaderTheme.controlBorder.opacity(0.6)))
                    } action: { appearance.mode = mode }
                    .help(mode.title)
                }
            }
            Divider()
            command("Focus Mode", icon: "viewfinder", shortcut: "⇧⌘F") { state.toggleFocusReadingMode() }
                .disabled(!state.canToggleFocusReadingMode)
            command("Read Page Text", icon: "text.alignleft") { readingText = true }
                .disabled(state.document == nil || state.pageOverviewVisible)
            command(state.readerSession?.window?.styleMask.contains(.fullScreen) == true ? "Exit Full Screen" : "Full Screen",
                    icon: "arrow.up.left.and.arrow.down.right") { state.readerSession?.window?.toggleFullScreen(nil) }
        }
        .padding(14).frame(width: 350)
        .foregroundStyle(LyraReaderTheme.textPrimary).background(LyraReaderTheme.menuBg)
    }

    private func layout(_ mode: ReaderLayoutMode) {
        state.pageOverviewVisible = false
        state.setLayoutMode(mode)
    }

    private func heading(_ title: String) -> some View {
        Text(title).font(.system(size: 12, weight: .semibold)).foregroundStyle(LyraReaderTheme.textSecondary)
    }

    private func tile<Content: View>(_ title: String, selected: Bool, @ViewBuilder icon: () -> Content,
                                     action: @escaping () -> Void) -> some View {
        Button(action: action) {
            VStack(spacing: 4) {
                icon().font(.system(size: 16)).frame(height: 22)
                Text(title).font(.system(size: 12)).lineLimit(1).minimumScaleFactor(0.9).padding(.horizontal, 4)
            }
            .frame(maxWidth: .infinity, minHeight: 56)
            .background(selected ? LyraReaderTheme.accentSoft : .clear, in: RoundedRectangle(cornerRadius: 7))
            .overlay(RoundedRectangle(cornerRadius: 7).stroke(selected ? LyraReaderTheme.accentBorder : LyraReaderTheme.border))
            .foregroundStyle(selected ? LyraReaderTheme.selectedFg : LyraReaderTheme.textPrimary)
            .contentShape(Rectangle())
        }
        .buttonStyle(.plain).accessibilityLabel(title).accessibilityAddTraits(selected ? .isSelected : [])
    }

    private func command(_ title: String, icon: String, shortcut: String = "", checked: Bool? = nil, action: @escaping () -> Void) -> some View {
        Button {
            presented = false
            DispatchQueue.main.async { action() }
        } label: {
            HStack(spacing: 9) {
                Image(systemName: icon).frame(width: 19)
                Text(title).font(.system(size: 13))
                Spacer()
                if checked == true { Image(systemName: "checkmark").font(.system(size: 12, weight: .medium)) }
                Text(shortcut).font(.system(size: 12)).foregroundStyle(LyraReaderTheme.textSecondary)
            }.padding(.horizontal, 5)
        }.lyraToolStyle().accessibilityAddTraits(checked == true ? .isSelected : [])
    }
}

private extension PaperAppearance {
    var shortLabel: String {
        switch self {
        case .original: "Original"
        case .warm: "Warm"
        case .night: "Night"
        case .nightWhite: "Night White"
        }
    }

    var sampleColor: Color {
        switch self {
        case .original, .nightWhite: .white
        case .warm: Color(red: 0.99, green: 0.96, blue: 0.89)
        case .night: Color(red: 0.14, green: 0.13, blue: 0.12)
        }
    }
}

private struct PageTextSheet: View {
    let state: AppState
    let page: Int
    @Environment(\.dismiss) private var dismiss
    @State private var text: String?

    var body: some View {
        VStack(alignment: .leading) {
            HStack {
                Text("Page \(page + 1)").font(.headline)
                Spacer()
                Button("Done") { dismiss() }.keyboardShortcut(.cancelAction)
            }
            Divider()
            if let text {
                ScrollView {
                    Text(verbatim: text).textSelection(.enabled).lineSpacing(5)
                        .frame(maxWidth: .infinity, alignment: .leading)
                }
            } else { ProgressView() }
        }
        .padding(18).frame(width: 500, height: 460)
        .task {
            let result = try? await state.engine.textPage(page)
            text = result?.text.nonEmpty ?? "No readable text on this page."
        }
    }
}
