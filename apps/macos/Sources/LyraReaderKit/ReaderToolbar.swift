import AppKit
import SwiftUI
import UniformTypeIdentifiers

/// Full-width document tabs sit above all commands, independently of the sidebar.
///
/// The row uses one set of numbers, ``TabRowLayout``: the traffic lights (positioned by
/// ``ReaderTitlebarLayout``), the tab titles, their close affordances and the plus button all
/// share the 44 pt row's centre line. The tab's *whole* rectangle selects it; only the 24 pt
/// close affordance on the right closes it, and its 4 pt right-hand padding still selects. The
/// gaps and the strip's own padding are owned by ``TabStripPressGuard``; only the explicit
/// ``ReaderWindowDragArea`` to the right of the tab strip starts an AppKit window drag.
public struct TabStrip: View {
    public static let height: CGFloat = TabRowLayout.height

    @ObservedObject public var state: AppState
    /// The process-wide drag: it resolves drops on another window's strip and outside every strip.
    @ObservedObject private var dragCoordinator = TabDragCoordinator.shared
    /// The drag in flight, if any. `nil` means no tab is being dragged.
    @State private var tabDrag: TabDragSession?
    @State private var draggingID: UUID?
    @State private var renamingID: UUID?
    @State private var tabOriginX = TabRowLayout.tabStripHorizontalPadding

    // Changes to either set of tabs (including a background rename or close)
    // must redraw this strip even when the command target stays the same.
    @ObservedObject private var secondary: AppState
    private var partner: AppState? { secondary === state ? nil : secondary }
    private let paneActive: Bool
    private let swapped: Bool

    public init(state: AppState, partner: AppState? = nil, paneActive: Bool = true, swapped: Bool = false) {
        self.paneActive = paneActive
        self.state = state
        self.secondary = partner ?? state
        self.swapped = swapped
    }

