import AppKit
import Foundation

// MARK: - Document tab context menu

@MainActor
enum TabContextMenu {
    static func items(
        state: AppState, id: UUID,
        reveal: @escaping (URL) -> Void = { NSWorkspace.shared.activateFileViewerSelecting([$0]) }
    ) -> [LyraReaderMenuItem] {
        guard let tab = state.tabs.first(where: { $0.id == id }) else { return [] }
        // Right-clicking never switches tabs. Resolve the UUID again when a command needs
        // the live editor, and abort if a pending edit prevented the switch.
        func document(_ title: String, _ icon: String, shortcut: String? = nil,
                      enabled: @escaping @MainActor (AppState) -> Bool = { $0.document != nil },
                      perform: @escaping @MainActor (AppState) -> Void) -> LyraReaderMenuItem {
            LyraReaderMenuItem(title, icon: icon, shortcut: shortcut,
                               enabled: state.activeTabID != id || enabled(state)) { [weak state] in
                guard let state, let index = state.tabs.firstIndex(where: { $0.id == id && $0.url == tab.url }) else { return }
                state.selectTab(index)
                guard state.activeTabID == id, enabled(state) else { return }
                perform(state)
            }
        }
        var more: [LyraReaderMenuItem] = [
            document("Save", "square.and.arrow.down", shortcut: "⌘S", enabled: { $0.canSaveDocument && $0.hasUnsavedDocumentChanges }) { $0.saveDocument() },
            document("Save As…", "doc.on.doc", shortcut: "⇧⌘S", enabled: { $0.canSaveDocument }) { $0.presentSaveDocumentCopyPanel() },
            document("Save as Flattened…", "square.3.layers.3d", enabled: { $0.canFlattenDocument }) { $0.presentFlattenCopyPanel() },
            document("Reduce File Size…", "arrow.down.right.and.arrow.up.left", enabled: { $0.canReduceFileSize }) { $0.showFileReduction = true },
            .separator("output"),
            document("Export Annotations…", "square.and.arrow.up", shortcut: "⌘E", enabled: { $0.canExportAnnotations }) { $0.presentExportAnnotationsPanel() },
        ]
        if state.activeTabID != id || state.formHasPendingChanges {
            more += [
                .separator("forms"),
                document("Save Filled Form Copy…", "doc.badge.plus", enabled: { $0.canSaveFilledForm }) {
                    $0.presentSaveFilledFormPanel()
                },
                document("Write Form Values to Original…", "square.and.pencil", enabled: { $0.canReplaceOriginalWithFilledForm }) {
                    $0.presentReplaceOriginalWithFilledFormConfirmation()
                },
            ]
        }
        var items: [LyraReaderMenuItem] = [
            document("Document Information…", "info.circle") { $0.showDocumentInformation = true },
            LyraReaderMenuItem("Show in Finder", icon: "folder") { [weak state] in
                guard let tab = state?.tabs.first(where: { $0.id == id }) else { return }
                reveal(tab.url)
            },
            .separator("actions"),
        ]
        if let session = state.readerSession, !session.isSplit {
            if state.tabs.count > 1 {
                items.append(.init("Move to New Split View", icon: "rectangle.split.2x1") {
                    session.moveToNewSplit(tabID: id)
                })
            } else {
                items.append(document("Split View…", "rectangle.split.2x1", shortcut: "⌘\\") { _ in
                    session.presentSplitWithDocumentChooser()
                })
            }
        }
        return items + [
            .init("More", icon: "ellipsis", submenu: more),
            .separator("close"),
            LyraReaderMenuItem("Close Tab", icon: "xmark") { [weak state] in
                guard let state, let index = state.tabs.firstIndex(where: { $0.id == id }) else { return }
                state.closeTab(index)
            },
            LyraReaderMenuItem("Close Other Tabs", icon: "rectangle.stack.badge.minus",
                               enabled: state.tabs.count > 1) { [weak state] in
                state?.closeOtherTabs(keeping: id)
            },
        ]
    }
}

// MARK: - Page canvas context menu

