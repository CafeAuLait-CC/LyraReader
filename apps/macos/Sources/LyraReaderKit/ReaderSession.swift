import AppKit
import Combine
import SwiftUI
import UniformTypeIdentifiers

/// One LyraReader window's own document session: its tabs, its current document, its reading position,
/// its zoom and its own engine.
///
/// **Why this type exists.** Before it, the application made exactly one `AppState` — in
/// `LyraReaderAppDelegate.init` (`DocumentOpening.swift`) — and handed that same object to
/// *every* window the scene makes (`LyraReaderApp.swift`: `ReaderWindow(state: appDelegate.state,
/// opener: appDelegate.opener)`). Two windows were therefore two views of one session: one `tabs`
/// array, one `document`, one `scrollYPt`, one `zoomPercent`, and one `PDFEngine` holding one
/// open `LyraReaderDocument` (`Engine.swift`, `RustEngine.document`). The reader's report — a PDF
/// dropped on the Dock icon opens a second window, and both windows then show the same tabs and
/// scroll together — is that ownership graph, not a rendering, sync or scroll bug. A test written
/// against the old graph fails on its first assertion: the scene's two windows are handed the
/// *identical* object (`delegate.state === delegate.state`).
///
/// The fix is ownership, not synchronisation. Everything a reader can change about "what this
/// window is showing" lives in this session and is reachable from no other window:
///
/// * `state` — `AppState`, which owns `document`, `tabs`, `activeTabIndex`, `scrollYPt`,
///   `zoomPercent`, the selection, search results, annotations, the tile cache, **and the
///   engine**;
/// * `opener` — the coordinator for documents that arrive from outside the window (the Dock,
///   Finder, `open -a`) and for files dropped on *this* window's canvas;
/// * `previewPanels` — the floating reference panel, which used to be a process-wide singleton
///   (`ReferencePreviewPanelController.shared`) that every window re-synced: with per-window state
///   the second window's update would close the first window's panel.
///
/// What stays process-wide is what *is* process-wide, and none of it is per-window state: the
/// PDFium library (a `OnceLock`, `crates/lyra-reader-pdfium/src/backend.rs`), the wgpu device
/// (`static GPU`, `crates/lyra-reader-ffi/src/lib.rs`), AppKit, and the window server. A second
/// engine therefore does **not** buy a second copy of that floor; what it costs is per-document
/// state, which a second independent window needs anyway (see the pull request's measurement).
@MainActor
public final class ReaderSession: ObservableObject, Identifiable {
    public let id = UUID()

    /// This window's view model: document, tabs, reading position, zoom, tile cache, engine.
    public let state: AppState

    /// This window's one assistant. It lives with the session, not inside the view branch that
    /// inserts or removes a split pane, so opening or closing a Lyra split never discards a
    /// draft, an answer or the selected workspace. The primary reader and the Lyra pane observe
    /// the same instance; a second *document* pane gets its own assistant through its own
    /// ``ReaderWindow``.
    public let aiAssistant: AIAssistantModel

    /// Documents this window should open — from the system (routed here by
    /// ``ReaderWindowRegistry``) and from files dropped on its own canvas.
    public let opener: DocumentOpenCoordinator

    /// The floating reference panel belonging to this window (see the type comment).
    public let previewPanels: ReferencePreviewPanelController

    /// The window AppKit put this session's view hierarchy in, once it has one.
    ///
    /// Weak: the window owns the view hierarchy, the session must not keep a closed window alive.
    public private(set) weak var window: NSWindow?

    /// Where sessions register themselves and external documents are routed.
    ///
    /// Weak so that a session never keeps the registry (and through it every other session) alive;
    /// the delegate owns the registry for the life of the process.
    private weak var registry: ReaderWindowRegistry?

    /// The order in which this session joined the registry — its window's creation order.
    ///
    /// The registry uses it to tell a window AppKit has just made for an open request from the
    /// windows that were already there (`ReaderWindowRegistry.receive(_:)`). Written by the
    /// registry on registration; nothing else reads it.
    var registrationOrdinal = 0

    // MARK: - Split reading

    /// The second surface beside this window's document, or `nil` when the window is not split.
    ///
    /// A split belongs to the window, not to a second session: the window keeps one registry
    /// entry, one titlebar, one close path and one focused-scene value, while the second document
    /// gets its own `AppState` (and so its own engine, tabs, scroll and zoom) inside this state.
    @Published public private(set) var split: ReaderSplitState?

