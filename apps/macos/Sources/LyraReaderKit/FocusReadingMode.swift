import AppKit
import SwiftUI

/// The keyboard binding Focus Mode introduces.
///
/// ⇧⌘F was chosen after checking every chord the native menu already registers (see
/// ``PerformancePanelShortcut/reservedNativeChords``): ⌘F is Find, ⌃⌘F is the system's full
/// screen and ⌥⌘H is macOS's own Hide Others, so neither of the document's suggested
/// immersive-reading chords was free. ⇧⌘F is not a text-editing shortcut, does not collide with
/// any registered command, and reads as "Focus" next to the View menu item it belongs to.
public enum FocusModeShortcut {
    public static let label = "Focus Mode"
    public static let key: KeyEquivalent = "f"
    public static let modifiers: EventModifiers = [.command, .shift]
    /// The View menu item's title for the current state. The item is a command, not a toggle,
    /// so the menu itself says which way it will go.
    public static func menuTitle(active: Bool) -> String {
        active ? "Exit Focus Mode" : "Enter Focus Mode"
    }
}

/// Border setting shared by the reader and the View menu.
public enum FocusModeChrome {
    public static let borderPreference = "showFocusModeBorder"
    static let inset: CGFloat = 6
    static let dragHeight: CGFloat = 24
    static let exitSize: CGFloat = 26
    static func hoverWidth(integratesTitlebar: Bool) -> CGFloat {
        (integratesTitlebar ? TabRowLayout.trafficLightsTrailingEdge : 0) + exitSize + 16
    }
}

/// Whether an Escape key event belongs to Focus Mode.
///
/// Kept as a pure decision so the checks can exercise the rules without a window: a text editor
/// owns Escape while it is first responder (cancelling an edit must not leave Focus Mode), and a
/// sheet, another window or a modifier chord is never the mode's key.
@MainActor
enum FocusModeEscape {
    static func shouldExit(event: NSEvent, window: NSWindow?) -> Bool {
        guard let window, event.type == .keyDown, event.keyCode == 53,
              event.modifierFlags.intersection(.deviceIndependentFlagsMask).isEmpty,
              event.window === window, window.attachedSheet == nil
        else { return false }
        return !isTextEditingResponder(window.firstResponder)
    }

    /// A field editor (including the in-place content editor) is an `NSTextView`, and `NSText`
    /// covers the text system's base class. Escape there cancels the edit.
    static func isTextEditingResponder(_ responder: NSResponder?) -> Bool {
        responder is NSText || responder is NSTextView
    }
}

/// Installs the Escape monitor only while Focus Mode is on.
///
/// `onExitCommand` cannot see this key: the reading canvas is an AppKit first responder, so key
/// events never reach a SwiftUI exit-command handler. A local monitor is the AppKit seam the
/// tab drag already uses, and it is installed and removed with the view instead of for the
/// lifetime of the window.
struct FocusModeEscapeHandler: NSViewRepresentable {
    let isActive: Bool
    let onExit: () -> Void

    func makeNSView(context: Context) -> MonitorView { MonitorView() }
    func updateNSView(_ view: MonitorView, context: Context) {
        view.isActive = isActive
        view.onExit = onExit
        view.syncMonitor()
    }
    static func dismantleNSView(_ view: MonitorView, coordinator: ()) {
        view.isActive = false
        view.onExit = nil
        view.syncMonitor()
    }

    final class MonitorView: NSView {
        var isActive = false
        var onExit: (() -> Void)?
        private var monitor: Any?
        private var closeObserver: NSObjectProtocol?

        /// Whether the AppKit local monitor is currently installed. The checks read this to
        /// prove the mode installs it on entry and tears it down on exit.
        var isMonitoring: Bool { monitor != nil }

        override func viewDidMoveToWindow() {
            super.viewDidMoveToWindow()
            syncMonitor()
        }

        func syncMonitor() {
            guard isActive, window != nil else {
                if let monitor { NSEvent.removeMonitor(monitor) }
                monitor = nil
                if let closeObserver { NotificationCenter.default.removeObserver(closeObserver) }
                closeObserver = nil
                return
            }
            observeWindowClose()
            guard monitor == nil else { return }
            // AppKit owns the main run loop here and calls local monitors on the main thread,
            // so the decision is made on the main actor.
            monitor = NSEvent.addLocalMonitorForEvents(matching: .keyDown) { [weak self] event in
                guard let self else { return event }
                // `assumeIsolated`'s result must be Sendable, so the decision crosses back as a
                // Bool and the event itself stays on this side of the boundary.
                let consumed = MainActor.assumeIsolated { self.consume(event) }
                return consumed ? nil : event
            }
        }