/// One command a right-click on the page offers.
///
/// The cases name **existing** commands, not new behaviour: what the menu adds is a way to reach
/// them where the reader's pointer already is. ``CanvasContextMenu/perform(_:state:at:note:)``
/// is the only place that turns a case into an `AppState` call, so a menu item cannot drift into
/// a second implementation of copying, highlighting or page rotation.
public enum CanvasContextMenuAction: Equatable, Sendable {
    case copyAnnotation
    case pasteAnnotation
    case copySelection
    case lookUpSelection
    case findSelection
    case highlightSelection
    case removeHighlight
    case underlineSelection
    case removeUnderline
    case strikeoutSelection
    case removeStrikeout
    case addNoteToSelection
    case translateSelection
    case openLink
    case copyLink
    case stickyNote
    case textBox
    case pen
    case bookmark
    case back
    case forward
    case find
    case fitWidth
    case fitPage
    case focusMode
    case rotatePage(Int, clockwise: Bool)
    case extractPage(Int)
}

/// A title and a command, decided before the menu is shown.
///
/// The app builds a command list from these; the checks read the same list, which is how "no
/// selection means no copy item" is asserted without putting a window on the reader's screen.
public struct CanvasContextMenuItem: Equatable, Sendable {
    public let title: String
    public let action: CanvasContextMenuAction
    /// Always `true` for an item that is present: see ``CanvasContextMenu/sections(state:at:)``
    /// — an item whose precondition fails is omitted, not shown dead. The property exists because
    /// a menu is the wrong place to discover a disabled item with no explanation.
    public let isEnabled: Bool
}

/// The page canvas' right-click menu, built from the reader's state and the right-click point.
///
/// A selection owns only its highlighted rectangles. The rest of the canvas, including
/// the gutters between pages, keeps the reading and annotation tools available.
public enum CanvasContextMenu {
    private struct MarkupCommand {
        let kind: AppState.Annotation.Kind
        let add: CanvasContextMenuAction
        let addTitle: String
        let remove: CanvasContextMenuAction
        let removeTitle: String
    }

    private static let markupCommands = [
        MarkupCommand(kind: .highlight, add: .highlightSelection, addTitle: "Highlight Selection",
                      remove: .removeHighlight, removeTitle: String(localized: "Remove Highlight", bundle: readerResources)),
        MarkupCommand(kind: .underline, add: .underlineSelection, addTitle: "Underline Selection",
                      remove: .removeUnderline, removeTitle: String(localized: "Remove Underline", bundle: readerResources)),
        MarkupCommand(kind: .strikeout, add: .strikeoutSelection, addTitle: "Strikethrough Selection",
                      remove: .removeStrikeout, removeTitle: String(localized: "Remove Strikethrough", bundle: readerResources)),
    ]

    @MainActor
    public static func sections(state: AppState, at point: CGPoint) -> [[CanvasContextMenuItem]] {
        guard state.document != nil else { return [] }
        func item(_ title: String, _ action: CanvasContextMenuAction) -> CanvasContextMenuItem {
            CanvasContextMenuItem(title: title, action: action, isEnabled: true)
        }

        var sections: [[CanvasContextMenuItem]] = []
        let page = state.pageIndex(at: point)
        let target = state.contextText(at: point)
        let passage = state.selectionText(target.selection)
        if let passage {
            var text = [item("Copy Selection", .copySelection)]
            if let term = lookupTerm(passage),
               state.selectionLine(at: point, in: target.selection) != nil {
                let title = term.count <= 30 ? "Look Up “\(term)”" : "Look Up"
                text.append(item(title, .lookUpSelection))
            }
            text.append(item("Find Selection in Document", .findSelection))
            text.append(item(state.translationSelectionTitle(for: target.selection), .translateSelection))
            sections.append(text)
        }
        if state.canEditAnnotations && (passage != nil || !target.marks.isEmpty) {
            var markup = markupCommands.compactMap { command -> CanvasContextMenuItem? in
                if target.marks[command.kind] != nil {
                    return item(command.removeTitle, command.remove)
                }
                return passage == nil ? nil : item(command.addTitle, command.add)
            }
            markup.append(item("Add Note to Selection…", .addNoteToSelection))
            sections.append(markup)
        }
        if let link = state.link(at: point) {
            var links = [item("Open Link", .openLink)]
            if let uri = link.uri, !uri.isEmpty { links.append(item("Copy Link", .copyLink)) }
            sections.append(links)
        }
        if !sections.isEmpty { return sections }
        if page != nil, state.movableAnnotation(at: point) != nil {
            return [[item("Copy Object", .copyAnnotation)]]
        }
        if page != nil, state.canPasteAnnotation, AnnotationClipboard.read(from: .general) != nil {
            sections.append([item("Paste Object", .pasteAnnotation)])
        }
        if state.canPlaceFillSignAnnotation && !state.contentEditEnabled {
            sections.append([
                item(page == nil ? "Sticky Note Tool" : "Add Sticky Note", .stickyNote),
                item(page == nil ? "Text Box Tool" : "Add Text Box", .textBox),
                item("Pen Tool", .pen),
            ])
        }

        var reading: [CanvasContextMenuItem] = []
        if state.canGoBack { reading.append(item("Back", .back)) }
        if state.canGoForward { reading.append(item("Forward", .forward)) }
        reading.append(item("Find…", .find))
        if page != nil && state.canEditAnnotations {
            reading.append(item("Add Bookmark Here", .bookmark))
        }
        sections.append(reading)
        sections.append([
            item("Fit Width", .fitWidth),
            item("Fit Page", .fitPage),
            item(FocusModeShortcut.menuTitle(active: state.focusReadingMode), .focusMode),
        ])

        if let page, state.canPageEdit {
            sections.append([
                item("Rotate Page 90° Clockwise", .rotatePage(page, clockwise: true)),
                item("Rotate Page 90° Anticlockwise", .rotatePage(page, clockwise: false)),
                item("Extract Page…", .extractPage(page)),
            ])
        }
        return sections
    }