    /// Whether the two document panes are drawn with the secondary on the left.
    @Published public private(set) var splitPanesSwapped = false

    /// Which document pane the reading commands act on. Set by a click inside a pane; the primary
    /// pane is active when a split opens and after one closes.
    @Published public private(set) var activeSplitPane: ReaderSplitPane = .primary

    /// Fraction belongs to the primary document, even when it moves to the right.
    @Published public private(set) var splitFraction: CGFloat = 0.5
    private var restoreSidebar = false
    private struct ColumnZoom {
        let documentID: UUID
        let original: Int
        var applied: Int
    }
    private var columnZooms: [ReaderSplitPane: ColumnZoom] = [:]

    /// Only follow the divider while the reader has not chosen another zoom.
    func fitSplitColumns(restoring: Bool = false) {
        guard let split else { return }
        for pane in [ReaderSplitPane.primary, .secondary] {
            guard let reader = pane == .primary ? state : split.secondaryState,
                  let id = reader.document?.id else { continue }
            var zoom = columnZooms[pane]
            if zoom?.documentID != id {
                guard !restoring else { continue }
                zoom = ColumnZoom(documentID: id, original: reader.zoomPercent, applied: reader.zoomPercent)
            }
            guard var zoom, zoom.applied == reader.zoomPercent else { continue }
            reader.fitSplitColumn(originalZoom: zoom.original, restoring: restoring)
            zoom.applied = reader.zoomPercent
            columnZooms[pane] = zoom
        }
        if restoring { columnZooms.removeAll() }
    }

    public func resetSplitRatio() {
        if let plan = split?.plan { splitFraction = plan.initialFraction }
    }

    public func resizeSplit(primaryWidth: CGFloat, windowWidth: CGFloat) {
        guard let plan = split?.plan, windowWidth >= plan.minimumContentWidth else { return }
        let usable = windowWidth - plan.dividerWidth
        let width = plan.primaryWidth(in: windowWidth, fraction: primaryWidth / usable)
        if splitFraction != width / usable { splitFraction = width / usable }
    }

    /// A sentence explaining a screen-clamped split, cleared when the split closes. The status
    /// line also carries it; this property is what the hosted checks assert without parsing UI
    /// copy.
    @Published public private(set) var splitNotice: String?

    /// The screen a split is planned against. `nil` in production, where the window's screen is
    /// used; the native checks inject narrow/wide frames so the geometry does not depend on the
    /// display the test happens to run on.
    public var splitScreenFrameOverride: CGRect?

    /// The full-screen state a split is planned against. `nil` in production.
    public var splitFullScreenOverride: Bool?

    private var readerKeyMonitor: Any?
    private var windowObservers: [NSObjectProtocol] = []
    private var titlebarLayout: ReaderTitlebarLayout?
    private var closeDelegate: ReaderWindowCloseDelegate?
    private lazy var externalDocumentMonitor = ExternalDocumentMonitor(state: state)

    /// `state` is injectable so the checks can drive a session against a known engine; the app
    /// leaves it out and gets a session with its own engine. `aiAssistant` is injectable for the
    /// same reason; the app leaves it out and gets the window's own isolated settings store.
    public init(state: AppState? = nil, registry: ReaderWindowRegistry,
                aiAssistant: AIAssistantModel? = nil) {
        self.state = state ?? AppState()
        self.opener = DocumentOpenCoordinator(state: self.state, registry: registry)
        self.previewPanels = ReferencePreviewPanelController()
        self.aiAssistant = aiAssistant ?? AIAssistantModel()
        self.registry = registry
    }

    /// Installs the app's "make another reader window" command into the registry.
    ///
    /// `ReaderWindowRoot` passes SwiftUI's `openWindow` here. The registry stays free of SwiftUI,
    /// and a check can substitute a closure that registers a session, so the new-window drop path
    /// is asserted against the real routing rule rather than against a screenshot.
    public func installNewWindowAction(_ action: @escaping () -> Void) {
        registry?.newWindow = action
    }