        /// Leaving a window through the red button while focused is a clean exit too: the state
        /// drops the presentation flag before the view hierarchy goes away instead of leaving a
        /// half-presented mode for the last layout pass.
        private func observeWindowClose() {
            guard closeObserver == nil, let window else { return }
            closeObserver = NotificationCenter.default.addObserver(
                forName: NSWindow.willCloseNotification, object: window, queue: .main
            ) { [weak self] _ in
                MainActor.assumeIsolated { self?.onExit?() }
            }
        }

        /// The installed monitor's entire Escape decision, exposed to the checks so they drive
        /// the same path the app does without posting events into a process whose run loop is
        /// owned by the check harness.
        func consume(_ event: NSEvent) -> Bool {
            guard isActive,
                  FocusModeEscape.shouldExit(event: event, window: window)
            else { return false }
            onExit?()
            return true
        }

        override func hitTest(_ point: NSPoint) -> NSView? { nil }
    }
}

struct FocusModeFrame: ViewModifier {
    let active: Bool
    let bordered: Bool

    func body(content: Content) -> some View {
        let inset = active && bordered ? FocusModeChrome.inset : 0
        let shape = RoundedRectangle(cornerRadius: inset > 0 ? 10 : 0, style: .continuous)
        content
            .clipShape(shape)
            .overlay {
                if inset > 0 {
                    shape.strokeBorder(LyraReaderTheme.border, lineWidth: 0.5)
                        .allowsHitTesting(false)
                }
            }
            .padding(inset)
            .background(inset > 0 ? LyraReaderTheme.titlebarBg : Color.clear)
    }
}

/// Lives only for the current presentation. Leaving Focus Mode cancels the timer
/// so a quick re-entry always gets the full three seconds.
struct FocusModeExitHint: View {
    @Environment(\.accessibilityReduceMotion) private var reduceMotion
    @State private var visible = true

    var body: some View {
        ZStack {
            if visible {
                Text(aiReadingLabel("Press Esc to exit Focus Mode"))
                    .font(.system(size: 12, weight: .medium))
                    .foregroundStyle(LyraReaderTheme.textPrimary)
                    .padding(.horizontal, 14)
                    .padding(.vertical, 8)
                    .background(LyraReaderTheme.raisedBg, in: Capsule())
                    .overlay(Capsule().strokeBorder(LyraReaderTheme.border))
                    .background(ReaderChromeMarkerHost(kind: .focusExitHint))
                    .transition(.opacity)
            }
        }
        .padding(.bottom, 24)
        .allowsHitTesting(false)
        .task {
            do { try await Task.sleep(for: .seconds(3)) } catch { return }
            withAnimation(reduceMotion ? nil : .easeOut(duration: 0.2)) { visible = false }
        }
    }
}

/// Only the pane at the window's leading edge owns AppKit's titlebar buttons.
/// Every focused pane has its own exit action alongside the draggable edge.
struct FocusModeHoverArea: NSViewRepresentable {
    let integratesTitlebar: Bool
    let onExit: () -> Void

    func makeNSView(context: Context) -> TrackingView { TrackingView() }
    func updateNSView(_ view: TrackingView, context: Context) {
        view.onExit = onExit
        view.integratesTitlebar = integratesTitlebar
    }

    static func dismantleNSView(_ view: TrackingView, coordinator: ()) {
        view.onExit = nil
        view.detach()
    }

    final class TrackingView: NSView {
        private var buttons: [(button: NSButton, wasHidden: Bool)] = []
        private var hovering = false
        let exitButton = ReaderPointingButton()
        var onExit: (() -> Void)?
        var integratesTitlebar = false {
            didSet {
                guard oldValue != integratesTitlebar else { return }
                if integratesTitlebar { activate() } else { restore() }
                needsLayout = true
            }
        }

        override init(frame: NSRect) {
            super.init(frame: frame)
            let label = aiReadingLabel("Turn off Focus Mode")
            exitButton.isBordered = false
            exitButton.title = ""
            exitButton.image = NSImage(systemSymbolName: "arrow.down.right.and.arrow.up.left",
                                       accessibilityDescription: label)
            exitButton.symbolConfiguration = .init(pointSize: 14, weight: .semibold)
            exitButton.imagePosition = .imageOnly
            exitButton.contentTintColor = LyraReaderTheme.accentColor
            exitButton.toolTip = aiReadingLabel("Turn off Focus Mode (Esc)")
            exitButton.setAccessibilityLabel(label)
            exitButton.setAccessibilityHelp(aiReadingLabel("Turn off Focus Mode (Esc)"))
            exitButton.setAccessibilityIdentifier("focusMode.exit")
            exitButton.target = self
            exitButton.action = #selector(exitFocus)
            exitButton.isHidden = true
            addSubview(exitButton)
            addTrackingArea(NSTrackingArea(rect: .zero,
                options: [.activeAlways, .mouseEnteredAndExited, .inVisibleRect],
                owner: self, userInfo: nil))
        }