    /// The flat list, in display order, with group boundaries dropped. The checks read this.
    @MainActor
    public static func items(state: AppState, at point: CGPoint) -> [CanvasContextMenuItem] {
        sections(state: state, at: point).flatMap { $0 }
    }

    @MainActor
    private static func lookupTerm(_ text: String) -> String? {
        let term = text.split(whereSeparator: { $0.isWhitespace }).joined(separator: " ")
        return term.isEmpty ? nil : term
    }

    @MainActor
    static func lookUpSelection(state: AppState, at point: CGPoint, in view: NSView) -> Bool {
        guard let selection = state.contextText(at: point).selection,
              let line = state.selectionLine(at: point, in: selection),
              let text = state.selectionText(selection), let term = lookupTerm(text) else { return false }
        // AppKit positions the dictionary overlay at the text baseline, measured from the
        // bottom of the unflipped canvas. PDF selections provide line boxes, not baselines.
        let font = NSFont.systemFont(ofSize: max(1, line.height * 0.85))
        let baseline = NSPoint(x: line.minX, y: view.bounds.maxY - line.maxY - font.descender)
        view.showDefinition(for: NSAttributedString(string: term, attributes: [.font: font]), at: baseline)
        return true
    }

    /// Runs one item through the command it names.
    ///
    /// Returns whether the command was handed the action; the page-edit commands stage their
    /// work asynchronously and report through `AppState.lastError`/`pageEditPendingSummary`, just
    /// as the Pages menu does. The inline note editor supplies its own text in the app.
    @MainActor
    @discardableResult
    public static func perform(
        _ action: CanvasContextMenuAction,
        state: AppState,
        at point: CGPoint,
        note: String? = nil
    ) -> Bool {
        guard state.document != nil else { return false }
        switch action {
        case .copyAnnotation: return state.copyAnnotation(at: point)
        case .pasteAnnotation: return state.pasteAnnotation(at: point)
        case .lookUpSelection:
            guard let canvas = state.attachedCanvas else { return false }
            return lookUpSelection(state: state, at: point, in: canvas)
        case .findSelection:
            guard let text = state.selectionText(state.contextText(at: point).selection)?.trimmingCharacters(in: .whitespacesAndNewlines),
                  !text.isEmpty else { return false }
            state.exitFocusReadingMode()
            state.searchQuery = text
            state.runSearch()
            return true
        case .copySelection:
            return state.copySelection(state.contextText(at: point).selection)
        case .highlightSelection, .underlineSelection, .strikeoutSelection:
            guard state.canEditAnnotations, let command = markupCommands.first(where: { $0.add == action })
            else { return false }
            let target = state.contextText(at: point)
            guard target.marks[command.kind] == nil else { return false }
            let color = command.kind == .highlight ? state.annotationColor : AppState.annotationPalette[0].color
            return state.addAnnotation(over: target.selection, kind: command.kind, color: color)
        case .removeHighlight, .removeUnderline, .removeStrikeout:
            guard let command = markupCommands.first(where: { $0.remove == action }) else { return false }
            return state.removeMarkup(command.kind, at: point) {
                let alert = NSAlert()
                alert.alertStyle = .warning
                alert.messageText = String(localized: "Remove this markup and its note?", bundle: readerResources)
                alert.informativeText = String(localized: "The attached note and any replies will also be removed.", bundle: readerResources)
                alert.addButton(withTitle: String(localized: "Cancel", bundle: readerResources))
                alert.addButton(withTitle: command.removeTitle).hasDestructiveAction = true
                return alert.runModal() == .alertSecondButtonReturn
            }
        case .addNoteToSelection:
            guard state.beginInlineNote(at: point) else { return false }
            if let note {
                state.updateEditingText(note)
                return state.commitTextEditing()
            }
            return true
        case .translateSelection:
            guard let selection = state.contextText(at: point).selection else { return false }
            return state.performTranslationAction(for: selection)
        case .openLink:
            guard state.link(at: point) != nil else { return false }
            return state.followLink(at: point)
        case .copyLink:
            guard let uri = state.link(at: point)?.uri, !uri.isEmpty else { return false }
            NSPasteboard.general.clearContents()
            return NSPasteboard.general.setString(uri, forType: .string)
        case .stickyNote, .textBox, .pen:
            guard state.canPlaceFillSignAnnotation, !state.contentEditEnabled,
                  state.commitTextEditing() else { return false }
            state.cancelRegionSelection()
            state.cancelActiveAnnotationTool()
            if action != .pen, state.pageIndex(at: point) != nil {
                return action == .stickyNote
                    ? state.placeOrOpenStickyNote(atContentPoint: point)
                    : state.placeOrOpenTextBox(atContentPoint: point)
            }
            state.exitFocusReadingMode()
            if !state.annotationToolsVisible { state.toggleAnnotationTools() }
            switch action {
            case .stickyNote: state.annotationTool = .note
            case .textBox: state.annotationTool = .textBox
            default: state.annotationTool = .pen
            }
            return true
        case .bookmark:
            guard state.canEditAnnotations, let hit = state.pagePoint(atContentPoint: point) else { return false }
            return state.addBookmark(onPage: hit.page, yPt: hit.point.y)
        case .back: return state.goBack()
        case .forward: return state.goForward()
        case .find: state.focusDocumentSearch()
        case .fitWidth: state.zoomFitWidth()
        case .fitPage: state.zoomFitPage()
        case .focusMode: state.toggleFocusReadingMode()
        case .rotatePage(let page, let clockwise):
            guard state.canPageEdit, state.document != nil else { return false }
            // Selecting the page first is the same step the thumbnail menu takes: the page
            // commands act on the page selection, and the reader's right-click names one page.
            state.selectPage(page, extending: false, toggling: false)
            state.rotateSelectedPages(clockwise: clockwise)
            return true
        case .extractPage(let page):
            guard state.canPageEdit else { return false }
            state.selectPage(page, extending: false, toggling: false)
            state.presentExtractPagesPanel()
        }
        return true
    }

