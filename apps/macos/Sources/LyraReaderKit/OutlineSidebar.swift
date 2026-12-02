import AppKit
import SwiftUI

/// Disclosure belongs to the user. Scrolling tracks the nearest visible ancestor without
/// opening any branches, so a long outline remains a compact, first-level list by default.
struct OutlineSidebar: View {
    @ObservedObject var state: AppState
    @State private var expanded: Set<Int> = []

    var body: some View {
        let rows = OutlineNavigation.rows(for: state.outline)
        let visible = OutlineNavigation.visibleRows(rows, expanded: expanded)
        let position = state.outlineReadingPosition
        let active = OutlineNavigation.activeRow(in: rows, page: position.page, yPt: position.yPt)
        let selected = OutlineNavigation.visibleActiveRow(active, rows: rows, visible: visible)
        ScrollViewReader { scroll in
            ScrollView {
                LazyVStack(spacing: 0) {
                    ForEach(visible) { row in
                        outlineRow(row, selected: row.id == selected)
                            .id(row.id)
                    }
                }
                .padding(.horizontal, 8)
            }
            .task(id: selected) {
                guard let selected else { return }
                await Task.yield()
                guard !Task.isCancelled else { return }
                scroll.scrollTo(selected)
            }
        }
    }

    private func toggle(_ row: OutlineNavigation.Row) {
        if !expanded.insert(row.id).inserted { expanded.remove(row.id) }
    }

    private func outlineRow(_ row: OutlineNavigation.Row, selected: Bool) -> some View {
        HStack(alignment: .top, spacing: 3) {
            if row.hasChildren {
                Button { toggle(row) } label: {
                    Image(systemName: expanded.contains(row.id) ? "chevron.down" : "chevron.right")
                        .font(.system(size: 10, weight: .semibold))
                        .frame(width: 20, height: 32)
                        .contentShape(Rectangle())
                }
                .buttonStyle(.plain)
                .modifier(ReaderPointingHand())
                .accessibilityLabel("\(expanded.contains(row.id) ? "Collapse" : "Expand") \(row.entry.title)")
                .accessibilityValue(expanded.contains(row.id) ? "Expanded" : "Collapsed")
                .accessibilityIdentifier("outline.disclosure.\(row.id)")
                .background(OutlineControlProbe(id: "disclosure.\(row.id)", selected: false))
            } else {
                Color.clear.frame(width: 20, height: 32).accessibilityHidden(true)
            }
            Button {
                if row.entry.page != nil { state.gotoOutlineEntry(row.entry) }
                else if row.hasChildren { toggle(row) }
            } label: {
                HStack(alignment: .firstTextBaseline, spacing: 8) {
                    Text(row.entry.title)
                        .font(.system(size: 14, weight: selected ? .semibold : .regular))
                        .multilineTextAlignment(.leading)
                        .fixedSize(horizontal: false, vertical: true)
                    Spacer(minLength: 0)
                    if let page = row.entry.page {
                        Text("\(page + 1)")
                            .font(.system(size: 12, weight: selected ? .semibold : .regular))
                            .monospacedDigit()
                            .foregroundStyle(selected ? LyraReaderTheme.selectedFg : LyraReaderTheme.textSecondary)
                    }
                }
                .padding(.vertical, 8)
                .frame(maxWidth: .infinity, minHeight: 36, alignment: .leading)
                .contentShape(Rectangle())
            }
            .buttonStyle(.plain)
            .modifier(ReaderPointingHand())
            .disabled(row.entry.page == nil && !row.hasChildren)
            .accessibilityIdentifier("outline.row.\(row.id)")
            .accessibilityValue(selected ? "Current section" : "")
            .background(OutlineControlProbe(id: "row.\(row.id)", selected: selected))
        }
        .foregroundStyle(selected ? LyraReaderTheme.selectedFg : LyraReaderTheme.textPrimary)
        .padding(.leading, row.indentPt)
        .padding(.trailing, 8)
        .frame(maxWidth: .infinity, alignment: .leading)
        .background(selected ? LyraReaderTheme.selectedBg : .clear)
        .overlay(alignment: .bottom) { LyraReaderTheme.separator.frame(height: 0.5) }
    }
}

/// Click-through geometry for the native mouse and appearance regression checks.
final class OutlineControlMarker: NSView {
    var id = ""
    var selected = false
    override func hitTest(_ point: NSPoint) -> NSView? { nil }
}

private struct OutlineControlProbe: NSViewRepresentable {
    let id: String
    let selected: Bool
    func makeNSView(context: Context) -> OutlineControlMarker { OutlineControlMarker() }
    func updateNSView(_ view: OutlineControlMarker, context: Context) {
        view.id = id
        view.selected = selected
    }
}

extension AppState {
    /// Read the viewport's page-local position through the display segments so page tears,
    /// facing pages and zoom do not confuse two headings on the same PDF page.
    var outlineReadingPosition: (page: Int, yPt: CGFloat) {
        let page = max(0, currentPage - 1)
        let top = scrollYPt + documentInsetPt
        let segments = canvasPageSegments.filter { $0.index == page }
        guard let segment = segments.first(where: { $0.topPt + $0.heightPt > top }) ?? segments.last else {
            return (page, 0)
        }
        return (page, segment.sourceTopPt + max(0, top - segment.topPt))
    }
}
