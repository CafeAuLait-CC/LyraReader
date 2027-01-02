import AppKit
import SwiftUI

/// Commands shared by toolbar dropdowns and document context menus.
struct LyraReaderMenuItem: Identifiable {
    var id: String
    let title: String
    let icon: String
    var nativeImage: NSImage? = nil
    var strokePreview: CGFloat?
    var leadingWidth: CGFloat {
        if strokePreview != nil { return 26 }
        return icon.isEmpty && nativeImage == nil ? 0 : 18
    }
    var shortcut: String? = nil
    var enabled = true
    /// Why a disabled command is disabled. A signed document says so instead of showing a
    /// grey row that explains nothing.
    var help: String? = nil
    var selected = false
    var color: Color? = nil
    var action: () -> Void = {}
    var isSeparator = false
    var submenu: [LyraReaderMenuItem]?

    init(_ title: String, icon: String, shortcut: String? = nil, enabled: Bool = true,
         help: String? = nil, selected: Bool = false, color: Color? = nil,
         action: @escaping () -> Void) {
        id = title; self.title = title; self.icon = icon; self.shortcut = shortcut
        self.enabled = enabled; self.help = help; self.selected = selected
        self.color = color; self.action = action
    }

    init(_ title: String, icon: String, submenu: [LyraReaderMenuItem]) {
        self.init(title, icon: icon, enabled: !submenu.isEmpty, action: {})
        self.submenu = submenu
    }

    static func separator(_ id: String) -> Self {
        var item = Self(id, icon: "", enabled: false, action: {})
        item.isSeparator = true
        return item
    }
}

struct LyraReaderMenu<Label: View>: View {
    let title: String
    let items: [LyraReaderMenuItem]
    var leading = false
    @ViewBuilder let label: () -> Label
    @State private var presented = false
    @State private var placement = CGRect.zero

    var body: some View {
        Button { presented.toggle() } label: { label() }
            .lyraToolStyle(selected: presented)
            .help(title).accessibilityLabel(title)
            .accessibilityValue(presented ? "Expanded" : "Collapsed")
            .background(LyraReaderMenuAnchor(presented: $presented, items: items, placement: placement, leading: leading))
            .onGeometryChange(for: CGRect.self) { $0.frame(in: .global) } action: { placement = $0 }
    }
}

/// The parent panel keeps keyboard focus while its child is open. Both panels
/// observe the same child selection so pointer and arrow keys can alternate.
@MainActor private final class MenuSelection: ObservableObject {
    let items: [LyraReaderMenuItem]
    let label: String
    @Published var activeID: String?
    var active: LyraReaderMenuItem? { items.first { $0.id == activeID } }

    init(_ items: [LyraReaderMenuItem], label: String) {
        self.items = items
        self.label = label
        activeID = items.first { $0.enabled && !$0.isSeparator }?.id
    }

    func move(_ direction: Int) {
        let enabled = items.filter { $0.enabled && !$0.isSeparator }
        guard !enabled.isEmpty else { return }
        let current = enabled.firstIndex { $0.id == activeID } ?? 0
        activeID = enabled[(current + direction + enabled.count) % enabled.count].id
    }
}

private struct LyraReaderMenuContent: View {
    @ObservedObject var selection: MenuSelection
    let dismiss: () -> Void
    let reveal: (String) -> Void
    let presentChild: ((MenuSelection?, CGFloat) -> Void)?
    @State private var child: MenuSelection?
    @State private var rowTops: [String: CGFloat] = [:]
    @State private var hoveredID: String?
    private var items: [LyraReaderMenuItem] { selection.items }
    @FocusState private var keyboardFocused: Bool