    /// Builds the AppKit-backed command list rendered by the LyraReader menu panel, or `nil` when
    /// there is nothing to offer. AppKit does not present this as a system menu.
    ///
    /// Notes begin an inline editing session; the other commands run through
    /// ``perform(_:state:at:note:)``.
    @MainActor
    public static func menu(
        state: AppState,
        at point: CGPoint
    ) -> NSMenu? {
        let sections = sections(state: state, at: point)
        guard !sections.isEmpty else { return nil }

        let menu = NSMenu()
        // The item list already decided what is available; AppKit must not enable an item the
        // reader cannot use (or disable one it can) behind our back.
        menu.autoenablesItems = false

        for (sectionIndex, section) in sections.enumerated() {
            if sectionIndex > 0 { menu.addItem(.separator()) }
            for item in section {
                let handler = ContextMenuHandler { [weak state] in
                    guard let state else { return }
                    _ = perform(item.action, state: state, at: point)
                }
                let menuItem = NSMenuItem(
                    title: item.title,
                    action: #selector(ContextMenuHandler.invoke),
                    keyEquivalent: ""
                )
                menuItem.target = handler
                // NSMenuItem's target is not retained; the handler travels with the item.
                menuItem.representedObject = handler
                menuItem.isEnabled = item.isEnabled
                let icon: String
                switch item.action {
                case .copySelection, .copyAnnotation: icon = "doc.on.doc"
                case .pasteAnnotation: icon = "doc.on.clipboard"
                case .lookUpSelection: icon = "book"
                case .findSelection, .find: icon = "magnifyingglass"
                case .highlightSelection: icon = "highlighter"
                case .removeHighlight, .removeUnderline, .removeStrikeout: icon = "eraser"
                case .underlineSelection: icon = "underline"
                case .strikeoutSelection: icon = "strikethrough"
                case .addNoteToSelection: icon = "text.bubble"
                case .translateSelection: icon = "character.bubble"
                case .openLink: icon = "link"
                case .copyLink: icon = "doc.on.doc"
                case .stickyNote: icon = "note.text"
                case .textBox: icon = "textformat.alt"
                case .pen: icon = "pencil.tip"
                case .bookmark: icon = "bookmark"
                case .back: icon = "chevron.left"
                case .forward: icon = "chevron.right"
                case .fitWidth: icon = "arrow.left.and.right"
                case .fitPage: icon = "arrow.up.left.and.arrow.down.right"
                case .focusMode: icon = "viewfinder"
                case .rotatePage(_, let clockwise): icon = clockwise ? "rotate.right" : "rotate.left"
                case .extractPage: icon = "square.and.arrow.up"
                }
                menuItem.image = NSImage(systemSymbolName: icon, accessibilityDescription: nil)
                switch item.action {
                case .copySelection, .copyAnnotation: menuItem.keyEquivalent = "c"
                case .pasteAnnotation: menuItem.keyEquivalent = "v"
                case .find: menuItem.keyEquivalent = "f"
                case .back: menuItem.keyEquivalent = "["
                case .forward: menuItem.keyEquivalent = "]"
                case .fitWidth: menuItem.keyEquivalent = "9"
                default: break
                }
                menu.addItem(menuItem)
            }
        }
        return menu
    }
}

