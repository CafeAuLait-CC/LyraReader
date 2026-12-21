import SwiftUI

struct OverviewTools: View {
    @ObservedObject var state: AppState
    @Environment(\.readerRowWidth) private var rowWidth

    var body: some View {
        let width = rowWidth ?? 0
        let count = state.pageSelection.count
        HStack(spacing: width < 420 ? 2 : 6) {
            Button { state.pageOverviewVisible = false } label: {
                Text("Done").font(ReaderToolbarTypography.rowLabelFont).fixedSize()
            }
            .help("Close page overview").accessibilityLabel("Done")
            LyraReaderTheme.separator.frame(width: 1, height: 18).padding(.horizontal, 5)
            Text(width < 350 ? "\(count)" : "\(count) selected")
                .font(ReaderToolbarTypography.rowLabelFont).monospacedDigit()
                .foregroundStyle(LyraReaderTheme.textSecondary)
                .accessibilityLabel("\(count) selected")
            Spacer(minLength: 4)
            ForEach([false, true], id: \.self) { clockwise in
                let title = clockwise ? "Rotate Right" : "Rotate Left"
                Button { state.rotateSelectedPages(clockwise: clockwise) } label: {
                    Image(systemName: clockwise ? "rotate.right" : "rotate.left")
                }
                .help(title).accessibilityLabel(title).disabled(!state.canEditPageTarget)
            }
            Button { state.presentExtractPagesPanel() } label: {
                HStack(spacing: 6) {
                    Image(systemName: AnnotationToolbarLayout.exportIcon)
                    if width >= 470 { Text("Extract").font(ReaderToolbarTypography.rowLabelFont) }
                }
            }
            .help("Extract selected pages to a new PDF").accessibilityLabel("Extract Selected Pages")
            .disabled(!state.canExtractPageTarget)
            Button { state.confirmDeleteSelectedPages() } label: {
                Image(systemName: "trash")
            }
            .help("Delete selected pages").accessibilityLabel("Delete Selected Pages")
            .disabled(!state.canDeletePageTarget)
            LyraReaderMenu(title: "More page operations", items: moreItems) {
                Image(systemName: "ellipsis")
            }
        }
        .lineLimit(1)
        .frame(minWidth: width)
    }

    private var moreItems: [LyraReaderMenuItem] {
        let editable = state.canEditPageTarget
        return [
            .init("Reset Rotation", icon: "arrow.uturn.backward", enabled: editable) { state.resetSelectedPageRotations() },
            .separator("insert"),
            .init("Insert Blank Page Before", icon: "doc.badge.plus", enabled: editable) { state.insertBlankPage(before: true) },
            .init("Insert Blank Page After", icon: "doc.badge.plus", enabled: editable) { state.insertBlankPage(before: false) },
            .init("Append Pages from PDFs…", icon: "doc.on.doc", enabled: state.canPageOperations) { state.presentMergeDocumentsPanel() },
            .init("Split Pages…", icon: "scissors", enabled: state.canPageOperations) { state.presentSplitPagesPanel() },
            .separator("edits"),
            .init("Undo Page Change", icon: "arrow.uturn.left", enabled: state.canUndoPageEdit) { state.undoPageEdit() },
            .init("Redo Page Change", icon: "arrow.uturn.right", enabled: state.canRedoPageEdit) { state.redoPageEdit() },
            .init("Discard Page Changes…", icon: "trash", enabled: state.pageEditHasPendingChanges) { state.presentDiscardPageEditsConfirmation() }
        ]
    }
}