    public var body: some View {
        let row = state.tabStripItems(partner: partner, swapped: swapped)
        let active = paneActive ? state : partner ?? state
        let linked = row.count >= 2 && state.activeTabID != nil && partner?.activeTabID != nil
        return GeometryReader { geometry in
            // Reserve the add button and a small draggable gap before dividing the remaining
            // space equally. Filename length never participates in a tab's width.
            let count = CGFloat(max(1, row.count))
            let available = max(0, geometry.size.width - 20 - 24 - 6)
            let tabWidth = min(TabRowLayout.maximumTabWidth,
                               max(TabRowLayout.minimumTabWidth,
                                   (available - 32 - CGFloat(row.count) * 4) / count))
            let stripWidth = min(available, CGFloat(row.count) * (tabWidth + 4) + 32)
            // One indicator for three sources: the local drag while the pointer is over this
            // strip, the target-window indicator while another window's drag hovers here, and
            // nothing while that drag is over a third strip or off every strip.
            let hover = dragCoordinator.hover
            let indicatorX: CGFloat? = {
                if let hover, hover.state === state || hover.state === partner {
                    return TabReorder.indicatorX(
                        insertionIndex: hover.visibleGap ?? hover.insertionIndex, tabWidth: tabWidth,
                        tabCount: row.count)
                }
                if hover != nil { return nil }
                if let tabDrag, tabDrag.isInsideStrip { return tabDrag.indicatorX }
                return nil
            }()
            HStack(spacing: 0) {
                TabStripPressGuard()
                    .frame(width: TabRowLayout.tabStripHorizontalPadding,
                           height: TabRowLayout.height)
                ScrollViewReader { scroll in
                    ScrollView(.horizontal, showsIndicators: false) {
                        HStack(alignment: .center, spacing: 0) {
                            ForEach(row) { item in
                                let first = linked && item.id == row.first?.id
                                let second = linked && item.id == row[1].id
                                tabItem(item.tab, index: item.index, width: tabWidth, state: item.owner,
                                        paneActive: item.owner === active, linkedLeft: first, linkedRight: second)
                                    .id(item.id)
                                    .transition(.opacity)
                                // The 4 pt between two tabs, and between the last tab and the
                                // + button, is tab-row whitespace: it swallows presses instead
                                // of letting AppKit move the window from it.
                                TabStripPressGuard()
                                    .frame(width: TabRowLayout.tabSpacing,
                                           height: TabRowLayout.height)
                            }
                            Button { active.showHome() } label: { Image(systemName: "plus") }
                                .lyraToolStyle()
                                .frame(width: TabRowLayout.plusButtonSize,
                                       height: TabRowLayout.plusButtonSize, alignment: .center)
                                .help("New Tab")
                                .accessibilityLabel("New Tab").id("new-tab")
                        }
                        .frame(height: TabRowLayout.height)
                        .overlay(alignment: .leading) {
                            if linked, let session = state.readerSession {
                                SplitTabMenu(session: session)
                                    .frame(width: 36)
                                    .offset(x: tabWidth + TabRowLayout.tabSpacing / 2 - 18)
                            }
                        }
                        // The full row accepts drops, but insertion indices start at the
                        // first tab, whose position follows the horizontal scroll offset.
                        .onGeometryChange(for: CGFloat.self) {
                            $0.frame(in: .named(TabReorder.coordinateSpaceName)).minX
                        } action: { tabOriginX = $0 }
                        .overlay(alignment: .topLeading) {
                            if let indicatorX {
                                Capsule()
                                    .fill(LyraReaderTheme.accent)
                                    .frame(width: 3, height: TabRowLayout.contentHeight)
                                    .offset(x: max(0, indicatorX - 1.5),
                                            y: (TabRowLayout.height - TabRowLayout.contentHeight) / 2)
                                    .allowsHitTesting(false)
                                    .accessibilityHidden(true)
                            }
                        }
                    }
                    .frame(height: TabRowLayout.height)
                    .onChange(of: active.activeTabID) { _, id in
                        guard let id else { return }
                        if linked { scroll.scrollTo(row[0].id, anchor: .leading) }
                        else if id == row.last?.id { scroll.scrollTo("new-tab", anchor: .trailing) }
                        else { scroll.scrollTo(id) }
                    }
                }
                .frame(width: stripWidth)
                // The 6 pt between the scrolling tabs and the explicit drag area is part of the
                // tab strip too: a press there must not move the window.
                TabStripPressGuard()
                    .frame(width: 6, height: TabRowLayout.height)
                ReaderWindowDragArea().frame(minWidth: 24, maxWidth: .infinity, maxHeight: .infinity)
                    .accessibilityHidden(true)
                TabStripPressGuard()
                    .frame(width: TabRowLayout.tabStripHorizontalPadding,
                           height: TabRowLayout.height)
            }
            .frame(height: TabRowLayout.height)
            .coordinateSpace(name: TabReorder.coordinateSpaceName)
            .background {
                if let partner {
                    ForEach(0..<2) { pane in
                        let owner = pane == 0 ? state : partner
                        TabDropZoneReporter(state: owner, tabWidth: tabWidth, tabCount: owner.tabs.count,
                                            tabOriginX: tabOriginX,
                                            slots: row.map { $0.owner === owner ? $0.index : nil },
                                            acceptsTrailingSpace: owner === active)
                    }
                } else {
                    TabDropZoneReporter(state: state, tabWidth: tabWidth, tabCount: row.count,
                                        tabOriginX: tabOriginX)
                }
            }
        }
        .frame(height: Self.height)
        .background(LyraReaderTheme.tabbarBg)
        .overlay(alignment: .bottom) { LyraReaderTheme.separator.frame(height: 1) }
        .onChange(of: active.activeTabID) { _, id in
            if renamingID != id { renamingID = nil }
        }
        // Clear the source placeholder and insertion line immediately when Escape cancels.
        .onChange(of: dragCoordinator.cancelGeneration) { _, _ in
            draggingID = nil
            tabDrag = nil
        }
    }