    /// Installs the window-moving halves of the tab drag.
    ///
    /// A drop outside every strip asks the app's registry for a new reader window and hands it the
    /// prepared tab; the registry completes the move when that window's session registers. A drop
    /// on another window's strip completes through ``TabMove`` and asks the registry to close the
    /// source window when its last tab left it.
    ///
    /// Both closures hold the *registry* weakly, not this session: every window installs the same
    /// actions, but the ones installed last are the ones the process-wide coordinator keeps. A
    /// session-owned closure would stop moving tabs as soon as that particular window closed; the
    /// registry lives for the app, so tab moves keep working from any remaining window.
    public func installTabDragActions() {
        guard let registry else { return }
        TabDragCoordinator.shared.tearOff = { [weak registry] transfer, source in
            guard let registry else { return false }
            return registry.requestNewWindow(moving: transfer, from: source)
        }
        TabDragCoordinator.shared.closeEmptiedSource = { [weak registry] source in
            registry?.closeWindowAfterTabMove(from: source)
        }
    }

    // MARK: - Split reading lifecycle

    /// The primary document's state plus, while a document split is open, the second pane's.
    ///
    /// The window close delegate and Quit's Save All ask this list, so a draft in either pane is
    /// offered for saving instead of the second pane being dropped silently with the window.
    public var windowCloseStates: [AppState] {
        if let secondary = split?.secondaryState { return [state, secondary] }
        return [state]
    }

    /// The state the focused-window commands act on: the pane the reader last clicked.
    ///
    /// The Lyra pane is not a document pane, so commands keep acting on the document side while
    /// it is open. The primary pane is active whenever the split opens or closes.
    public var commandState: AppState {
        if split?.mode == .document, activeSplitPane == .secondary,
           let secondary = split?.secondaryState {
            return secondary
        }
        return state
    }

    public var isSplit: Bool { split != nil }
    public var canSplitWithDocument: Bool { split == nil && state.document != nil }
    public var canSplitWithLyra: Bool { split == nil && state.document != nil }
    public var canSwapSplitPanes: Bool { split?.mode == .document }

    /// Asks for the second PDF and opens it in a document split. Cancelling changes nothing.
    public func presentSplitWithDocumentChooser() {
        guard canSplitWithDocument else { return }
        let panel = NSOpenPanel()
        panel.title = "Split with Document"
        panel.message = "Choose a PDF to read alongside this document. Drag the divider to resize the panes."
        panel.allowedContentTypes = [.pdf]
        panel.allowsMultipleSelection = false
        panel.canChooseDirectories = false
        if let url = state.document?.url {
            panel.directoryURL = url.deletingLastPathComponent()
        }
        guard panel.runModal() == .OK, let url = panel.url else { return }
        splitWithDocument(url)
    }

    /// Opens `url` in a second document pane beside the primary one.
    ///
    /// The document goes through the same validation and open funnel as every other document
    /// (``FileOpenPolicy`` and ``DocumentOpenCoordinator``), into the second pane's own state.
    /// The split is only committed after the document opened, so a refusal or an engine failure
    /// leaves the primary window exactly as it was.
    @discardableResult
    public func splitWithDocument(_ url: URL) -> Bool {
        enterSplit(mode: .document, documentURL: url)
    }

    /// Opens the Lyra workspace at full height beside the primary document.
    @discardableResult
    public func splitWithLyra() -> Bool {
        enterSplit(mode: .lyra, documentURL: nil)
    }

    /// Closes the split. A second pane with unsaved changes goes through the same per-tab
    /// confirmation as closing a window; cancelling keeps the split and the work.
    public func closeSplit() {
        guard let split else { return }
        guard let secondary = split.secondaryState else {
            finishClosingSplit()
            return
        }
        // `prepareWindowClose` opens the secondary pane's own confirmation dialog (that reader
        // window's `ReaderConfirmationModifier`) and calls the closure after save/discard. The
        // closure re-checks rather than closing at once, so several dirty tabs are each offered.
        let recheck: () -> Void = { [weak self] in self?.closeSplit() }
        guard secondary.prepareWindowClose(continueClosing: recheck) else { return }
        finishClosingSplit()
    }

    /// Swaps which document pane is drawn on the left. The two states (and so their documents,
    /// positions, zoom and tabs) are untouched; only the arrangement changes.
    public func swapSplitPanes() {
        guard split?.mode == .document else { return }
        splitPanesSwapped.toggle()
        state.statusMessage = splitPanesSwapped ? "Split panes swapped" : "Split panes restored"
    }

