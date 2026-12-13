import AppKit
import SwiftUI

/// The split a window currently shows: which second surface, how wide it is, and the state that
/// surface owns.
///
/// **Why the second document is a second `AppState`.** An `AppState` owns exactly one engine and
/// one open document (`Engine.swift`, `RustEngine.document`), plus its own tabs, scroll, zoom,
/// annotations and tile cache. Two different documents on screen at once therefore need two of
/// them, for the same reason two windows already do (``ReaderSession``): the expensive
/// process-wide floors — PDFium's lock, the wgpu device, AppKit — stay shared. Reusing the
/// primary engine would mean switching its one open document back and forth, which is exactly the
/// shared-session bug the per-window sessions fixed.
///
/// The Lyra mode has no second `AppState` at all: it hosts the window's existing
/// `AIAssistantModel`, so opening, closing and re-splitting never discards a draft, an answer or
/// the selected workspace.
@MainActor
public struct ReaderSplitState {
    public let mode: ReaderSplitMode
    public let plan: ReaderSplitGeometry.Plan
    /// The second document's state, or `nil` in Lyra mode.
    public let secondaryState: AppState?
    /// The second document's open coordinator, so files dropped on its canvas and the split's
    /// own chooser use the same open path as every other document.
    public let secondaryOpener: DocumentOpenCoordinator?
    /// The second pane's floating reference panel. Separate from the primary's: a preview opened
    /// on one page must not move or close the other pane's.
    public let secondaryPreviewPanels: ReferencePreviewPanelController?

    public init(mode: ReaderSplitMode, plan: ReaderSplitGeometry.Plan,
                secondaryState: AppState? = nil,
                secondaryOpener: DocumentOpenCoordinator? = nil,
                secondaryPreviewPanels: ReferencePreviewPanelController? = nil) {
        self.mode = mode
        self.plan = plan
        self.secondaryState = secondaryState
        self.secondaryOpener = secondaryOpener
        self.secondaryPreviewPanels = secondaryPreviewPanels
    }
}

/// Which document pane the reading commands act on. The Lyra pane is not a document pane: while
/// it is open, commands keep acting on the document side the reader last used.
public enum ReaderSplitPane: String, Equatable, Sendable {
    case primary
    case secondary
}

/// The window's content root: the ordinary single reader, or two panes with a split divider.
///
/// The primary pane is the unchanged ``ReaderWindow``. The second surface is either a second
/// ``ReaderWindow`` (its own session state, compact header, tab strip and canvas) or
/// ``AIAssistantSplitPane``, which hosts the same `AIAssistantRightPanelContent` the right-hand
/// drawer uses. Nothing in the AI pipeline is reimplemented here.
public struct ReaderSplitRoot: View {
    /// Observed for the split state only. The primary state is observed inside ``ReaderWindow``;
    /// re-rendering this root on every scroll would rebuild both panes' outer trees.
    @ObservedObject private var session: ReaderSession
    /// The session's assistant, shared by the primary reader and the Lyra pane. A plain
    /// reference, not a `@StateObject`: this root must not re-render on every streamed token.
    /// ``ReaderWindow`` observes it internally, exactly as it did before the split existed.
    private var aiAssistant: AIAssistantModel { session.aiAssistant }

    public init(session: ReaderSession) {
        self.session = session
    }

    public var body: some View {
        Group {
            if let split = session.split {
                splitBody(split)
            } else {
                singleBody
            }
        }
    }

    /// The unchanged reader. The assistant is passed in, so the model's lifetime is the window's,
    /// exactly as it was when this view was created inside ``ReaderWindow``.
    private var singleBody: some View {
        ReaderWindow(
            state: session.state,
            opener: session.opener,
            previewPanels: session.previewPanels,
            integratesTitlebar: true,
            aiAssistant: aiAssistant
        )
    }

    private func splitBody(_ split: ReaderSplitState) -> some View {
        HStack(spacing: 0) {
            switch split.mode {
            case .document:
                if session.splitPanesSwapped {
                    secondaryDocumentPane(split, integratesTitlebar: true)
                    divider(split)
                    primaryDocumentPane(split, integratesTitlebar: false)
                } else {
                    primaryDocumentPane(split, integratesTitlebar: true)
                    divider(split)
                    secondaryDocumentPane(split, integratesTitlebar: false)
                }
            case .lyra:
                primaryDocumentPane(split, integratesTitlebar: true, suppressesAssistantDrawer: true)
                divider(split)
                lyraPane()
            }
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .leading)
        .background {
            if split.mode == .document, let secondary = split.secondaryState {
                SplitDocumentEditedReporter(primary: session.state, secondary: secondary)
            }
        }
    }

