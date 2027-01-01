import AppKit
import SwiftUI

/// The order is local to the document pane. An explicit close removes its
/// entry, so Escape never brings a replaced toolbar or a dismissed drawer back.
struct ReaderDismissals {
    enum Layer: Equatable {
        case row(SecondaryRow), assistant, performance, search, overview, preview, annotationTool
    }

    private(set) var layers: [Layer] = []

    mutating func set(_ layer: Layer, visible: Bool) {
        layers.removeAll { $0 == layer }
        if visible { layers.append(layer) }
    }
}

extension AppState {
    public func focusDocumentSearch() {
        guard document != nil else { return }
        exitFocusReadingMode()
        pageOverviewVisible = false
        searchFocusRequested = true
    }

    func dismissLatestReaderLayer() -> Bool {
        guard let layer = dismissals.layers.last else { return false }
        switch layer {
        case .preview: closeReferencePreview()
        case .annotationTool: cancelActiveAnnotationTool()
        case .search: clearSearch()
        case .overview: pageOverviewVisible = false
        case .assistant: rightPanelVisible = false
        case .performance: togglePerformancePanel()
        case .row(.annotations):
            if !cancelActiveAnnotationTool() { annotationToolsVisible = false }
        case .row(.fillAndSign):
            if !cancelActiveAnnotationTool() { fillAndSignVisible = false }
        case .row(.export): exportVisible = false
        case .row(.lyra): aiToolsVisible = false
        case .row(.contentEdit):
            if !cancelContentTool() {
                if contentEditSelection != nil { contentEditSelection = nil }
                else { toggleContentEditing() }
            }
        }
        return true
    }
}

extension ReaderSession {
    /// Use the tab strip's close path, including its unsaved-changes prompt.
    /// The blank homepage can also sit in front of parked tabs.
    public func closeCurrentTabOrWindow() {
        guard let window, window.attachedSheet == nil else { return }
        let reader = commandState
        if let index = reader.activeTabIndex {
            reader.closeTab(index)
        } else if let last = reader.tabs.indices.last {
            reader.selectTab(last)
        } else if let secondary = split?.secondaryState, !state.tabs.isEmpty || !secondary.tabs.isEmpty {
            activateSplitPane(reader === state ? .secondary : .primary)
        } else {
            window.performClose(nil)
        }
    }

    // Handle Find before AppKit's standard Find submenu or the field editor.
    // Keep the Lyra split shortcut available even while the sidebar is closed.
    func consumeReaderKey(_ event: NSEvent, pasteboard: NSPasteboard = .general) -> Bool {
        guard event.type == .keyDown, let window, event.window === window,
              window.attachedSheet == nil else { return false }
        let modifiers = event.modifierFlags.intersection([.shift, .control, .option, .command])
        if modifiers == [.option, .command], event.charactersIgnoringModifiers == "\\", canSplitWithLyra {
            if !event.isARepeat { splitWithLyra() }
            return true
        }
        guard modifiers == .command else { return consumeReaderEscape(event) }
        let key = event.charactersIgnoringModifiers?.lowercased()
        switch key {
        case "c", "v":
            let reader = commandState
            guard let canvas = reader.attachedCanvas, canvas.window === window,
                  !(window.firstResponder is NSText), !(window.firstResponder is ContentEditorView),
                  !reader.contentEditEnabled, !reader.pageOverviewVisible,
                  reader.formFocusedFieldID == nil else { return false }
            if key == "c" {
                guard reader.selection == nil else { return false }
                return reader.copyAnnotation(to: pasteboard)
            }
            guard reader.pasteAnnotationFromKeyboard(pointer: canvas.pointerContentPoint,
                                                     from: pasteboard) else { return false }
            window.makeFirstResponder(canvas)
        case "f" where commandState.document != nil:
            commandState.focusDocumentSearch()
        case "w":
            if !event.isARepeat { closeCurrentTabOrWindow() }
        default: return false
        }
        return true
    }