    /// The reader clicked a pane: reading commands follow that pane from now on. The click's own
    /// focus is left alone — this only records which state commands should use.
    public func activateSplitPane(_ pane: ReaderSplitPane) {
        guard let split, split.mode == .document else { return }
        guard activeSplitPane != pane else { return }
        activeSplitPane = pane
    }

    private func enterSplit(mode: ReaderSplitMode, documentURL: URL?) -> Bool {
        guard split == nil else {
            reportSplit("A split is already open. Close it before opening another.")
            return false
        }
        guard state.document != nil else {
            reportSplit("Open a document before splitting the window.")
            return false
        }
        guard let window else {
            reportSplit("This window isn’t ready to split yet. Try again in a moment.")
            return false
        }
        let isFullScreen = splitFullScreenOverride ?? window.styleMask.contains(.fullScreen)
        guard !isFullScreen else {
            reportSplit("Exit full screen to split the window.")
            return false
        }

        var validatedDocument: URL?
        if mode == .document {
            guard let documentURL,
                  let normalized = DocumentOpenCoordinator.normalizedFileURL(documentURL) else {
                reportSplit(FileOpenRefusal.notAFile.message(
                    for: documentURL ?? URL(fileURLWithPath: "/")))
                return false
            }
            if let refusal = FileOpenPolicy.refusal(for: normalized) {
                reportSplit(refusal.message(for: normalized))
                return false
            }
            validatedDocument = normalized
        }

        let contentWidth = window.contentView?.bounds.width ?? 0
        let availableWidth = splitAvailableContentWidth(for: window)
        let plan: ReaderSplitGeometry.Plan
        switch ReaderSplitGeometry.resolve(mode: mode, primaryWidth: contentWidth,
                                           availableWidth: availableWidth) {
        case .refused(let refusal):
            reportSplit(refusal.message)
            return false
        case .opened(let opened):
            plan = opened
        }

        var secondaryState: AppState?
        var secondaryOpener: DocumentOpenCoordinator?
        var secondaryPanels: ReferencePreviewPanelController?
        if let validatedDocument {
            let newState = AppState()
            newState.passwordWindow = window
            // A split pane is a reading surface, not another full editor: start lean so the
            // document gets the width the geometry plan reserved for it.
            newState.sidebarVisible = false
            newState.rightPanelVisible = false
            let newOpener = DocumentOpenCoordinator(state: newState, registry: registry)
            newOpener.markReady()
            let newPanels = ReferencePreviewPanelController()
            guard newOpener.openDocuments([validatedDocument]) == 1,
                  newState.document != nil else {
                let detail = newState.lastError.map { " \($0)" } ?? ""
                reportSplit("Couldn’t open “\(validatedDocument.lastPathComponent)” in the "
                            + "second pane.\(detail)")
                // A failed open may still have written a draft for the partial state.
                newState.flushPendingWrites()
                newPanels.close()
                return false
            }
            secondaryState = newState
            secondaryOpener = newOpener
            secondaryPanels = newPanels
        }

        let splitState = ReaderSplitState(
            mode: mode,
            plan: plan,
            secondaryState: secondaryState,
            secondaryOpener: secondaryOpener,
            secondaryPreviewPanels: secondaryPanels
        )
        splitFraction = plan.initialFraction
        restoreSidebar = state.sidebarVisible
        if restoreSidebar { setOutlineForSplit(false) }
        split = splitState
        splitPanesSwapped = false
        activeSplitPane = .primary
        splitNotice = plan.wasClamped
            ? "Both panes fit this screen. Drag the divider to adjust their widths."
            : nil
        applySplitWindowGeometry(plan, to: window)
        if let splitNotice {
            state.statusMessage = splitNotice
        } else if let validatedDocument {
            state.statusMessage = "Split with “\(validatedDocument.lastPathComponent)”"
        } else {
            state.statusMessage = "Lyra opened in the split pane"
        }
        traceSplit(mode: mode, plan: plan)
        return true
    }

    /// The outgoing reader must not animate its drawer while the replacement
    /// reader is measuring the same document in a different viewport.
    private func setOutlineForSplit(_ visible: Bool) {
        var transaction = Transaction()
        transaction.disablesAnimations = true
        withTransaction(transaction) { state.sidebarVisible = visible }
    }