    /// One tab. The selection surface covers the whole rectangle; the close button is drawn on
    /// top of its right-hand end and takes only its own 24 pt. A native drag starts at 3 pt,
    /// so a click still selects while a drag never half-switches. The drag reorders the tab on
    /// drop. The row's blank space is owned by ``TabStripPressGuard``; the only AppKit
    /// window-drag area is the explicit one to the right of the strip.
    private func tabItem(_ tab: AppState.OpenTab, index: Int, width: CGFloat, state: AppState,
                         paneActive: Bool, linkedLeft: Bool, linkedRight: Bool) -> some View {
        let active = index == state.activeTabIndex
        let editing = active && renamingID == tab.id
        return ZStack(alignment: .trailing) {
            HStack(spacing: 4) {
                Image(systemName: active && state.isReadOnlyDocument ? "lock.doc" : "doc.text")
                if editing {
                    TabNameEditor(tab: tab, state: state) {
                        if renamingID == tab.id { renamingID = nil }
                    }
                } else {
                    Text(tab.title)
                        .lineLimit(1).truncationMode(.tail)
                }
                if active && state.isReadOnlyDocument {
                    Image(systemName: "lock.fill")
                        .font(.system(size: 8, weight: .semibold))
                        .foregroundStyle(LyraReaderTheme.warningFg)
                        .help(state.readOnlyReason ?? state.readOnlyBannerTitle)
                        .accessibilityLabel(state.isXfaDocument
                                            ? "XFA form, read-only"
                                            : "Signed PDF, read-only")
                }
                Spacer(minLength: 0)
            }
            .font(.system(size: 12, weight: active ? .medium : .regular))
            .padding(.leading, linkedRight ? 20 : 12)
            .padding(.trailing, TabRowLayout.closeButtonWidth
                     + TabRowLayout.closeButtonTrailingInset + (linkedLeft ? 22 : 6))
            .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .leading)
            .contentShape(Rectangle())
            .accessibilityElement(children: editing ? .contain : .ignore)
            .accessibilityLabel(tab.title)
            .accessibilityAddTraits(.isButton)
            .accessibilityValue(active ? (paneActive ? "Selected" : "Linked") : "")
            .accessibilityAction { state.activateTabPane(); state.selectTab(index) }

            Button { state.closeTab(index) } label: {
                Group {
                    if state.tabHasUnsavedChanges(index) {
                        // A little larger than lowercase title letters for a readable visual weight.
                        let diameter = NSFont.systemFont(ofSize: 12, weight: active ? .medium : .regular).xHeight * 1.15
                        Circle().fill(LyraReaderTheme.accent)
                            .frame(width: diameter, height: diameter)
                    } else {
                        Image(systemName: "xmark")
                            .font(.system(size: 10, weight: .semibold))
                            .foregroundStyle(active ? LyraReaderTheme.textPrimary : LyraReaderTheme.textSecondary)
                    }
                }
                .frame(width: TabRowLayout.closeButtonWidth, height: TabRowLayout.contentHeight, alignment: .center)
                .contentShape(Rectangle())
            }
            .buttonStyle(.plain)
            .padding(.trailing, TabRowLayout.closeButtonTrailingInset + (linkedLeft ? 16 : 0))
            .help(state.tabHasUnsavedChanges(index) ? "Unsaved changes · Close \(tab.title)" : "Close \(tab.title)")
            .accessibilityLabel("Close \(tab.title)")
        }
        .frame(width: width, height: TabRowLayout.height)
        // Keep a dimmed source slot while the floating preview follows the pointer.
        .opacity(draggingID == tab.id ? 0.35 : 1)
        .foregroundStyle(active && paneActive ? LyraReaderTheme.textPrimary : LyraReaderTheme.textSecondary)
        .background {
            if active {
                UnevenRoundedRectangle(topLeadingRadius: linkedRight ? 0 : 7, topTrailingRadius: linkedLeft ? 0 : 7)
                    .fill(LyraReaderTheme.raisedBg.opacity(paneActive ? 1 : 0.78))
                    .padding(.trailing, linkedLeft ? -TabRowLayout.tabSpacing : 0)
                    .padding(.top, (TabRowLayout.height - TabRowLayout.contentHeight) / 2)
            }
        }
        .overlay(alignment: .bottom) {
            if active && paneActive { LyraReaderTheme.accent.frame(height: 2) }
        }
        .overlay(alignment: .trailing) {
            if !active {
                LyraReaderTheme.controlBorder.opacity(0.45)
                    .frame(width: 1, height: 22).padding(.trailing, -2)
            }
        }
        .overlay {
            if !editing {
                TabDragInput(state: state, tabID: tab.id, closeInset: linkedLeft ? 16 : 0, beginRename: { renamingID = tab.id }) {
                    draggingID = $0 == nil ? nil : tab.id
                    tabDrag = $0
                }
                .frame(width: width, height: TabRowLayout.height)
                .accessibilityHidden(true)
            }
        }
        .help(tab.title)
    }

}

/// A shared toolbar needs equal room on both sides of the tools. Reporting that
/// ideal width lets ViewThatFits select the icon-only row before anything overlaps.
private struct SplitToolbarLayout: Layout {
    let spacing: CGFloat