/// Retains the closure behind one `NSMenuItem` for as long as the item lives.
@MainActor
private final class ContextMenuHandler: NSObject {
    private let handler: () -> Void

    init(_ handler: @escaping () -> Void) {
        self.handler = handler
    }

    @objc func invoke() {
        handler()
    }
}

// MARK: - Thumbnail context menu

/// One command a right-click on a sidebar thumbnail offers.
///
/// Same rule as the canvas menu: the cases are existing commands. "Open in current window" is
/// ``AppState/gotoPage(_:)``, and "Open in new window" is the window registry's new-window path
/// (the same one a drop on the sidebar uses) — not a second loader.
public enum PageContextMenuAction: Equatable, Sendable {
    case openInCurrentWindow(Int)
    case openInNewWindow(Int)
    case selectPage(Int)
    case selectRangeTo(Int)
    case rotate(Int, clockwise: Bool)
    case resetRotation(Int)
    case insertBlankPage(Int, before: Bool)
    case deletePage(Int)
    case extractPage(Int)
}

public struct PageContextMenuItem: Equatable, Sendable {
    public let title: String
    public let action: PageContextMenuAction
    public let isEnabled: Bool
}

/// The thumbnail strip's right-click menu.
///
/// The page operations carry the same preconditions as the Pages menu
/// (`AppState.canPageEdit`, at least one page left to delete); an unavailable command is omitted
/// rather than shown dead. Selection commands stay available so the reader can build the page
/// selection the operations act on.
public enum PageContextMenu {
    @MainActor
    public static func sections(
        state: AppState,
        page: Int,
        canOpenNewWindow: Bool
    ) -> [[PageContextMenuItem]] {
        guard let document = state.document, page >= 0, page < document.pageCount else {
            return []
        }
        var sections: [[PageContextMenuItem]] = []

        var windowItems: [PageContextMenuItem] = [
            PageContextMenuItem(
                title: "Open in Current Window",
                action: .openInCurrentWindow(page),
                isEnabled: true
            ),
        ]
        if canOpenNewWindow {
            windowItems.append(PageContextMenuItem(
                title: "Open in New Window",
                action: .openInNewWindow(page),
                isEnabled: true
            ))
        }
        sections.append(windowItems)

        sections.append([
            PageContextMenuItem(
                title: "Select Page", action: .selectPage(page), isEnabled: true),
            PageContextMenuItem(
                title: "Select Range to Here", action: .selectRangeTo(page), isEnabled: true),
        ])

        var editItems: [PageContextMenuItem] = [
            PageContextMenuItem(
                title: "Rotate 90° Clockwise",
                action: .rotate(page, clockwise: true),
                isEnabled: state.canPageEdit
            ),
            PageContextMenuItem(
                title: "Rotate 90° Anticlockwise",
                action: .rotate(page, clockwise: false),
                isEnabled: state.canPageEdit
            ),
            PageContextMenuItem(
                title: "Reset Rotation to Original",
                action: .resetRotation(page),
                isEnabled: state.canPageEdit
            ),
            PageContextMenuItem(
                title: "Insert Blank Page Before",
                action: .insertBlankPage(page, before: true),
                isEnabled: state.canPageEdit
            ),
            PageContextMenuItem(
                title: "Insert Blank Page After",
                action: .insertBlankPage(page, before: false),
                isEnabled: state.canPageEdit
            ),
            PageContextMenuItem(
                title: "Delete Page…",
                action: .deletePage(page),
                // A PDF must keep one page; the command itself refuses the last one, and the
                // menu should not offer a refusal it already knows.
                isEnabled: state.canPageEdit && document.pageCount > 1
            ),
        ]
        editItems.append(PageContextMenuItem(
            title: "Extract This Page…",
            action: .extractPage(page),
            isEnabled: state.canPageEdit
        ))
        sections.append(editItems)
        return sections
    }