    private func finishClosingSplit() {
        guard let split else { return }
        // Land the second pane's pending position and annotation drafts before its state (and
        // engine) goes away. Dirty tabs were already resolved through `prepareWindowClose`.
        fitSplitColumns(restoring: true)
        split.secondaryState?.flushPendingWrites()
        split.secondaryPreviewPanels?.close()
        self.split = nil
        splitPanesSwapped = false
        activeSplitPane = .primary
        splitNotice = nil
        if restoreSidebar { setOutlineForSplit(true) }
        restoreSidebar = false
        restoreSplitWindowGeometry(primaryWidth: split.plan.originalWidth)
        state.statusMessage = "Split closed"
        FileHandle.standardError.write(Data("lyra-reader-split: closed\n".utf8))
    }

    /// The window is going away: release the second pane without asking again (the close
    /// delegate's `windowShouldClose` already offered both panes' drafts).
    private func discardSplitForWindowClose() {
        guard let split else { return }
        fitSplitColumns(restoring: true)
        split.secondaryState?.flushPendingWrites()
        split.secondaryPreviewPanels?.close()
        self.split = nil
        splitPanesSwapped = false
        activeSplitPane = .primary
        splitNotice = nil
    }

    /// The screen width a split can use, in content points. The window's frame chrome (none for
    /// a standard titled window) is subtracted so the comparison is against content width.
    private func splitAvailableContentWidth(for window: NSWindow) -> CGFloat? {
        let visible = splitScreenFrameOverride
            ?? window.screen?.visibleFrame
            ?? NSScreen.main?.visibleFrame
        guard let visible else { return nil }
        let contentWidth = window.contentView?.bounds.width ?? window.frame.width
        let chrome = max(0, window.frame.width - contentWidth)
        return max(0, visible.width - chrome)
    }

    /// Grow up to the visible screen width. The split root enforces the minimum.
    private func applySplitWindowGeometry(_ plan: ReaderSplitGeometry.Plan, to window: NSWindow) {
        let contentHeight = window.contentView?.bounds.height ?? window.frame.height
        window.setContentSize(NSSize(width: plan.totalContentWidth, height: contentHeight))
        clampSplitWindowOrigin(window)
    }

    private func restoreSplitWindowGeometry(primaryWidth: CGFloat) {
        guard let window else { return }
        let contentHeight = window.contentView?.bounds.height ?? window.frame.height
        window.setContentSize(NSSize(width: primaryWidth, height: contentHeight))
        clampSplitWindowOrigin(window)
    }

    /// Keeps the window fully inside the screen horizontally after a programmatic resize. The
    /// window grows to the right; if its right edge would leave the screen it shifts left.
    private func clampSplitWindowOrigin(_ window: NSWindow) {
        let visible = splitScreenFrameOverride
            ?? window.screen?.visibleFrame
            ?? NSScreen.main?.visibleFrame
        guard let visible, window.frame.width > 0 else { return }
        var frame = window.frame
        if frame.width <= visible.width {
            frame.origin.x = min(max(frame.origin.x, visible.minX),
                                 visible.maxX - frame.width)
        } else {
            frame.origin.x = visible.minX
        }
        if abs(frame.origin.x - window.frame.origin.x) > 0.01 {
            window.setFrame(frame, display: true)
        }
    }

    private func reportSplit(_ message: String) {
        state.statusMessage = message
        state.lastError = message
        FileHandle.standardError.write(Data("lyra-reader-split: refused · \(message)\n".utf8))
    }

    private func traceSplit(mode: ReaderSplitMode, plan: ReaderSplitGeometry.Plan) {
        let clamped = plan.wasClamped ? " (clamped to the screen)" : ""
        let line = "lyra-reader-split: \(mode.rawValue) primary \(Int(plan.primaryWidth)) pt"
            + " + divider \(Int(plan.dividerWidth)) pt + second \(Int(plan.secondaryWidth)) pt"
            + "\(clamped)\n"
        FileHandle.standardError.write(Data(line.utf8))
    }

    // MARK: - Window lifecycle