    /// The primary pane keeps the exact width the window had before the split. The frame is
    /// applied *outside* ``ReaderWindow`` so its own tabs, sidebar, drawers and canvas see the
    /// same width they saw before; the second pane takes the remaining room.
    private func primaryDocumentPane(_ split: ReaderSplitState, integratesTitlebar: Bool,
                                     suppressesAssistantDrawer: Bool = false) -> some View {
        ReaderWindow(
            state: session.state,
            opener: session.opener,
            previewPanels: session.previewPanels,
            integratesTitlebar: integratesTitlebar,
            aiAssistant: aiAssistant,
            minimumContentWidth: 0,
            suppressesAssistantDrawer: suppressesAssistantDrawer,
            // In a document split the combined reporter below owns the window's edited dot; in
            // Lyra mode this primary reader is the only document.
            reportsWindowEdited: split.mode != .document
        )
        .frame(width: split.plan.primaryWidth)
        .background(ReaderSplitPaneMarker(label: "Primary reading pane", value: nil,
                                          onActivate: { session.activateSplitPane(.primary) }))
    }

    private func secondaryDocumentPane(_ split: ReaderSplitState,
                                       integratesTitlebar: Bool) -> some View {
        Group {
            if let secondaryState = split.secondaryState,
               let secondaryOpener = split.secondaryOpener {
                ReaderWindow(
                    state: secondaryState,
                    opener: secondaryOpener,
                    previewPanels: split.secondaryPreviewPanels ?? .shared,
                    integratesTitlebar: integratesTitlebar,
                    minimumContentWidth: ReaderSplitGeometry.minimumDocumentPaneWidth,
                    showsMainToolbar: false,
                    reportsWindowEdited: false
                )
            } else {
                Color.clear
            }
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity)
        .background(ReaderSplitPaneMarker(label: "Secondary reading pane", value: nil,
                                          onActivate: { session.activateSplitPane(.secondary) }))
    }

    private func lyraPane() -> some View {
        AIAssistantSplitPane(state: session.state, model: aiAssistant,
                             onClose: { session.closeSplit() })
            .frame(minWidth: ReaderSplitGeometry.minimumLyraPaneWidth,
                   maxWidth: .infinity, maxHeight: .infinity)
            .background(ReaderSplitPaneMarker(label: "Lyra split pane", value: nil,
                                              onActivate: nil))
    }

    private func divider(_ split: ReaderSplitState) -> some View {
        ReaderSplitDivider(
            canSwap: split.mode == .document,
            onSwap: { session.swapSplitPanes() },
            onClose: { session.closeSplit() }
        )
    }
}

/// The two panes' edited dot, combined into the one window state AppKit can show.
///
/// Each ``ReaderWindow`` normally reports its own `isDocumentEdited`; with two of them in one
/// window the last writer would win and a clean pane could hide the other's unsaved changes.
/// In a document split both panes stop reporting and this view owns the window's dot.
private struct SplitDocumentEditedReporter: View {
    @ObservedObject var primary: AppState
    @ObservedObject var secondary: AppState

    private var isEdited: Bool {
        primary.tabs.indices.contains { primary.tabHasUnsavedChanges($0) }
            || secondary.tabs.indices.contains { secondary.tabHasUnsavedChanges($0) }
    }

    var body: some View {
        DocumentEditedReporter(isEdited: isEdited)
    }
}

/// The clear seam between the panes, with the split's own controls at its top.
///
/// It is a real lane, not an overlay: it gets 22 pt of window width (included in the geometry
/// plan), draws two hairlines and keeps the swap/close buttons out of either pane's tab strip.
/// The lane itself is decorative; both buttons are labelled for VoiceOver.
private struct ReaderSplitDivider: View {
    let canSwap: Bool
    let onSwap: () -> Void
    let onClose: () -> Void

