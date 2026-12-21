import AppKit
import SwiftUI

extension AppState {
    func activateTabPane() {
        guard let session = readerSession, session.isSplit else { return }
        session.activateSplitPane(session.state === self ? .primary : .secondary)
    }
}

/// A tab owns its entire pointer surface, including transparent padding. AppKit must not
/// reinterpret the whitespace as a window drag, or cancel a SwiftUI gesture at the titlebar.
struct TabDragInput: NSViewRepresentable {
    let state: AppState
    let tabID: UUID
    let closeInset: CGFloat
    let beginRename: () -> Void
    let changed: (TabDragSession?) -> Void

    func makeNSView(context: Context) -> TabDragInputView { TabDragInputView() }
    func updateNSView(_ view: TabDragInputView, context: Context) {
        view.state = state
        view.tabID = tabID
        view.closeInset = closeInset
        view.beginRename = beginRename
        view.changed = changed
    }
}

@MainActor
final class TabDragInputView: NSView {
    weak var state: AppState?
    var tabID: UUID?
    var closeInset: CGFloat = 0
    var beginRename: () -> Void = {}
    var changed: ((TabDragSession?) -> Void)?
    private var press: CGPoint?
    private var pressedTabID: UUID?
    private var session: TabDragSession?
    private let coordinator = TabDragCoordinator.shared

    override var isFlipped: Bool { true }
    override var mouseDownCanMoveWindow: Bool { false }
    override func acceptsFirstMouse(for event: NSEvent?) -> Bool { true }

    override func hitTest(_ point: NSPoint) -> NSView? {
        let local = convert(point, from: superview)
        guard bounds.contains(local) else { return nil }
        // The native input overlay leaves the real SwiftUI close button reachable.
        let close = CGRect(x: bounds.width - closeInset - TabRowLayout.closeButtonTrailingInset
                           - TabRowLayout.closeButtonWidth,
                           y: (bounds.height - TabRowLayout.contentHeight) / 2,
                           width: TabRowLayout.closeButtonWidth, height: TabRowLayout.contentHeight)
        return close.contains(local) ? nil : self
    }

    override func menu(for event: NSEvent) -> NSMenu? {
        guard let state, let tabID, let window, !coordinator.isDragging else { return nil }
        let anchor = NSRect(origin: window.convertPoint(toScreen: event.locationInWindow), size: .zero)
        LyraReaderMenuPresenter.shared.show(
            items: TabContextMenu.items(state: state, id: tabID), below: anchor, in: window,
            owner: self, contextMenu: true, dismiss: {})
        return nil
    }

    override func mouseDown(with event: NSEvent) {
        guard let state, let tabID, state.tabs.contains(where: { $0.id == tabID }), let window else { return }
        if coordinator.isDragging { coordinator.cancelDrag(); coordinator.endDrag() }
        state.activateTabPane()
        press = window.convertPoint(toScreen: event.locationInWindow)
        pressedTabID = tabID
        session = nil
    }

    override func mouseDragged(with event: NSEvent) {
        guard let press, let state, let window, let id = pressedTabID,
              let index = state.tabs.firstIndex(where: { $0.id == id }) else { return }
        let screen = window.convertPoint(toScreen: event.locationInWindow)
        let delta = CGSize(width: screen.x - press.x, height: press.y - screen.y)
        guard session != nil || hypot(delta.width, delta.height) >= 3 else { return }
        if session == nil {
            coordinator.beginDrag()
            coordinator.beginFeedback(title: state.tabs[index].title,
                sourceFrame: window.convertToScreen(convert(bounds, to: nil)),
                pressPoint: press, appearance: window.effectiveAppearance)
            session = TabDragSession(sourceIndex: index, tabCount: state.tabs.count, tabWidth: bounds.width)
        }
        guard coordinator.isDragging, !coordinator.isCancelled,
              let local = coordinator.localLocation(atScreenPoint: screen, in: state) else { return }
        session?.update(location: local, translation: delta)
        changed?(session)
        coordinator.updateHover(screenPoint: screen, source: state)
        coordinator.updateFeedback(screenPoint: screen, source: state)
    }