    /// This session's window appeared (or changed). Called by the window's view host.
    ///
    /// Registration is idempotent on purpose: SwiftUI runs `onAppear` more than once for one
    /// window (measured: three times per window), so anything that counted appearances would
    /// create three sessions — three engines — per window.
    public func attach(window: NSWindow?) {
        guard let window else {
            // The view left its window. That is *not* a close: SwiftUI rebuilds a window's view
            // hierarchy (the same measurement: three passes for one window), so treating a nil
            // window as "the window is gone" would take a live window out of the registry — and
            // with it the place an external document should land — for the length of a rebuild.
            // `NSWindow.willCloseNotification`, below, is what says a window is really gone.
            return
        }
        externalDocumentMonitor.start()
        if window !== self.window {
            removeWindowObservers()
            self.window = window
            readerKeyMonitor = NSEvent.addLocalMonitorForEvents(matching: .keyDown) { [weak self] event in
                let consumed = MainActor.assumeIsolated { self?.consumeReaderKey(event) == true }
                return consumed ? nil : event
            }
            let delegate = ReaderWindowCloseDelegate(session: self, previous: window.delegate)
            closeDelegate = delegate
            window.delegate = delegate
            window.backgroundColor = LyraReaderTheme.titlebarColor
            window.titlebarAppearsTransparent = true
            window.titleVisibility = .hidden
            window.titlebarSeparatorStyle = .none
            if window.styleMask.contains(.fullSizeContentView) {
                // Window Server can drag the native titlebar independently of the tab's
                // AppKit input, even when mouseDownCanMoveWindow is false. Disable that
                // automatic path before interaction; the explicit titlebar drag view still
                // starts a system drag with performDrag(with:).
                window.isMovable = false
                titlebarLayout = ReaderTitlebarLayout(window: window)
            }
            let center = NotificationCenter.default
            windowObservers.append(center.addObserver(
                forName: NSWindow.didExitFullScreenNotification, object: window, queue: .main
            ) { [weak self] _ in
                MainActor.assumeIsolated { self?.titlebarLayout?.scheduleAlignment() }
            })
            windowObservers.append(center.addObserver(
                forName: NSWindow.didBecomeKeyNotification, object: window, queue: .main
            ) { [weak self] _ in
                MainActor.assumeIsolated {
                    self?.noteFocused()
                    self?.titlebarLayout?.scheduleAlignment()
                }
            })
            windowObservers.append(center.addObserver(
                forName: NSWindow.willCloseNotification, object: window, queue: .main
            ) { [weak self] _ in
                MainActor.assumeIsolated { self?.close() }
            })
        }
        // Registration can immediately drain a Finder delivery, including a locked PDF.
        state.passwordWindow = window
        state.openLaunchDocumentIfNeeded()
        register()
        if window.isKeyWindow { noteFocused() }
        // The window a held delivery is waiting for has just been identified — this is what turns
        // "a document arrived while a window was being made" into "that window has the document".
        registry?.sessionAttached(self)
    }

    /// Joins the registry as a window the reader can be shown documents in. Idempotent.
    public func register() {
        registry?.register(self)
    }

    /// AppKit made this session's window key: documents arriving from outside the app land here.
    public func noteFocused() {
        registry?.noteFocused(self)
    }

    /// This window is gone: forget its place in the registry and let its panel go.
    public func close() {
        externalDocumentMonitor.stop()
        registry?.unregister(self)
        previewPanels.close()
        discardSplitForWindowClose()
        removeWindowObservers()
        window = nil
    }

    private func removeWindowObservers() {
        if let readerKeyMonitor { NSEvent.removeMonitor(readerKeyMonitor) }
        readerKeyMonitor = nil
        for observer in windowObservers { NotificationCenter.default.removeObserver(observer) }
        windowObservers.removeAll()
        titlebarLayout = nil
        if let window, window.delegate === closeDelegate { window.delegate = closeDelegate?.previous }
        closeDelegate = nil
    }
}