    var body: some View {
        VStack(spacing: 4) {
            if canSwap {
                ReaderSplitDividerButton(icon: "arrow.left.arrow.right",
                                         label: "Swap split panes",
                                         help: "Swap the two reading panes",
                                         action: onSwap)
            }
            ReaderSplitDividerButton(icon: "xmark",
                                     label: "Close split",
                                     help: "Close the split and return to one document",
                                     action: onClose)
            Rectangle()
                .fill(LyraReaderTheme.separator)
                .frame(width: 1)
                .frame(maxHeight: .infinity)
                .padding(.top, 4)
                .accessibilityHidden(true)
        }
        .padding(.top, 8)
        .padding(.bottom, 6)
        .frame(width: ReaderSplitGeometry.dividerWidth)
        .background(LyraReaderTheme.canvasBg)
        .overlay(alignment: .leading) {
            Rectangle().fill(LyraReaderTheme.separator).frame(width: 1)
                .accessibilityHidden(true)
        }
        .overlay(alignment: .trailing) {
            Rectangle().fill(LyraReaderTheme.separator).frame(width: 1)
                .accessibilityHidden(true)
        }
        .background(ReaderSplitDividerMarker())
    }
}

private struct ReaderSplitDividerButton: View {
    let icon: String
    let label: String
    let help: String
    let action: () -> Void
    @State private var hovered = false

    var body: some View {
        Button(action: action) {
            Image(systemName: icon)
                .font(.system(size: 10, weight: .semibold))
                .foregroundStyle(hovered ? LyraReaderTheme.accent : LyraReaderTheme.iconSecondary)
                .frame(width: 18, height: 18)
                .background(hovered ? LyraReaderTheme.hoverBg : .clear,
                            in: RoundedRectangle(cornerRadius: 4))
                .contentShape(RoundedRectangle(cornerRadius: 4))
        }
        .buttonStyle(.plain)
        .onHover { hovered = $0 }
        .help(help)
        .accessibilityLabel(label)
    }
}

/// The Lyra workspace at full height, beside the document.
///
/// The assistant itself is the existing ``AIAssistantRightPanelContent`` — chat, summary,
/// translation and reading notes all come from the same `AIAssistantModel`, `AIReadingModel` and
/// `AIReadingSidebar` the drawer uses. This view adds only the workspace picker and the split's
/// close control, so there is no second AI implementation to drift.
struct AIAssistantSplitPane: View {
    @ObservedObject var state: AppState
    @ObservedObject var model: AIAssistantModel
    let onClose: () -> Void

    var body: some View {
        VStack(spacing: 0) {
            workspaceBar
            AIAssistantRightPanelContent(
                state: state,
                model: model,
                isActive: true,
                showsCloseButton: false,
                hostedActive: true
            )
        }
        .background(LyraReaderTheme.panelBg)
        .accessibilityElement(children: .contain)
        .accessibilityLabel("Lyra split pane")
    }

    /// The workspace picker. It reuses `AIAssistantTab` — the same four workspaces the Lyra row
    /// switches — and changes only `selectedTab`; the assistant's document context, drafts and
    /// answer history stay untouched.
    private var workspaceBar: some View {
        ViewThatFits(in: .horizontal) {
            workspaceRow(labelled: true)
            workspaceRow(labelled: false)
        }
        .padding(.horizontal, 8)
        .frame(height: 40)
        .background(LyraReaderTheme.toolbarBg)
        .overlay(alignment: .bottom) {
            LyraReaderTheme.separator.frame(height: 1)
        }
    }

    private func workspaceRow(labelled: Bool) -> some View {
        HStack(spacing: 2) {
            LyraAIIcon()
                .frame(width: 20, height: 20)
                .padding(.horizontal, 4)
                .accessibilityHidden(true)
            ForEach(AIAssistantTab.allCases) { tab in
                Button { model.selectedTab = tab } label: {
                    if labelled {
                        ReaderToolbarLabel(title: tab.title, id: "split.lyra.\(tab.rawValue)") {
                            Image(systemName: tab.icon)
                        }
                    } else {
                        Image(systemName: tab.icon)
                    }
                }
                .lyraToolStyle(selected: model.selectedTab == tab)
                .help(tab.title)
                .accessibilityLabel(tab.title)
                .accessibilityValue(model.selectedTab == tab ? "Selected" : "")
            }
            Spacer(minLength: 2)
            Button(action: onClose) {
                Image(systemName: "xmark")
                    .font(.system(size: 11, weight: .semibold))
                    .foregroundStyle(LyraReaderTheme.iconSecondary)
                    .frame(width: 22, height: 22)
                    .contentShape(Rectangle())
            }
            .buttonStyle(.plain)
            .help("Close split")
            .accessibilityLabel("Close split")
        }
    }
}