        @available(*, unavailable) required init?(coder: NSCoder) { fatalError() }
        @objc private func exitFocus() { onExit?() }

        override func layout() {
            super.layout()
            let size = FocusModeChrome.exitSize
            exitButton.frame = CGRect(x: bounds.maxX - size - 8, y: bounds.midY - size / 2,
                                      width: size, height: size)
        }

        override func hitTest(_ point: NSPoint) -> NSView? {
            // Leave the rest of the corner to the native buttons, drag strip and document.
            let hit = super.hitTest(point)
            return hit === self ? nil : hit
        }

        override func mouseEntered(with event: NSEvent) { setHover(true) }
        override func mouseExited(with event: NSEvent) { setHover(false) }

        private var controlsVisible: Bool {
            hovering || NSWorkspace.shared.isVoiceOverEnabled
        }

        func setHover(_ inside: Bool) {
            hovering = inside
            updateExitVisibility()
            updateButtons()
        }

        private func updateExitVisibility() {
            exitButton.isHidden = !controlsVisible
        }

        private func updateButtons() {
            for (button, wasHidden) in buttons { button.isHidden = wasHidden || !controlsVisible }
        }

        override func viewWillMove(toWindow newWindow: NSWindow?) {
            detach()
            super.viewWillMove(toWindow: newWindow)
        }

        override func viewDidMoveToWindow() {
            super.viewDidMoveToWindow()
            guard let window else { return }
            let center = NotificationCenter.default
            for name in [NSWindow.didBecomeKeyNotification, NSWindow.didExitFullScreenNotification] {
                center.addObserver(self, selector: #selector(activate), name: name, object: window)
            }
            for name in [NSWindow.willEnterFullScreenNotification, NSWindow.willCloseNotification] {
                center.addObserver(self, selector: #selector(restore), name: name, object: window)
            }
            NSWorkspace.shared.notificationCenter.addObserver(
                self, selector: #selector(accessibilityOptionsChanged),
                name: NSWorkspace.accessibilityDisplayOptionsDidChangeNotification, object: nil)
            activate()
        }

        @objc private func accessibilityOptionsChanged() {
            updateExitVisibility()
            updateButtons()
        }

        @objc private func activate() {
            updateExitVisibility()
            guard integratesTitlebar, let window, !window.styleMask.contains(.fullScreen) else { return }
            if buttons.isEmpty {
                buttons = [NSWindow.ButtonType.closeButton, .miniaturizeButton, .zoomButton]
                    .compactMap { window.standardWindowButton($0) }
                    .map { ($0, $0.isHidden) }
            }
            updateButtons()
        }

        @objc private func restore() {
            for (button, wasHidden) in buttons { button.isHidden = wasHidden }
            buttons.removeAll()
        }

        func detach() {
            NotificationCenter.default.removeObserver(self)
            NSWorkspace.shared.notificationCenter.removeObserver(self)
            setHover(false)
            restore()
        }
    }
}

/// The chrome the window shows for the current state.
///
/// Focus Mode hides reader chrome by deriving these values, never by writing the underlying
/// flags. The raw state (which drawer was open, which sidebar tab was selected, which tools were
/// armed) is therefore intact when the mode ends, and the drawers remain in the hierarchy at
/// zero width so their content — an AI answer, an inspector draft — is not rebuilt.
public extension AppState {
    var effectiveSidebarVisible: Bool {
        sidebarVisible && document != nil && !focusReadingMode
    }
    var effectiveSearchSidebarVisible: Bool {
        searchSidebarVisible && document != nil && !focusReadingMode
    }
    var effectiveRightPanelVisible: Bool {
        rightPanelVisible && document != nil && !focusReadingMode
    }
    var effectivePerformancePanelVisible: Bool {
        performancePanelVisible && document != nil && !focusReadingMode
    }
    var effectiveContentEditInspectorVisible: Bool {
        contentEditInspectorVisible && !focusReadingMode
    }
    var effectiveFillSignInspectorVisible: Bool {
        fillSignInspectorVisible && !focusReadingMode
    }
    var effectivePageOverviewVisible: Bool {
        pageOverviewVisible && document != nil && !focusReadingMode
    }
    /// The scroll indicator is real layout, not an overlay; Focus Mode removes its lane so the
    /// canvas owns the trailing edge. Scrolling itself (wheel, keys, trackpad) still works.
    var showsScrollIndicatorLane: Bool {
        document != nil && !focusReadingMode
    }
}