    static func width(for items: [LyraReaderMenuItem]) -> CGFloat {
        // A shortcut and a checkmark on different rows can share the trailing space.
        let compact = items.allSatisfy { $0.icon.isEmpty && $0.nativeImage == nil }
        var width: CGFloat = compact ? 0 : 160
        for item in items where !item.isSeparator {
            let title = (item.title as NSString).size(withAttributes: [.font: NSFont.systemFont(ofSize: 12)]).width
            let leading = item.leadingWidth > 0 ? item.leadingWidth + 8 : 0
            var row = 10 + 16 + leading + 8 + title
            if let shortcut = item.shortcut {
                row += 8 + (shortcut as NSString).size(withAttributes: [.font: NSFont.systemFont(ofSize: 11)]).width
            }
            if item.submenu != nil { row += 16 }
            // Reserve the checkmark for every preset so changing the selection cannot resize the menu.
            if item.selected || compact { row += 20 }
            width = max(width, row)
        }
        return ceil(width)
    }

    static func height(for items: [LyraReaderMenuItem]) -> CGFloat {
        10 + CGFloat(items.filter { !$0.isSeparator }.count) * 30
            + CGFloat(items.filter(\.isSeparator).count) * 11 + CGFloat(max(0, items.count - 1)) * 2
    }

    var body: some View {
        VStack(alignment: .leading, spacing: 2) {
            ForEach(items) { item in
                if item.isSeparator {
                    LyraReaderTheme.separator.frame(height: 1).padding(.horizontal, 6).padding(.vertical, 4)
                } else {
                    Button { perform(item) } label: {
                        HStack(spacing: 8) {
                            if item.leadingWidth > 0 {
                                Group {
                                    if let thickness = item.strokePreview {
                                        Capsule().frame(height: thickness).accessibilityHidden(true)
                                    } else if let image = item.nativeImage {
                                        Image(nsImage: image)
                                    } else {
                                        Image(systemName: item.icon)
                                    }
                                }
                                    .font(.system(size: 14))
                                    .foregroundStyle(item.enabled ? (item.color ?? LyraReaderTheme.iconPrimary) : LyraReaderTheme.textDisabled)
                                    .frame(width: item.leadingWidth)
                            }
                            Text(item.title).font(.system(size: 12)).lineLimit(1).truncationMode(.middle)
                            Spacer(minLength: 0)
                            if item.submenu != nil {
                                Image(systemName: "chevron.right").font(.system(size: 10, weight: .medium))
                            }
                            if let shortcut = item.shortcut {
                                Text(shortcut).font(.system(size: 11)).foregroundStyle(LyraReaderTheme.textTertiary)
                            }
                            if item.selected {
                                Image(systemName: "checkmark")
                                    .accessibilityHidden(true)
                                    .font(.system(size: 10, weight: .semibold)).frame(width: 12)
                            }
                        }
                        .foregroundStyle(!item.enabled ? LyraReaderTheme.textDisabled :
                            (selection.activeID == item.id ? LyraReaderTheme.menuSelectedFg : LyraReaderTheme.textPrimary))
                        .padding(.horizontal, 8).frame(height: 30)
                        .background(selection.activeID == item.id && item.enabled ? LyraReaderTheme.menuSelectedBg : .clear,
                                    in: RoundedRectangle(cornerRadius: 5))
                        .contentShape(RoundedRectangle(cornerRadius: 5))
                    }
                    .buttonStyle(.plain).disabled(!item.enabled).focusable(false)
                    .help(item.help ?? item.title)
                    .onGeometryChange(for: CGFloat.self) { $0.frame(in: .global).minY } action: { y in
                        guard item.submenu != nil else { return }
                        rowTops[item.id] = y
                        if let child, selection.activeID == item.id { presentChild?(child, y) }
                    }
                    .onHover { inside in
                        if inside && item.enabled {
                            if child == nil && item.submenu == nil { selection.activeID = item.id }
                            else { hoveredID = item.id }
                        } else if hoveredID == item.id { hoveredID = nil }
                    }
                    .accessibilityValue(item.selected ? "Selected" : "")
                }
            }
        }
        .padding(5).frame(maxWidth: .infinity)
        .background(LyraReaderTheme.menuBg)
        .focusable(presentChild != nil).focused($keyboardFocused).focusEffectDisabled()
        .onAppear { keyboardFocused = presentChild != nil }
        .onChange(of: selection.activeID) { _, id in if let id { reveal(id) } }
        .task(id: hoveredID) {
            guard let item = items.first(where: { $0.id == hoveredID }) else { return }
            // Allow diagonal travel from the parent row into the recent files.
            if child != nil && item.id != selection.activeID {
                do { try await Task.sleep(for: .milliseconds(180)) } catch { return }
                hideChild()
            }
            selection.activeID = item.id
            if item.submenu != nil {
                do { try await Task.sleep(for: .milliseconds(120)) } catch { return }
                if selection.activeID == item.id { showChild(item) }
            }
        }
        .onMoveCommand { direction in
            hoveredID = nil
            if direction == .down { (child ?? selection).move(1) }
            if direction == .up { (child ?? selection).move(-1) }
            if direction == .right, let item = selection.active { showChild(item) }
            if direction == .left { hideChild() }
        }
        .onKeyPress(.return) { activate(); return .handled }
        .onKeyPress(.space) { activate(); return .handled }
        .onExitCommand {
            hoveredID = nil
            if child != nil { hideChild() } else { dismiss() }
        }
    }