/// A zero-size marker for the hosted checks: it says which workspace the pane is showing without
/// asking SwiftUI's lazy accessibility tree.
public final class AIAssistantSplitWorkspaceMarkerView: NSView {
    public private(set) var workspace = ""

    public func update(_ tab: AIAssistantTab) {
        workspace = tab.rawValue
        setAccessibilityLabel("Lyra split workspace")
        setAccessibilityValue(tab.rawValue)
    }

    public override func hitTest(_ point: NSPoint) -> NSView? { nil }
}

/// Reports the workspace the assistant content area is currently showing. Placed behind the
/// content in ``AIReadingSidebar``, it is the hosted checks' evidence that the pane switched
/// workspaces through the real sidebar rather than only changing a model property.
struct AIReadingWorkspaceMarker: NSViewRepresentable {
    let tab: AIAssistantTab

    func makeNSView(context: Context) -> AIAssistantSplitWorkspaceMarkerView {
        let view = AIAssistantSplitWorkspaceMarkerView(frame: .zero)
        view.update(tab)
        return view
    }

    func updateNSView(_ nsView: AIAssistantSplitWorkspaceMarkerView, context: Context) {
        nsView.update(tab)
    }
}

/// The compact header for a narrow second reader pane.
///
/// The full ``ReaderToolbar`` needs about 700 pt for its compact row; a split pane can legitimately
/// be 320 pt when the screen limits the window. Rather than clip the toolbar, the second pane
/// shows the reading controls that still make sense at that width — zoom and search — at exactly
/// the main toolbar's height, so the two canvases start on the same line.
struct ReaderCompactPaneHeader: View {
    /// The main toolbar's 32 pt controls plus its 7 pt vertical padding.
    static let height: CGFloat = 46

    @ObservedObject var state: AppState

    var body: some View {
        HStack(spacing: 0) {
            Button { state.zoomOut() } label: { Image(systemName: "minus") }
                .lyraToolStyle()
                .help("Zoom out (⌘−)")
                .accessibilityLabel("Zoom out")
            LyraReaderMenu(title: "Zoom", items: [
                LyraReaderMenuItem("Actual Size (100%)", icon: "1.magnifyingglass", shortcut: "⌘0") { state.zoomActual() },
                LyraReaderMenuItem("Fit Width", icon: "arrow.left.and.right", shortcut: "⌘9") { state.zoomFitWidth() },
                LyraReaderMenuItem("Fit Page", icon: "arrow.up.left.and.arrow.down.right", shortcut: "⇧⌘9") { state.zoomFitPage() },
                LyraReaderMenuItem("Zoom In", icon: "plus.magnifyingglass", shortcut: "⌘+") { state.zoomIn() },
                LyraReaderMenuItem("Zoom Out", icon: "minus.magnifyingglass", shortcut: "⌘−") { state.zoomOut() },
            ]) {
                HStack(spacing: 4) {
                    Text("\(state.zoomPercent)%").monospacedDigit().fixedSize()
                    Image(systemName: "chevron.down").font(.system(size: 8))
                }
                .font(.system(size: 12))
                .frame(minWidth: 52, minHeight: 32)
            }
            Button { state.zoomIn() } label: { Image(systemName: "plus") }
                .lyraToolStyle()
                .help("Zoom in (⌘+)")
                .accessibilityLabel("Zoom in")
            Spacer(minLength: 6)
            compactSearch
        }
        .padding(.horizontal, 10)
        .padding(.vertical, 7)
        .frame(height: Self.height)
        .background(LyraReaderTheme.toolbarBg)
        .overlay(alignment: .bottom) {
            LyraReaderTheme.separator.frame(height: 1)
        }
        .lyraToolStyle()
    }

