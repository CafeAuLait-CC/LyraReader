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
    let secondaryAssistant: AIAssistantModel?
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
        secondaryAssistant = secondaryState.map { _ in AIAssistantModel() }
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
public struct ReaderSplitRoot: View {
    /// Observed for the split state only. The primary state is observed inside ``ReaderWindow``;
    /// re-rendering this root on every scroll would rebuild both panes' outer trees.
    @ObservedObject private var session: ReaderSession
    @State private var hoveringDivider = false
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
        VStack(spacing: 0) {
            SplitHeader(session: session, primary: session.state,
                        secondary: split.secondaryState ?? session.state, split: split)
            HStack(spacing: 0) {
                splitColumns(split)
                if split.mode == .document {
                    ReaderInspectorPanels(state: session.commandState)
                        .id(session.activeSplitPane)
                }
            }
        }
        .frame(minWidth: split.plan.minimumContentWidth, minHeight: 600)
        .background {
            if let secondary = split.secondaryState {
                SplitDocumentEditedReporter(primary: session.state, secondary: secondary)
            }
        }
    }

    private func splitColumns(_ split: ReaderSplitState) -> some View {
        GeometryReader { proxy in
            let total = proxy.size.width
            let first = split.plan.primaryWidth(in: total, fraction: session.splitFraction)
            let swapped = session.splitPanesSwapped
            let left = swapped ? total - first - split.plan.dividerWidth : first
            HStack(spacing: 0) {
                if swapped {
                    secondaryDocumentPane(split)
                } else {
                    primaryDocumentPane(split, first: first)
                }
                Rectangle().fill(LyraReaderTheme.controlBorder)
                    .frame(width: split.plan.dividerWidth)
                    .background(ReaderSplitDividerMarker())
                if swapped {
                    primaryDocumentPane(split, first: first)
                } else if split.mode == .lyra {
                    lyraPane()
                } else {
                    secondaryDocumentPane(split)
                }
            }
            .overlay(alignment: .leading) {
                SplitResizeHandle(
                    onDrag: { x in
                        session.resizeSplit(primaryWidth: swapped ? total - x - split.plan.dividerWidth : x,
                                            windowWidth: total)
                    },
                    onReset: { session.resetSplitRatio() }
                )
                .frame(width: 11).frame(maxHeight: .infinity)
                .background {
                    if hoveringDivider {
                        LyraReaderTheme.accent.frame(width: 3).allowsHitTesting(false)
                    }
                }
                .onHover { hoveringDivider = $0 }
                .offset(x: left - 5)
            }
            .task(id: [first, total]) {
                // Coalesce live resize events and wait for both viewports to report.
                do { try await Task.sleep(for: .milliseconds(120)) } catch { return }
                session.fitSplitColumns()
            }
        }
    }

    private func primaryDocumentPane(_ split: ReaderSplitState, first: CGFloat) -> some View {
        ReaderWindow(
            state: session.state, opener: session.opener, previewPanels: session.previewPanels,
            integratesTitlebar: split.mode == .lyra, aiAssistant: aiAssistant, minimumContentWidth: 0,
            suppressesAssistantDrawer: split.mode == .lyra, showsMainToolbar: false,
            reportsWindowEdited: split.mode == .lyra
        )
        .frame(width: first)
        .background(ReaderSplitPaneMarker(label: "Primary reading pane", value: nil,
                                          onActivate: { session.activateSplitPane(.primary) }))
    }

    @ViewBuilder
    private func secondaryDocumentPane(_ split: ReaderSplitState) -> some View {
        if let state = split.secondaryState, let opener = split.secondaryOpener {
            ReaderWindow(
                state: state, opener: opener, previewPanels: split.secondaryPreviewPanels ?? .shared,
                aiAssistant: split.secondaryAssistant, minimumContentWidth: 0, showsMainToolbar: false, reportsWindowEdited: false
            )
            .frame(maxWidth: .infinity, maxHeight: .infinity)
            .background(ReaderSplitPaneMarker(label: "Secondary reading pane", value: nil,
                                              onActivate: { session.activateSplitPane(.secondary) }))
        }
    }

    private func lyraPane() -> some View {
        AIAssistantSplitPane(state: session.state, model: aiAssistant,
                             onClose: { session.closeSplit() })
            .frame(maxWidth: .infinity, maxHeight: .infinity)
            .background(ReaderSplitPaneMarker(label: "Lyra split pane", value: nil, onActivate: nil))
    }
}

/// The header owns all three rows, so the divider and both viewports always
/// begin on the same baseline. Only the document receiving commands changes.
private struct SplitHeader: View {
    @ObservedObject var session: ReaderSession
    @ObservedObject var primary: AppState
    @ObservedObject var secondary: AppState
    let split: ReaderSplitState