    private func showChild(_ item: LyraReaderMenuItem) {
        guard let presentChild, let submenu = item.submenu, !submenu.isEmpty,
              let top = rowTops[item.id] else { return }
        if child != nil && selection.activeID == item.id { return }
        selection.activeID = item.id
        let next = MenuSelection(submenu, label: item.title)
        child = next
        presentChild(next, top)
    }

    private func hideChild() {
        guard child != nil else { return }
        child = nil
        presentChild?(nil, 0)
    }

    private func activate() {
        if let item = (child ?? selection).active { perform(item) }
    }

    private func perform(_ item: LyraReaderMenuItem) {
        guard item.enabled else { return }
        if item.submenu != nil { hoveredID = nil; showChild(item); return }
        dismiss()
        // Close the transient panel before presenting a save sheet, note prompt, or Settings.
        DispatchQueue.main.async { item.action() }
    }
}

/// An anchor behind a SwiftUI button. The panel is positioned in screen coordinates so a
/// toolbar dropdown always opens below its button, independently of space above the window.
private struct LyraReaderMenuAnchor: NSViewRepresentable {
    @Binding var presented: Bool
    let items: [LyraReaderMenuItem]
    let placement: CGRect
    let leading: Bool

    func makeNSView(context: Context) -> AnchorView { AnchorView() }
    func updateNSView(_ view: AnchorView, context: Context) {
        view.requested = presented
        if view.placement != placement { view.placement = placement; view.needsLayout = true }
        view.present = { [weak view] in
            guard let view, view.requested, let window = view.window else { return }
            let rect = window.convertToScreen(view.convert(view.bounds, to: nil))
            LyraReaderMenuPresenter.shared.show(items: items, below: rect, in: window,
                                              owner: view, leading: leading, dismiss: { presented = false })
        }
        if presented { view.schedulePresentation() }
        else {
            LyraReaderMenuPresenter.shared.dismiss(owner: view)
        }
    }
    static func dismantleNSView(_ view: AnchorView, coordinator: ()) {
        view.requested = false; view.present = nil
        LyraReaderMenuPresenter.shared.dismiss(owner: view)
    }
    final class AnchorView: NSView {
        var requested = false
        var placement = CGRect.zero
        var present: (() -> Void)?
        private var pending = false
        override func layout() { super.layout(); schedulePresentation() }
        override func setFrameOrigin(_ newOrigin: NSPoint) { super.setFrameOrigin(newOrigin); schedulePresentation() }
        override func setFrameSize(_ newSize: NSSize) { super.setFrameSize(newSize); schedulePresentation() }
        func schedulePresentation() {
            guard requested, !pending else { return }
            pending = true
            DispatchQueue.main.async { [weak self] in
                guard let self else { return }
                self.pending = false
                if self.requested { self.present?() }
            }
        }
        override func hitTest(_ point: NSPoint) -> NSView? { nil }
    }
}