    func sizeThatFits(proposal: ProposedViewSize, subviews: Subviews, cache: inout ()) -> CGSize {
        let sizes = subviews.map { $0.sizeThatFits(.unspecified) }
        let side = max(sizes[0].width, sizes[2].width) + spacing
        return CGSize(width: proposal.width ?? (2 * side + sizes[1].width),
                      height: sizes.map(\.height).max() ?? 0)
    }

    func placeSubviews(in bounds: CGRect, proposal: ProposedViewSize, subviews: Subviews, cache: inout ()) {
        let left = subviews[0].sizeThatFits(.unspecified).width
        let half = subviews[1].sizeThatFits(.unspecified).width / 2
        let right = subviews[2].sizeThatFits(.unspecified).width
        let center = max(bounds.minX + left + spacing + half,
                         min(bounds.midX, bounds.maxX - right - spacing - half))
        subviews[0].place(at: CGPoint(x: bounds.minX, y: bounds.midY), anchor: .leading, proposal: .unspecified)
        subviews[1].place(at: CGPoint(x: center, y: bounds.midY), anchor: .center, proposal: .unspecified)
        subviews[2].place(at: CGPoint(x: bounds.maxX, y: bounds.midY), anchor: .trailing, proposal: .unspecified)
    }
}

/// Reader controls and tool categories. Unimplemented commands have reserved, disabled
/// positions; existing annotation commands still act on the current selection.
///
/// The contextual second row (annotation tools, page overview) is no longer part of this
/// `VStack`: it is drawn over the canvas by ``ReaderSecondaryToolbar`` so that opening it does not
/// move the document. The primary row keeps its position and height.
struct ReaderToolbar: View {
    @ObservedObject var state: AppState
    var centersInWindow = false

    var body: some View {
        ViewThatFits(in: .horizontal) {
            primaryRow(compact: false)
            primaryRow(compact: true)
        }
        .background(ReaderTypographySample(role: .main))
        .padding(.horizontal, 12)
        .padding(.vertical, 7)
        .background(LyraReaderTheme.toolbarBg)
        .overlay(alignment: .bottom) { LyraReaderTheme.separator.frame(height: 1) }
        .lyraToolStyle()
        .fixedSize(horizontal: false, vertical: true)
    }

    @ViewBuilder private func primaryRow(compact: Bool) -> some View {
        let spacing: CGFloat = compact ? 3 : 7
        let tools = categories(compact: compact)
            .fixedSize(horizontal: true, vertical: false)
            .background(AnnotationToolbarFrameReader(id: "toolbar.categories"))
        if centersInWindow {
            SplitToolbarLayout(spacing: spacing) {
                navigation(compact: compact)
                tools
                search(compact: compact)
            }
        } else {
            HStack(spacing: spacing) {
                navigation(compact: compact)
                tools.frame(maxWidth: .infinity)
                search(compact: compact)
            }
        }
    }

    private func navigation(compact: Bool) -> some View {
        HStack(spacing: compact ? 3 : 7) {
            tool("Toggle sidebar", "sidebar.left", selected: state.sidebarVisible && !state.pageOverviewVisible) {
                if state.pageOverviewVisible {
                    state.pageOverviewVisible = false
                    state.sidebarVisible = true
                } else { state.sidebarVisible.toggle() }
            }
            tool("Page overview", "square.grid.2x2", selected: state.pageOverviewVisible) {
                state.pageOverviewVisible.toggle()
            }.disabled(state.document == nil)
            ReaderViewSettings(state: state)
            separator
            HStack(spacing: 0) {
                tool("Zoom out (⌘−)", "minus") { state.zoomOut() }
                LyraReaderMenu(title: "Zoom", items: zoomItems, leading: true) {
                    HStack(spacing: 4) {
                        Text("\(state.zoomPercent)%").monospacedDigit().fixedSize()
                        Image(systemName: "chevron.down").font(.system(size: 8))
                    }.font(.system(size: 12)).frame(minWidth: 60, minHeight: 32)
                }
                tool("Zoom in (⌘+)", "plus") { state.zoomIn() }
            }.disabled(state.pageOverviewVisible || state.document == nil)
            LyraReaderTheme.separator.frame(width: 1, height: 22)
                .background(AnnotationToolbarFrameReader(id: "toolbar.zoomDivider"))
                .padding(.leading, 4)
        }
    }