    var body: some View {
        let active = session.commandState
        let model = active === primary ? session.aiAssistant : split.secondaryAssistant ?? session.aiAssistant
        if !primary.focusReadingMode && !secondary.focusReadingMode {
            HStack(spacing: 0) {
                ReaderMainMenu(state: active)
                // Home or an empty pane has no paired tab edge to host the menu.
                if split.mode == .document && (primary.activeTabID == nil || secondary.activeTabID == nil) {
                    SplitTabMenu(session: session)
                }
                TabStrip(state: primary, partner: split.secondaryState,
                         paneActive: active === primary, swapped: session.splitPanesSwapped)
            }
            .padding(.leading, TabRowLayout.tabStripLeadingInset)
            .background(LyraReaderTheme.tabbarBg)
            .background(ReaderChromeMarkerHost(kind: .tabStrip))

            ReaderToolbar(state: active, centersInWindow: true)
                .background(ReaderChromeMarkerHost(kind: .toolbar))
                .id(session.activeSplitPane)
            ReaderSecondaryToolbarTransition(isVisible: active.secondaryToolbarVisible) {
                ReaderSecondaryToolbar(state: active, model: model)
            }
            .background(ReaderChromeMarkerHost(kind: .secondaryRowSlot))
            .animation(ReaderMotion.secondaryRowAnimation, value: active.secondaryToolbarVisible)
            .task(id: [primary.document?.id, secondary.document?.id]) {
                // A newly selected tab may have a different paper width.
                do { try await Task.sleep(for: .milliseconds(120)) } catch { return }
                session.fitSplitColumns()
            }
            .onChange(of: active.splitTools) { _, tools in
                guard split.mode == .document, active.document != nil, !active.pageOverviewVisible else { return }
                let other = active === primary ? secondary : primary
                other.applySplitTools(tools)
            }
        }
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

/// The visual divider is one point. A wider transparent target keeps dragging
/// easy without adding a column of controls between the pages.
private struct SplitResizeHandle: NSViewRepresentable {
    let onDrag: (CGFloat) -> Void
    let onReset: () -> Void

    func makeNSView(context: Context) -> Handle {
        let view = Handle()
        view.setAccessibilityElement(true)
        view.setAccessibilityRole(.splitter)
        view.setAccessibilityLabel(aiReadingLabel("Resize split"))
        return view
    }
    func updateNSView(_ view: Handle, context: Context) {
        view.onDrag = onDrag
        view.onReset = onReset
    }

    final class Handle: NSView {
        var onDrag: ((CGFloat) -> Void)?
        var onReset: (() -> Void)?
        private var offset: CGFloat = 0

        // Leave the left pane's scroll thumb fully draggable. Its outer edge
        // stops two points before the rule, inside the splitter's 11 pt hit area.
        override func hitTest(_ point: NSPoint) -> NSView? {
            guard convert(point, from: superview).x >= bounds.midX - 2.5 else { return nil }
            return super.hitTest(point)
        }
        override func acceptsFirstMouse(for event: NSEvent?) -> Bool { true }
        override func accessibilityPerformIncrement() -> Bool { adjust(16) }
        override func accessibilityPerformDecrement() -> Bool { adjust(-16) }
        private func adjust(_ delta: CGFloat) -> Bool {
            onDrag?(convert(NSPoint(x: bounds.midX, y: 0), to: nil).x - 0.5 + delta)
            return true
        }
        override func resetCursorRects() {
            addCursorRect(bounds, cursor: .resizeLeftRight)
        }
        override var mouseDownCanMoveWindow: Bool { false }
        override func mouseDown(with event: NSEvent) {
            offset = event.locationInWindow.x - convert(NSPoint(x: bounds.midX, y: 0), to: nil).x
            if event.clickCount == 2 { onReset?() }
        }
        override func mouseDragged(with event: NSEvent) {
            onDrag?(event.locationInWindow.x - offset - 0.5)
        }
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
            workspaceRow(icons: true, titles: true)
            workspaceRow(icons: false, titles: true)
            workspaceRow(icons: true, titles: false)
        }
        .padding(.horizontal, 8)
        .frame(height: TabRowLayout.height)
        .background(LyraReaderTheme.tabbarBg)
        .overlay(alignment: .bottom) {
            LyraReaderTheme.separator.frame(height: 1)
        }
    }

    private func workspaceRow(icons: Bool, titles: Bool) -> some View {
        HStack(spacing: 2) {
            LyraAIIcon()
                .frame(width: 20, height: 20)
                .padding(.horizontal, 4)
                .accessibilityHidden(true)
            ForEach(AIAssistantTab.allCases) { tab in
                let selected = model.selectedTab == tab
                let title = aiReadingLabel(tab.title)
                Button { model.selectedTab = tab } label: {
                    HStack(spacing: 5) {
                        if icons { Image(systemName: tab.icon) }
                        if titles { Text(title) }
                    }
                    .font(.system(size: 13, weight: selected ? .semibold : .regular))
                    .foregroundStyle(selected ? LyraReaderTheme.textPrimary : LyraReaderTheme.textSecondary)
                    .fixedSize()
                    .padding(.horizontal, 9)
                    .frame(height: TabRowLayout.height)
                    .contentShape(Rectangle())
                    .overlay(alignment: .bottom) {
                        if selected { LyraReaderTheme.accent.frame(height: 2) }
                    }
                }
                .buttonStyle(.plain)
                .help(title).accessibilityLabel(title)
                .accessibilityAddTraits(selected ? .isSelected : [])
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
            .help(aiReadingLabel("Close split"))
            .accessibilityLabel(aiReadingLabel("Close split"))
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

/// Reports the visible divider width independently of its wider pointer target.
public final class ReaderSplitDividerMarkerView: NSView {
    public override func hitTest(_ point: NSPoint) -> NSView? { nil }
}

private struct ReaderSplitDividerMarker: NSViewRepresentable {
    func makeNSView(context: Context) -> ReaderSplitDividerMarkerView {
        ReaderSplitDividerMarkerView(frame: .zero)
    }
    func updateNSView(_ nsView: ReaderSplitDividerMarkerView, context: Context) {}
}