    /// Leave sheets, menus, text composition, live canvas tools and the
    /// dedicated Focus Mode handler in control of their own Escape.
    func consumeReaderEscape(_ event: NSEvent) -> Bool {
        guard event.type == .keyDown, event.keyCode == 53,
              event.modifierFlags.intersection([.shift, .control, .option, .command]).isEmpty,
              let window, event.window === window, window.attachedSheet == nil,
              !TabDragCoordinator.shared.isDragging else { return false }
        let reader = commandState
        guard !reader.focusReadingMode, !reader.regionSelectionArmed,
              reader.editingAnnotationID == nil, !reader.contentTextEditing,
              reader.formFocusedFieldID == nil, reader.formOpenChoiceFieldID == nil
        else { return false }
        if let text = window.firstResponder as? NSText {
            guard let input = text as? AIReadingTextView, !input.hasMarkedText(),
                  reader.effectiveRightPanelVisible, split?.mode != .lyra else { return false }
        }
        if window.firstResponder is ContentEditorView, reader.dismissals.layers.last == .row(.contentEdit) {
            return false
        }
        guard !event.isARepeat else { return !reader.dismissals.layers.isEmpty }
        if window.firstResponder is MetalCanvasView,
           reader.annotationTool != .select || reader.armedFillSignTool != nil || reader.selectedAnnotationID != nil {
            // Let the existing canvas path cancel live strokes and placement gestures.
            switch reader.dismissals.layers.last {
            case .row, .annotationTool: return false
            default: break
            }
        }
        guard reader.dismissLatestReaderLayer() else { return false }
        if let canvas = reader.attachedCanvas, canvas.window === window {
            window.makeFirstResponder(canvas)
        }
        return true
    }
}

/// Both toolbar widths and the secondary document use the same native field.
/// A focus request survives the toolbar being mounted after leaving Focus Mode.
struct ReaderSearchField: NSViewRepresentable {
    @ObservedObject var state: AppState

    func makeNSView(context: Context) -> Field {
        let field = Field()
        field.isBordered = false
        field.drawsBackground = false
        field.focusRingType = .none
        field.font = .systemFont(ofSize: 12)
        field.textColor = LyraReaderTheme.textPrimaryColor
        field.placeholderString = aiReadingLabel("Search")
        field.setAccessibilityLabel(aiReadingLabel("Search"))
        field.usesSingleLineMode = true
        field.cell?.isScrollable = true
        field.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
        field.delegate = field
        return field
    }

    func updateNSView(_ field: Field, context: Context) {
        field.reader = state
        if field.stringValue != state.searchQuery && (field.currentEditor() as? NSTextView)?.hasMarkedText() != true {
            field.stringValue = state.searchQuery
        }
        if state.searchFocusRequested { field.scheduleFocus() }
    }

    final class Field: NSTextField, NSTextFieldDelegate {
        weak var reader: AppState?

        override func viewDidMoveToWindow() {
            super.viewDidMoveToWindow()
            if reader?.searchFocusRequested == true { scheduleFocus() }
        }

        func scheduleFocus() {
            DispatchQueue.main.async { [weak self] in
                guard let self, let reader, reader.searchFocusRequested,
                      let window, !isHiddenOrHasHiddenAncestor, bounds.width > 0,
                      window.attachedSheet == nil else { return }
                reader.searchFocusRequested = false
                if window.makeFirstResponder(self) { selectText(nil) }
            }
        }

        func controlTextDidChange(_ notification: Notification) {
            reader?.searchQuery = stringValue
        }

        func control(_ control: NSControl, textView: NSTextView, doCommandBy selector: Selector) -> Bool {
            guard let reader, !textView.hasMarkedText() else { return false }
            switch selector {
            case #selector(NSResponder.insertNewline(_:)):
                reader.searchQuery = stringValue
                reader.pageOverviewVisible = false
                reader.runSearch()
            case #selector(NSResponder.cancelOperation(_:)):
                stringValue = ""
                reader.clearSearch()
                window?.makeFirstResponder(reader.attachedCanvas)
            default: return false
            }
            return true
        }
    }
}