@MainActor
private final class ReaderWindowCloseDelegate: NSObject, NSWindowDelegate {
    weak var session: ReaderSession?
    // NSObject's selector forwarding hooks are nonisolated; AppKit installs and invokes this
    // proxy on the window's main thread.
    nonisolated(unsafe) weak var previous: (any NSWindowDelegate)?
    init(session: ReaderSession, previous: (any NSWindowDelegate)?) {
        self.session = session
        self.previous = previous
    }
    func windowShouldClose(_ sender: NSWindow) -> Bool {
        if let session {
            for state in session.windowCloseStates {
                // Continue through `performClose` so a state with several dirty tabs is asked
                // until clean, exactly like the old single-document path.
                let continueClosing: () -> Void = { [weak sender] in sender?.performClose(nil) }
                guard state.prepareWindowClose(continueClosing: continueClosing) else {
                    return false
                }
            }
        }
        return previous?.windowShouldClose?(sender) ?? true
    }
    override func responds(to selector: Selector!) -> Bool {
        super.responds(to: selector) || previous?.responds(to: selector) == true
    }
    override func forwardingTarget(for selector: Selector!) -> Any? {
        if let delegate = previous, delegate.responds(to: selector) {
            return delegate
        }
        return super.forwardingTarget(for: selector)
    }
}

/// The scene's per-window root: it makes one ``ReaderSession`` per window and nothing else.
///
/// `@StateObject` is the whole mechanism behind "one session per window": SwiftUI gives every
/// window of a `WindowGroup` its own state storage, so the object below is built once per window
/// and survives that window's re-renders. The app entry point therefore contains no per-window
/// state at all — it cannot leak one window's session into another, because it never holds one.
public struct ReaderWindowRoot: View {
    @StateObject private var session: ReaderSession
    /// SwiftUI's command for making another window in this scene. Handed to the registry once the
    /// window exists, so a drop on the sidebar can ask for one without the registry knowing SwiftUI.
    @Environment(\.openWindow) private var openWindow

    public init(registry: ReaderWindowRegistry) {
        _session = StateObject(wrappedValue: ReaderSession(registry: registry))
    }

    public var body: some View {
        ReaderSplitRoot(session: session)
            .ignoresSafeArea(.container, edges: .top)
            // The reading commands (⌘O, ⌘←/→, ⌘G, zoom, sidebar) are app-wide menu items, so they
            // read the session of the *focused* window rather than a single global one.
            .focusedSceneValue(\.readerSession, session)
            // The pane the reader last clicked. A split's second document is a full state of its
            // own; the commands must act on the pane they are looking at, not always the left one.
            .focusedSceneObject(session.commandState)
            .background(ReaderWindowAttachment { session.attach(window: $0) })
            .onAppear {
                // `openWindow(id:)` is what makes a second, independent `ReaderSession` (and so a
                // second window in the registry). Every window installs the same action; it is
                // idempotent and always refers to this scene's WindowGroup.
                session.installNewWindowAction { openWindow(id: ReaderWindowRegistry.readerWindowID) }
                // A tab dragged out of any tab strip is torn off or moved through the registry.
                session.installTabDragActions()
            }
    }
}

/// The `ReaderSession` of the focused window, for `Commands` (⌘O, ⌘+, ⌘G, …).
public struct ReaderSessionFocusedValueKey: FocusedValueKey {
    public typealias Value = ReaderSession
}

extension FocusedValues {
    /// Set by ``ReaderWindowRoot`` on the focused scene and read by the reading commands.
    public var readerSession: ReaderSession? {
        get { self[ReaderSessionFocusedValueKey.self] }
        set { self[ReaderSessionFocusedValueKey.self] = newValue }
    }
}

/// Reports the `NSWindow` this view hierarchy ended up in.
///
/// A session has to know its window to tell whether it is the one the reader is looking at (an
/// open request from the Dock goes to the focused window) and to notice the window closing. There
/// is no SwiftUI environment value for "my window" that a view can also observe closing, so the
/// window is read from AppKit where it is unambiguous.
private struct ReaderWindowAttachment: NSViewRepresentable {
    let onWindow: (NSWindow?) -> Void

    func makeNSView(context: Context) -> NSView {
        let view = WindowReportingView()
        view.onWindow = onWindow
        return view
    }

    func updateNSView(_ nsView: NSView, context: Context) {
        (nsView as? WindowReportingView)?.onWindow = onWindow
    }
}

/// A zero-size view whose only job is to say which window it is in.
private final class WindowReportingView: NSView {
    var onWindow: ((NSWindow?) -> Void)?

    override func viewDidMoveToWindow() {
        super.viewDidMoveToWindow()
        let window = self.window
        // AppKit is inside a view update here; telling the session now would publish changes from
        // within that update, so the report is handed to the next main-queue turn.
        DispatchQueue.main.async { [weak self] in
            guard let self else { return }
            self.onWindow?(window)
        }
    }
}