/// One transient menu and its optional child share a dismissal and keyboard focus.
@MainActor final class LyraReaderMenuPresenter {
    static let shared = LyraReaderMenuPresenter()
    private var panel: CommandPanel?
    private var childPanel: CommandPanel?
    private weak var owner: NSView?
    private var onDismiss: (() -> Void)?
    private var mouseMonitor: Any?
    private var observers: [NSObjectProtocol] = []

    func show(menu: NSMenu, at point: NSPoint, in window: NSWindow, owner: NSView) {
        let items = menu.items.enumerated().map { index, source -> LyraReaderMenuItem in
            if source.isSeparatorItem { return .separator("separator-\(index)") }
            let shortcut = source.keyEquivalent.isEmpty ? nil : "⌘" + source.keyEquivalent.uppercased()
            var item = LyraReaderMenuItem(source.title, icon: "doc", shortcut: shortcut,
                                    enabled: source.isEnabled, selected: source.state == .on) {
                menu.performActionForItem(at: index)
            }
            item.nativeImage = source.image
            return item
        }
        show(items: items, below: NSRect(origin: point, size: .zero), in: window,
             owner: owner, contextMenu: true, dismiss: {})
    }

    func show(items: [LyraReaderMenuItem], below anchor: NSRect, in window: NSWindow,
              owner: NSView, contextMenu: Bool = false, leading: Bool = false,
              dismiss: @escaping () -> Void) {
        guard !items.isEmpty else { close(); return }
        let visible = (window.screen ?? NSScreen.main)?.visibleFrame ?? window.frame
        let width = LyraReaderMenuContent.width(for: items)
        let naturalHeight = LyraReaderMenuContent.height(for: items)
        let top = anchor.minY - (contextMenu ? 0 : 5)
        let available = max(1, top - visible.minY - 5)
        let height = contextMenu ? min(naturalHeight, visible.height - 10) : min(naturalHeight, available)
        let preferredX = contextMenu || leading ? anchor.minX : anchor.maxX - width
        let x = min(max(preferredX, visible.minX + 5), visible.maxX - width - 5)
        let y = contextMenu ? max(visible.minY + 5, top - height) : top - height
        let frame = NSRect(x: x, y: y, width: width, height: height)
        if self.owner === owner, let panel {
            // Content layout can settle after the menu opens, for example when a scroller appears.
            // Move the existing panel without recreating its keyboard focus or selection.
            if panel.frame != frame { panel.setFrame(frame, display: true) }
            return
        }
        close()
        self.owner = owner
        onDismiss = dismiss
        let selection = MenuSelection(items, label: contextMenu ? "Document commands" : "Toolbar commands")
        let panel = makePanel(selection: selection, frame: frame, parent: window)
        self.panel = panel
        window.addChildWindow(panel, ordered: .above)
        panel.makeKeyAndOrderFront(nil)
        mouseMonitor = NSEvent.addLocalMonitorForEvents(matching: [.leftMouseDown, .rightMouseDown]) { [weak self, weak panel] event in
            MainActor.assumeIsolated {
                if let self, event.window !== panel && event.window !== self.childPanel { self.close() }
            }
            return event
        }
        let center = NotificationCenter.default
        for (name, object) in [(NSWindow.didResignKeyNotification, panel as AnyObject),
                               (NSWindow.willCloseNotification, window as AnyObject),
                               (NSWindow.didMoveNotification, window as AnyObject),
                               (NSWindow.didResizeNotification, window as AnyObject),
                               (NSApplication.didResignActiveNotification, NSApp as AnyObject)] {
            observers.append(center.addObserver(forName: name, object: object, queue: .main) { [weak self] _ in
                MainActor.assumeIsolated { self?.close() }
            })
        }
    }

