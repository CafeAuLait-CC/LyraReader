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

/// Labels and geometry the focus title row and its checks share.
public enum FocusModeChrome {
    /// The bar replaces the 44 pt tab row, so the native traffic lights stay on its centre line.
    public static var titleBarHeight: CGFloat { TabRowLayout.height }
    public static let exitTitle = "Exit Focus"
    public static let escapeKeyHint = "esc"
    public static let exitAccessibilityLabel = "Exit focus mode"
    public static let exitAccessibilityHint =
        "Press Escape or choose View > Exit Focus Mode to show the reader chrome again."
    public static let exitAccessibilityIdentifier = "focusMode.exit"
    public static let exitHelp = "Exit focus mode (Esc)"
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

/// The minimal title row Focus Mode leaves behind.
///
/// It replaces the tab strip and toolbar with the same 44 pt row the native traffic lights are
/// centred in, so the window's controls and draggability are untouched while the document starts
/// where the toolbar used to end. The only reader control is the exit affordance on the trailing
/// edge; it sits inside the reserved row, never over the page.
struct FocusModeTitleBar: View {
    @ObservedObject var state: AppState

    var body: some View {
        HStack(spacing: 0) {
            // Traffic lights are native titlebar views above this row. Keep their leading space
            // clear, exactly like the tab strip's leading inset, so a click there is not a drag.
            Color.clear
                .frame(width: TabRowLayout.tabStripLeadingInset, height: FocusModeChrome.titleBarHeight)
                .allowsHitTesting(false)
            // The tab strip owned the explicit drag area; with it hidden this row must keep
            // drag-to-move and the system titlebar double-click action working.
            ReaderWindowDragArea()
                .frame(minWidth: 24, maxWidth: .infinity)
                .frame(height: FocusModeChrome.titleBarHeight)
            exitButton
                .padding(.trailing, 12)
        }
        .frame(maxWidth: .infinity)
        .frame(height: FocusModeChrome.titleBarHeight)
        .background(LyraReaderTheme.tabbarBg)
        .background(ReaderChromeMarkerHost(kind: .focusBar))
        .accessibilityElement(children: .contain)
        .accessibilityLabel(FocusModeShortcut.label)
    }

    private var exitButton: some View {
        Button { state.exitFocusReadingMode() } label: {
            HStack(spacing: 6) {
                Image(systemName: "arrow.down.right.and.arrow.up.left")
                    .font(.system(size: 11, weight: .medium))
                Text(FocusModeChrome.exitTitle)
                    .font(.system(size: 11, weight: .medium))
                Text(FocusModeChrome.escapeKeyHint)
                    .font(.system(size: 10, weight: .medium))
                    .padding(.horizontal, 5)
                    .padding(.vertical, 1)
                    .background(LyraReaderTheme.raisedBg, in: RoundedRectangle(cornerRadius: 3))
                    .foregroundStyle(LyraReaderTheme.textTertiary)
            }
            .foregroundStyle(LyraReaderTheme.textSecondary)
            .padding(.horizontal, 9)
            .padding(.vertical, 5)
            .background(LyraReaderTheme.raisedBg.opacity(0.9), in: RoundedRectangle(cornerRadius: 6))
            .overlay(
                RoundedRectangle(cornerRadius: 6)
                    .strokeBorder(LyraReaderTheme.border, lineWidth: 0.5)
            )
            .contentShape(RoundedRectangle(cornerRadius: 6))
        }
        .buttonStyle(.plain)
        .help(FocusModeChrome.exitHelp)
        .accessibilityLabel(FocusModeChrome.exitAccessibilityLabel)
        .accessibilityHint(FocusModeChrome.exitAccessibilityHint)
        .accessibilityIdentifier(FocusModeChrome.exitAccessibilityIdentifier)
        .background(ReaderChromeMarkerHost(kind: .focusExitButton))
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