    /// Runs one item through the command it names. `newWindow` is the registry path, injected so
    /// this type never creates a window itself.
    @MainActor
    @discardableResult
    public static func perform(
        _ action: PageContextMenuAction,
        state: AppState,
        newWindow: (URL, Int) -> Bool
    ) -> Bool {
        switch action {
        case .openInCurrentWindow(let page):
            guard state.document != nil else { return false }
            state.selectPage(page, extending: false, toggling: false)
            state.gotoPage(page)
            return true
        case .openInNewWindow(let page):
            guard let url = state.document?.url else { return false }
            return newWindow(url, page)
        case .selectPage(let page):
            state.selectPage(page, extending: false, toggling: false)
            return true
        case .selectRangeTo(let page):
            state.selectPage(page, extending: true, toggling: false)
            return true
        case .rotate(let page, let clockwise):
            guard state.canPageEdit else { return false }
            state.selectPage(page, extending: false, toggling: false)
            state.rotateSelectedPages(clockwise: clockwise)
            return true
        case .resetRotation(let page):
            guard state.canPageEdit else { return false }
            state.selectPage(page, extending: false, toggling: false)
            state.resetSelectedPageRotations()
            return true
        case .insertBlankPage(let page, let before):
            guard state.canPageEdit else { return false }
            state.selectPage(page, extending: false, toggling: false)
            state.insertBlankPage(before: before)
            return true
        case .deletePage(let page):
            guard state.canPageEdit else { return false }
            state.selectPage(page, extending: false, toggling: false)
            state.confirmDeleteSelectedPages()
            return true
        case .extractPage(let page):
            guard state.canPageEdit else { return false }
            state.selectPage(page, extending: false, toggling: false)
            state.presentExtractPagesPanel()
            return true
        }
    }

    /// Builds the AppKit menu the thumbnail strip shows, from the same items ``sections``
    /// decides. The drag overlay owns the pointer now, so this is where the thumbnail's
    /// right-click menu is attached; it must not grow a second command list.
    @MainActor
    public static func menu(
        state: AppState,
        page: Int,
        canOpenNewWindow: Bool,
        newWindow: @escaping (URL, Int) -> Bool
    ) -> NSMenu? {
        let sections = sections(state: state, page: page, canOpenNewWindow: canOpenNewWindow)
        guard !sections.isEmpty else { return nil }

        let menu = NSMenu()
        menu.autoenablesItems = false
        for (sectionIndex, section) in sections.enumerated() {
            if sectionIndex > 0 { menu.addItem(.separator()) }
            for item in section {
                let handler = ContextMenuHandler { [weak state] in
                    guard let state else { return }
                    _ = perform(item.action, state: state, newWindow: newWindow)
                }
                let menuItem = NSMenuItem(
                    title: item.title,
                    action: #selector(ContextMenuHandler.invoke),
                    keyEquivalent: ""
                )
                menuItem.target = handler
                menuItem.representedObject = handler
                menuItem.isEnabled = item.isEnabled
                menu.addItem(menuItem)
            }
        }
        return menu
    }
}