    private func makePanel(selection: MenuSelection, frame: NSRect, parent: NSWindow) -> CommandPanel {
        let panel = CommandPanel(contentRect: frame,
                                 styleMask: [.borderless, .nonactivatingPanel], backing: .buffered, defer: false)
        panel.appearance = parent.effectiveAppearance
        panel.isOpaque = false
        panel.backgroundColor = .clear
        panel.hasShadow = true
        panel.hidesOnDeactivate = true
        panel.isReleasedWhenClosed = false
        panel.setAccessibilityLabel(selection.label)
        panel.isSubmenu = parent === self.panel
        var presentChild: ((MenuSelection?, CGFloat) -> Void)?
        if !panel.isSubmenu {
            presentChild = { [weak self, weak panel] child, top in
                guard let self, let panel, self.panel === panel else { return }
                self.showChild(child, at: top, in: panel)
            }
        }
        let content = ScrollViewReader { scroll in
            ScrollView(.vertical) {
                LyraReaderMenuContent(selection: selection, dismiss: { [weak self] in self?.close() },
                                      reveal: { scroll.scrollTo($0) }, presentChild: presentChild)
            }
        }
        .scrollIndicators(.hidden)
        .frame(width: frame.width, height: frame.height)
        .background(LyraReaderTheme.menuBg)
        .clipShape(RoundedRectangle(cornerRadius: 9))
        .overlay(RoundedRectangle(cornerRadius: 9).stroke(LyraReaderTheme.border, lineWidth: 1))
        panel.contentView = NSHostingView(rootView: content)
        return panel
    }

    private func showChild(_ selection: MenuSelection?, at rowTop: CGFloat, in parent: CommandPanel) {
        guard let selection else { closeChild(); return }
        let visible = (parent.screen ?? NSScreen.main)?.visibleFrame ?? parent.frame
        let frame = Self.submenuFrame(parent: parent.frame, rowTop: rowTop, visible: visible,
            size: NSSize(width: LyraReaderMenuContent.width(for: selection.items),
                         height: LyraReaderMenuContent.height(for: selection.items)))
        if let childPanel, childPanel.selection === selection {
            childPanel.setFrame(frame, display: true)
            return
        }
        closeChild()
        let child = makePanel(selection: selection, frame: frame, parent: parent)
        child.selection = selection
        childPanel = child
        parent.addChildWindow(child, ordered: .above)
        child.orderFront(nil)
    }

    static func submenuFrame(parent: NSRect, rowTop: CGFloat, visible: NSRect, size: NSSize) -> NSRect {
        let bounds = visible.insetBy(dx: 5, dy: 5)
        let right = bounds.maxX - parent.maxX - 2
        let left = parent.minX - bounds.minX - 2
        let width = min(360, size.width, max(1, right, left))
        let height = min(bounds.height, size.height)
        let x = right >= width ? parent.maxX + 2 : parent.minX - width - 2
        // Align the first file with its parent row, accounting for the menu padding.
        let y = min(bounds.maxY - height, max(bounds.minY, parent.maxY - rowTop + 5 - height))
        return NSRect(x: x, y: y, width: width, height: height)
    }

    private func closeChild() {
        guard let childPanel else { return }
        childPanel.parent?.removeChildWindow(childPanel)
        childPanel.orderOut(nil)
        self.childPanel = nil
    }

    func dismiss(owner: NSView) { if self.owner === owner { close() } }

    private func close() {
        if let monitor = mouseMonitor { NSEvent.removeMonitor(monitor) }
        mouseMonitor = nil
        observers.forEach { NotificationCenter.default.removeObserver($0) }
        observers = []
        closeChild()
        if let panel {
            panel.parent?.removeChildWindow(panel)
            panel.orderOut(nil)
        }
        panel = nil
        owner = nil
        let dismissed = onDismiss
        onDismiss = nil
        // SwiftUI may be updating or processing the anchor button's click. Let that finish
        // before clearing its state, otherwise clicking the open anchor would reopen the menu.
        if let dismissed { DispatchQueue.main.async { dismissed() } }
    }

    private final class CommandPanel: NSPanel {
        var isSubmenu = false
        weak var selection: MenuSelection?
        override var canBecomeKey: Bool { !isSubmenu }
        override var canBecomeMain: Bool { false }
    }
}