    override func mouseUp(with event: NSEvent) {
        let wasDrag = session != nil
        let id = pressedTabID
        press = nil
        pressedTabID = nil
        defer { session = nil; changed?(nil) }
        guard let state, let window, let id,
              let index = state.tabs.firstIndex(where: { $0.id == id }) else {
            if wasDrag { coordinator.endDrag() }
            return
        }
        guard wasDrag else {
            state.selectTab(index)
            if event.clickCount == 2, state.activeTabID == id {
                beginRename()
            }
            return
        }
        // A cancel monitor may have consumed Escape and ended tracking before this mouse-up.
        guard coordinator.isDragging, !coordinator.isCancelled else { coordinator.endDrag(); return }
        let screen = window.convertPoint(toScreen: event.locationInWindow)
        if let local = coordinator.localLocation(atScreenPoint: screen, in: state) {
            session?.update(location: local)
        }
        withAnimation(ReaderMotion.secondaryRowAnimation) {
            _ = coordinator.finishDrag(source: state, sourceIndex: index,
                localInsertionIndex: session?.insertionIndex ?? index, screenPoint: screen)
        }
    }

    override func viewWillMove(toWindow newWindow: NSWindow?) {
        if newWindow == nil, press != nil {
            press = nil; pressedTabID = nil; session = nil
            coordinator.cancelDrag(); coordinator.endDrag(); changed?(nil)
        }
        super.viewWillMove(toWindow: newWindow)
    }
}

/// The editable part is only the filename stem. Losing focus never moves a file.
struct TabNameEditor: View {
    let tab: AppState.OpenTab
    let state: AppState
    let finish: () -> Void
    @State private var errorMessage: String?

    var body: some View {
        VStack(alignment: .leading, spacing: 1) {
            TabNameField(name: tab.url.deletingPathExtension().lastPathComponent,
                         errorMessage: $errorMessage, cancel: finish) { name in
                try state.renameTab(id: tab.id, source: tab.url, name: name)
                finish()
            }
            .padding(.horizontal, 4)
            .frame(height: 21)
            .background(LyraReaderTheme.raisedBg, in: RoundedRectangle(cornerRadius: 4))
            .overlay {
                RoundedRectangle(cornerRadius: 4)
                    .stroke(errorMessage == nil ? LyraReaderTheme.accent : LyraReaderTheme.warningFg)
                    .allowsHitTesting(false)
            }
            if let errorMessage {
                Text(errorMessage).font(.system(size: 10)).foregroundStyle(LyraReaderTheme.warningFg)
                    .lineLimit(1).help(errorMessage)
            }
        }
        .frame(maxWidth: .infinity)
    }
}

private struct TabNameField: NSViewRepresentable {
    let name: String
    @Binding var errorMessage: String?
    let cancel: () -> Void
    let commit: (String) throws -> Void

    func makeNSView(context: Context) -> Field {
        let field = Field(string: name)
        field.isBordered = false
        field.drawsBackground = false
        field.focusRingType = .none
        field.font = .systemFont(ofSize: 12, weight: .medium)
        field.textColor = LyraReaderTheme.textPrimaryColor
        field.usesSingleLineMode = true
        field.cell?.isScrollable = true
        field.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
        field.setAccessibilityLabel("File name")
        field.delegate = field
        return field
    }

    func updateNSView(_ field: Field, context: Context) { field.input = self }

    final class Field: NSTextField, NSTextFieldDelegate {
        var input: TabNameField?

        override func viewDidMoveToWindow() {
            super.viewDidMoveToWindow()
            guard window != nil else { return }
            DispatchQueue.main.async { [weak self] in
                guard let self, let window, window.makeFirstResponder(self) else { return }
                currentEditor()?.selectAll(nil)
            }
        }

        func controlTextDidChange(_ notification: Notification) { input?.errorMessage = nil }
        func controlTextDidEndEditing(_ notification: Notification) { input?.cancel() }

        func control(_ control: NSControl, textView: NSTextView, doCommandBy selector: Selector) -> Bool {
            guard let input, !textView.hasMarkedText() else { return false }
            switch selector {
            case #selector(NSResponder.insertNewline(_:)):
                do { try input.commit(textView.string) }
                catch { input.errorMessage = error.localizedDescription }
            case #selector(NSResponder.cancelOperation(_:)):
                input.cancel()
            default: return false
            }
            return true
        }
    }
}