    private func categories(compact: Bool) -> some View {
        HStack(spacing: compact ? 3 : 7) {
            // Annotate is a mode toggle, not a menu: the icon and label are the whole button,
            // and the label is its last content (no trailing chevron, like Lyra).
            Button { state.toggleAnnotationTools() } label: {
                HStack(spacing: 6) {
                    Image(systemName: "highlighter")
                    if !compact {
                        Text("Annotate").modifier(ReaderToolbarFont(id: "toolbar.annotate.label", role: .main))
                            .background(AnnotationToolbarFrameReader(id: "toolbar.annotate.label"))
                    }
                }.padding(.horizontal, 6)
            }
            .lyraToolStyle(selected: state.annotationToolsVisible && !state.pageOverviewVisible)
            .help("Show annotation tools").accessibilityLabel("Annotation tools")
            .accessibilityValue(state.annotationToolsVisible ? "Expanded" : "Collapsed")
            .background(AnnotationToolbarFrameReader(id: "toolbar.annotate"))
            Button { state.toggleContentEditing() } label: {
                HStack(spacing: 6) {
                    Image(systemName: "character.cursor.ibeam")
                    if !compact {
                        Text("Edit").modifier(ReaderToolbarFont(id: "toolbar.edit.label", role: .main))
                            .background(AnnotationToolbarFrameReader(id: "toolbar.edit.label"))
                    }
                }.padding(.horizontal, 6)
            }.lyraToolStyle(selected: state.contentEditEnabled)
                .disabled(!state.canPageEdit)
                .help("Show PDF editing tools").accessibilityLabel("Edit")
                .accessibilityValue(state.contentEditEnabled ? "Expanded" : "Collapsed")
                .background(AnnotationToolbarFrameReader(id: "toolbar.edit"))
            // Fill & Sign is one of the four secondary rows, not a menu. Its button stays
            // selected while the row is open; the row's seven tools are the placement commands
            // #153 carried in a menu. Its inspector holds the per-tool options.
            Button { state.toggleFillAndSign() } label: {
                HStack(spacing: 6) {
                    Image(systemName: AnnotationToolbarLayout.fillAndSignIcon)
                    if !compact {
                        Text("Fill & Sign").modifier(ReaderToolbarFont(id: "toolbar.fillSign.label", role: .main))
                            .background(AnnotationToolbarFrameReader(id: "toolbar.fillSign.label"))
                    }
                }.padding(.horizontal, 6)
            }
            .lyraToolStyle(selected: state.fillAndSignVisible)
            .disabled(!state.canOpenFillAndSign)
            .help(state.fillAndSignHelp)
            .accessibilityLabel(AnnotationToolbarLayout.fillAndSignLabel)
            .accessibilityValue(state.fillAndSignVisible ? "Expanded" : "Collapsed")
            .background(AnnotationToolbarFrameReader(id: "toolbar.fillSign"))
            // Export is a row too. The glyph is a document with a download arrow, never the
            // system Share symbol (`square.and.arrow.up`) the old menu used.
            Button { state.toggleExport() } label: {
                HStack(spacing: 6) {
                    Image(systemName: AnnotationToolbarLayout.exportIcon)
                    if !compact {
                        Text("Export").modifier(ReaderToolbarFont(id: "toolbar.export.label", role: .main))
                            .background(AnnotationToolbarFrameReader(id: "toolbar.export.label"))
                    }
                }.padding(.horizontal, 6)
            }
            .lyraToolStyle(selected: state.exportVisible)
            .disabled(state.document == nil)
            .help("Export and save: Save, Save As, annotated and flattened copies, form copies, "
                  + "annotation export and Print")
            .accessibilityLabel("Export")
            .accessibilityValue(state.exportVisible ? "Expanded" : "Collapsed")
            .background(AnnotationToolbarFrameReader(id: "toolbar.export"))
            separator
            // The Lyra button is a mode toggle, not a menu: it keeps the icon and text and has
            // no trailing chevron. A chevron here read as a third control and stretched the
            // button's label past its text.
            Button { state.toggleAITools() } label: {
                HStack(spacing: 6) {
                    LyraAIIcon().frame(width: 20, height: 20)
                        .background(AnnotationToolbarFrameReader(id: "toolbar.lyra.icon"))
                    if !compact {
                        Text("Lyra").modifier(ReaderToolbarFont(id: "toolbar.lyra.label", role: .main))
                            .background(AnnotationToolbarFrameReader(id: "toolbar.lyra.label"))
                    }
                }.padding(.horizontal, 6)
            }
            .lyraToolStyle(selected: state.aiToolsVisible)
            .help("Show Lyra tools (⇧⌘A)")
            .accessibilityLabel("Lyra tools")
            .accessibilityValue(state.aiToolsVisible ? "Expanded" : "Collapsed")
            .keyboardShortcut("a", modifiers: [.command, .shift])
            .background(AnnotationToolbarFrameReader(id: "toolbar.lyra"))
        }
    }