    private var compactSearch: some View {
        HStack(spacing: 5) {
            Image(systemName: "magnifyingglass")
                .foregroundStyle(LyraReaderTheme.iconSecondary)
            TextField("Search", text: $state.searchQuery)
                .textFieldStyle(.plain)
                .font(.system(size: 12))
                .onSubmit {
                    state.pageOverviewVisible = false
                    state.runSearch()
                }
            if !state.searchQuery.isEmpty {
                Button { state.clearSearch() } label: {
                    Image(systemName: "xmark.circle.fill")
                        .font(.system(size: 12))
                        .foregroundStyle(LyraReaderTheme.iconSecondary)
                        .frame(width: 20, height: 24)
                        .contentShape(Rectangle())
                }
                .buttonStyle(.plain)
                .accessibilityLabel("Clear search")
                .help("Clear search")
            }
        }
        .padding(.leading, 9)
        .padding(.trailing, 5)
        .frame(minWidth: 96, maxWidth: 190, minHeight: 32, maxHeight: 32)
        .background(LyraReaderTheme.fieldBg, in: RoundedRectangle(cornerRadius: 6))
        .overlay(RoundedRectangle(cornerRadius: 6)
            .strokeBorder(LyraReaderTheme.controlBorder, lineWidth: 0.5))
    }
}

// MARK: - Hosted-check seams

/// A pane-sized marker for the native checks. It fills one pane's frame, never takes a hit, and
/// (on the two document panes) reports mouse-downs inside its frame so the reading commands can
/// follow the pane the reader clicked. It does not become first responder: focus stays wherever
/// the click actually landed.
public final class ReaderSplitPaneMarkerView: NSView {
    public private(set) var paneLabel = ""
    public var onActivate: (() -> Void)?
    private var activationMonitor: Any?

    public override func hitTest(_ point: NSPoint) -> NSView? { nil }

    public func configure(label: String, value: String?) {
        paneLabel = label
        setAccessibilityLabel(label)
        setAccessibilityValue(value)
    }

    public override func viewDidMoveToWindow() {
        super.viewDidMoveToWindow()
        installActivationMonitorIfNeeded()
    }

    public override func viewWillMove(toWindow newWindow: NSWindow?) {
        if newWindow == nil { removeActivationMonitor() }
        super.viewWillMove(toWindow: newWindow)
    }

    public func removeActivationMonitor() {
        if let activationMonitor {
            NSEvent.removeMonitor(activationMonitor)
            self.activationMonitor = nil
        }
    }

    func installActivationMonitorIfNeeded() {
        removeActivationMonitor()
        guard window != nil, onActivate != nil else { return }
        activationMonitor = NSEvent.addLocalMonitorForEvents(
            matching: [.leftMouseDown, .rightMouseDown]
        ) { [weak self] event in
            MainActor.assumeIsolated {
                guard let self, let window = self.window, event.window === window else { return }
                let point = self.convert(event.locationInWindow, from: nil)
                if self.bounds.contains(point) { self.onActivate?() }
            }
            return event
        }
    }
}

struct ReaderSplitPaneMarker: NSViewRepresentable {
    let label: String
    let value: String?
    let onActivate: (() -> Void)?

    func makeNSView(context: Context) -> ReaderSplitPaneMarkerView {
        let view = ReaderSplitPaneMarkerView(frame: .zero)
        view.onActivate = onActivate
        view.configure(label: label, value: value)
        return view
    }

    func updateNSView(_ nsView: ReaderSplitPaneMarkerView, context: Context) {
        nsView.onActivate = onActivate
        nsView.configure(label: label, value: value)
        nsView.installActivationMonitorIfNeeded()
    }

    static func dismantleNSView(_ view: ReaderSplitPaneMarkerView, coordinator: ()) {
        view.removeActivationMonitor()
    }
}

/// A pane-sized decorative marker for the divider lane (the lane itself has no accessibility
/// element; its two buttons are the labelled controls).
public final class ReaderSplitDividerMarkerView: NSView {
    public override func hitTest(_ point: NSPoint) -> NSView? { nil }
}

private struct ReaderSplitDividerMarker: NSViewRepresentable {
    func makeNSView(context: Context) -> ReaderSplitDividerMarkerView {
        ReaderSplitDividerMarkerView(frame: .zero)
    }
    func updateNSView(_ nsView: ReaderSplitDividerMarkerView, context: Context) {}
}