    private var zoomItems: [LyraReaderMenuItem] {
        [
            LyraReaderMenuItem("Fit Width", icon: "arrow.left.and.right", shortcut: "⌘9") { state.zoomFitWidth() },
            LyraReaderMenuItem("Fit Page", icon: "arrow.up.left.and.arrow.down.right", shortcut: "⇧⌘9") { state.zoomFitPage() },
            LyraReaderMenuItem("Actual Size", icon: "1.magnifyingglass", shortcut: "⌘0") { state.zoomActual() },
            .separator("percentages"),
        ] + [50, 75, 100, 125, 150, 200].map { percent in
            LyraReaderMenuItem("\(percent)%", icon: "magnifyingglass", selected: state.zoomPercent == percent) {
                state.zoomToPreset(percent)
            }
        }
    }

    private func search(compact: Bool) -> some View {
        HStack(spacing: 5) {
            Image(systemName: "magnifyingglass").foregroundStyle(LyraReaderTheme.iconSecondary)
            ReaderSearchField(state: state).frame(maxWidth: .infinity)
            if !state.searchQuery.isEmpty {
                Button { state.clearSearch() } label: {
                    Image(systemName: "xmark.circle.fill")
                        .font(.system(size: 12))
                        .foregroundStyle(LyraReaderTheme.iconSecondary)
                        .frame(width: 20, height: 24)
                        .contentShape(Rectangle())
                }
                .buttonStyle(.plain)
                .accessibilityLabel("Clear search").help("Clear search")
            }
        }
        .padding(.leading, 9).padding(.trailing, 5)
        .frame(width: compact ? 140 : 190, height: 32)
        .background(LyraReaderTheme.fieldBg, in: RoundedRectangle(cornerRadius: 6))
        .overlay(RoundedRectangle(cornerRadius: 6).strokeBorder(LyraReaderTheme.controlBorder, lineWidth: 0.5))
        .background(AnnotationToolbarFrameReader(id: "toolbar.search"))
    }

    private var separator: some View { LyraReaderTheme.separator.frame(width: 1, height: 22).padding(.horizontal, 4) }

    private func tool(_ title: String, _ icon: String, selected: Bool = false,
                      action: @escaping () -> Void) -> some View {
        Button(action: action) { Image(systemName: icon) }
            .lyraToolStyle(selected: selected)
            .help(title).accessibilityLabel(title)
            .accessibilityValue(selected ? "Selected" : "")
    }

    private func pending(_ title: String, _ icon: String) -> some View {
        Button {} label: { Image(systemName: icon) }
            .disabled(true).help("\(title) · Coming soon").accessibilityLabel("\(title), coming soon")
    }
}

/// The one centered container every secondary sub-toolbar row is laid out in.
///
/// It owns the row's horizontal and vertical padding and its full slot height, and it puts the
/// controls in the scrollable, horizontally centered ``ReaderCenteredTools`` area. The reveal
/// belongs to ``ReaderSecondaryToolbarTransition``; this view only owns layout, and the hosted
/// probes measure this same view. A row must not bring another container, padding, frame,
/// background or animation of its own: that is what made the rows reveal differently.
struct ReaderSecondaryRow<Content: View>: View {
    @ViewBuilder var content: () -> Content

    var body: some View {
        ReaderCenteredTools { content() }
            .background(ReaderTypographySample(role: .row))
            .padding(.horizontal, ReaderSecondaryRowMetrics.horizontalPadding)
            .padding(.vertical, ReaderSecondaryRowMetrics.verticalPadding)
            .frame(height: ReaderChrome.secondaryToolbarHeightPt)
    }
}

/// The contextual second row, drawn **over** the canvas instead of above it.
///
/// Annotate, Edit, Fill & Sign, Export and Lyra are five branches of this one view, inside the
/// same ``ReaderSecondaryRow`` container, so they share one layout, one padding, one height and
/// one reveal. Page overview is the sixth branch and wins over the others, exactly like the row
/// that used to sit in ``ReaderToolbar``'s `VStack`: because every state feeds the same view,
/// turning page overview on while another row is open swaps the content in place - it cannot
/// stack a second overlay or leave the row's height empty.
///
/// The row is always laid out at `ReaderChrome.secondaryToolbarHeightPt` with an opaque panel
/// background and a bottom separator, so it reads as a floating row over the page and catches
/// clicks for its whole rectangle.
struct ReaderSecondaryToolbar: View {
    @ObservedObject var state: AppState
    @ObservedObject var model: AIAssistantModel

    var body: some View {
        ReaderSecondaryRow {
            // Every branch is inserted with an identity transition. The host's moving, clipped
            // height is the row's only reveal: without this, SwiftUI's default insertion
            // transition fades a branch in while the row slides, which is why Edit, Fill & Sign
            // and Export ghosted over the page while Annotate (the branch already on screen)
            // slid cleanly. The transition affects content insertion only; the 46 pt slot still
            // animates through the host.
            if state.pageOverviewVisible {
                OverviewTools(state: state).transition(.identity)
            } else if state.contentEditEnabled {
                contentEditRow.transition(.identity)
            } else if state.fillAndSignVisible {
                fillSignRow.transition(.identity)
            } else if state.exportVisible {
                exportRow.transition(.identity)
            } else if state.aiToolsVisible {
                lyraRow.transition(.identity)
            } else {
                annotationRow.transition(.identity)
            }
        }
        .background(ReaderChromeMarkerHost(kind: .secondaryToolbar))
        .background(LyraReaderTheme.panelBg)
        .overlay(alignment: .bottom) { LyraReaderTheme.separator.frame(height: 1) }
        .lyraToolStyle()
    }

    private var contentEditRow: some View {
        ContentEditToolRow(state: state)
    }

    private var fillSignRow: some View {
        FillSignToolRow(state: state)
    }

    private var exportRow: some View {
        ExportToolRow(state: state)
    }

    private var lyraRow: some View {
        LyraToolRow(state: state, model: model)
    }

    private var annotationRow: some View {
        AnnotationToolRow(state: state)
    }
}

/// A press in the tab row's own whitespace — the gaps between tabs, the strip's 10 pt horizontal
/// padding and the 6 pt before the explicit drag area — is swallowed here.
///
/// The row sits under a transparent titlebar. When a press lands on a view that does not opt out,
/// AppKit treats it as window background and moves the window, which is what made dragging from
/// blank tab-row space look like dragging the tab. A tab input already opts out for the tab's own
/// rectangle; this view owns the rest of the strip, so no gap falls through to the window. It does
/// nothing on press: the requirement is that the tab area never drags the window, not that a gap
/// selects a neighbouring tab.
struct TabStripPressGuard: NSViewRepresentable {
    func makeNSView(context: Context) -> TabStripPressGuardView { TabStripPressGuardView() }
    func updateNSView(_ nsView: TabStripPressGuardView, context: Context) {}
}

final class TabStripPressGuardView: NSView {
    override var mouseDownCanMoveWindow: Bool { false }
    override func acceptsFirstMouse(for event: NSEvent?) -> Bool { true }

    override func hitTest(_ point: NSPoint) -> NSView? {
        let local = convert(point, from: superview)
        return bounds.contains(local) ? self : nil
    }

    override func mouseDown(with event: NSEvent) {
        // A single press in the row's whitespace is swallowed. A double-click is the system
        // titlebar action, not a tab gesture, so it keeps working here just as it does in the
        // explicit drag area.
        if event.clickCount >= 2 { ReaderTitlebarDoubleClick.perform(on: window) }
    }

    override func scrollWheel(with event: NSEvent) {
        // The guard owns the pointer, not the scroll gesture. Two-finger horizontal scrolling
        // over a 4 pt gap must still move the strip; the padding guards outside the scroll view
        // fall back to the normal responder chain.
        if let scrollView = enclosingScrollView {
            scrollView.scrollWheel(with: event)
        } else {
            super.scrollWheel(with: event)
        }
    }
}

/// An explicit empty tab-bar region owns window dragging and the titlebar double-click action;
/// tab/close/open buttons keep their own pointer handling, and document drags continue to select
/// text in the Metal canvas.
/// In Focus Mode this surface covers only the narrow top edge.
struct ReaderWindowDragArea: NSViewRepresentable {
    func makeNSView(context: Context) -> NSView { ReaderTitlebarDragView() }
    func updateNSView(_ nsView: NSView, context: Context) {}
}

/// AI actions share the reader's contextual row; the sidebar displays only the chosen workspace.
///
/// This is the row's content only. The centered container, padding, height, background and
/// reveal all come from ``ReaderSecondaryRow``/``ReaderSecondaryToolbar`` like the other four
/// rows; adding them here is what made Lyra slide over a row that was already open while the
/// other rows swapped in place.
///
/// All five controls are one group. Interleaf is a page action, but it reads as the row's first
/// control, not as a separate toolbar: it uses the same 2 pt item spacing as every other pair.
struct LyraToolRow: View {
    @ObservedObject var state: AppState
    @ObservedObject var model: AIAssistantModel
    var body: some View {
        HStack(spacing: ReaderSecondaryRowMetrics.itemSpacing) {
            Button { state.rightPanelVisible = false; state.toggleRegionSelection() } label: {
                ReaderToolbarLabel(title: "Interleaf", id: "lyra.interleaf") {
                    InterleafIcon()
                }
            }.lyraToolStyle(selected: state.regionSelectionArmed)
                .disabled(!state.regionSelectionArmed && !state.canArmRegionSelection)
                .help("Select & Ask").accessibilityLabel("Interleaf · Select & Ask")
                .background(AnnotationToolbarFrameReader(id: "lyra.interleaf"))
            workspace("Summary", icon: "text.alignleft", tab: .summary)
            workspace("Translate", icon: "character.bubble", tab: .translation)
            workspace("Chat", icon: "bubble.left.and.bubble.right", tab: .chat)
            workspace("Reading notes", icon: "note.text", tab: .regions)
        }
    }
    private func workspace(_ title: String, icon: String, tab: AIAssistantTab) -> some View {
        Button {
            state.toggleAssistantWorkspace(tab, model: model)
        } label: {
            ReaderToolbarLabel(title: title, id: "lyra.\(tab.rawValue)") {
                if tab == .translation {
                    TranslationIcon()
                } else {
                    Image(systemName: icon)
                }
            }
        }
            .lyraToolStyle(selected: state.rightPanelVisible && model.selectedTab == tab)
            .disabled(state.document == nil).help(title).accessibilityLabel(title)
            .background(AnnotationToolbarFrameReader(id: "lyra.\(tab.rawValue)"))
    }
}

/// The row's inside width, so a labelled row can choose its compact layout instead of relying
/// on the scroll view's unbounded horizontal proposal.
private struct ReaderRowWidthKey: EnvironmentKey {
    static let defaultValue: CGFloat? = nil
}

extension EnvironmentValues {
    var readerRowWidth: CGFloat? {
        get { self[ReaderRowWidthKey.self] }
        set { self[ReaderRowWidthKey.self] = newValue }
    }
}

/// Centred at normal widths, horizontally scrollable when every tool cannot fit.
///
/// The scroll view proposes an unbounded width along its axis, so `ViewThatFits` rows would
/// always pick their label layout and then scroll. The viewport width is exposed to the content
/// as ``EnvironmentValues/readerRowWidth`` so the Fill & Sign and Export rows can constrain
/// their adaptive row to it and fall back to icons exactly when the labels do not fit.
struct ReaderCenteredTools<Content: View>: View {
    @ViewBuilder var content: () -> Content
    var body: some View {
        GeometryReader { geometry in
            ReaderToolsViewport(width: geometry.size.width, height: geometry.size.height,
                                content: content())
        }
    }
}

/// Interpolate the shared proposal, rather than each button's drawing position. A clicked
/// Button refreshes its pressed/selected label in a separate transaction; letting the label's
/// own frame interpolate can put its text at the destination while its icon is still moving.
/// Every child instead receives the same intermediate width and lays out immediately in it.
private struct ReaderToolsViewport<Content: View>: View, Animatable {
    nonisolated var width: CGFloat
    let height: CGFloat
    let content: Content

    nonisolated var animatableData: CGFloat {
        get { width }
        set { width = newValue }
    }

    var body: some View {
        ScrollView(.horizontal, showsIndicators: false) {
            content
                .frame(minWidth: width, minHeight: height)
                .environment(\.readerRowWidth, width)
        }
        // The viewport owns interpolation; pressed/hover changes must not start a second one.
        .transaction { $0.animation = nil }
    }
}

// The toolbar and its command checks share the same workspace selection action.
extension AppState {
    func toggleAssistantWorkspace(_ tab: AIAssistantTab, model: AIAssistantModel) {
        let close = rightPanelVisible && model.selectedTab == tab
        cancelRegionSelection()
        model.selectedTab = tab
        rightPanelVisible = !close
    }
}
