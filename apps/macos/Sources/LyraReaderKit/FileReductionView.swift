import AppKit
import LyraReaderBindings
import SwiftUI
import UniformTypeIdentifiers

private extension ReductionQuality {
    static let options: [Self] = [.lossless, .high, .medium, .low]

    var title: String {
        switch self {
        case .lossless: aiReadingLabel("Lossless")
        case .high: aiReadingLabel("High")
        case .medium: aiReadingLabel("Medium")
        case .low: aiReadingLabel("Low")
        }
    }

    var explanation: String {
        switch self {
        case .lossless: aiReadingLabel("Remove duplicate images without reducing image quality.")
        case .high: aiReadingLabel("Up to 300 ppi for printing and detailed figures.")
        case .medium: aiReadingLabel("Up to 150 ppi for everyday reading and sharing.")
        case .low: aiReadingLabel("Up to 72 ppi for smaller files. Fine details may blur.")
        }
    }
}

struct FileReductionView: View {
    @ObservedObject var state: AppState
    let source: URL
    @Environment(\.dismiss) private var dismiss
    @State private var quality: ReductionQuality = .high
    @State private var hovered: ReductionQuality?
    @State private var original: UInt64?
    @State private var sizes: [ReductionQuality: UInt64] = [:]
    @State private var previews: [ReductionQuality: ReductionPreview] = [:]
    @State private var failure: String?
    @State private var saving = false

    private var preview: ReductionPreview? { previews[quality] }

    private var smaller: Bool {
        guard let preview else { return false }
        return preview.reducedSize() < preview.originalSize()
    }

    var body: some View {
        VStack(alignment: .leading, spacing: 0) {
            HStack(spacing: 16) {
                Text(aiReadingLabel("Document Quality")).font(.headline).fixedSize()
                Spacer(minLength: 0)
                Text(source.lastPathComponent).font(.callout).lineLimit(1).truncationMode(.middle)
                    .foregroundStyle(LyraReaderTheme.textSecondary)
            }
            .padding(.horizontal, 18).padding(.vertical, 14)
            .background(LyraReaderTheme.titlebarBg)
            LyraReaderTheme.separator.frame(height: 1)
            if state.hasUnsavedDocumentChanges {
                Label(aiReadingLabel("Save your changes before reducing this PDF."), systemImage: "exclamationmark.triangle")
                    .padding(18)
            } else {
                VStack(spacing: 8) {
                    ForEach(ReductionQuality.options, id: \.self) { option in
                        qualityRow(option)
                    }
                }
                .padding(16)
                .disabled(saving)
                .onMoveCommand { direction in
                    guard !saving, let i = ReductionQuality.options.firstIndex(of: quality) else { return }
                    if direction == .up && i > 0 { quality = ReductionQuality.options[i - 1] }
                    if direction == .down && i + 1 < ReductionQuality.options.count {
                        quality = ReductionQuality.options[i + 1]
                    }
                }
                if let failure {
                    Text(failure).foregroundStyle(LyraReaderTheme.errorFg)
                        .fixedSize(horizontal: false, vertical: true)
                        .padding([.horizontal, .bottom], 16)
                }
            }
            footer
        }
        .frame(width: 478)
        .background(LyraReaderTheme.panelBg)
        .foregroundStyle(LyraReaderTheme.textPrimary)
        .tint(LyraReaderTheme.accent)
        .interactiveDismissDisabled(saving)
        .task(id: state.hasUnsavedDocumentChanges ? nil : quality) { [quality] in
            failure = nil
            guard !state.hasUnsavedDocumentChanges, previews[quality] == nil else { return }
            do {
                try await Task.sleep(for: .milliseconds(100))
                let result = try await state.engine.prepareReduction(quality)
                try Task.checkCancellation()
                original = result.originalSize()
                sizes[quality] = result.reducedSize()
                // Keep measured sizes for comparison, but don't retain four large PDFs.
                previews = previews.filter { $0.value.reducedSize() <= 16 * 1024 * 1024 }
                previews[quality] = result
            } catch {
                if !Task.isCancelled { failure = AIReadableError.message(error) }
            }
        }
    }

    private func qualityRow(_ option: ReductionQuality) -> some View {
        let selected = quality == option
        let surface = RoundedRectangle(cornerRadius: 8, style: .continuous)
        return Button {
            quality = option
        } label: {
            HStack(spacing: 12) {
                ReductionQualityIcon(quality: option, selected: selected)
                VStack(alignment: .leading, spacing: 4) {
                    Text(option.title).font(.system(size: 13, weight: .semibold))
                    HStack(spacing: 7) {
                        if let original {
                            Text(size(original))
                            Image(systemName: "arrow.right").font(.system(size: 10))
                        }
                        if selected && preview == nil && failure == nil {
                            ProgressView().controlSize(.mini)
                            Text(aiReadingLabel("Calculating file size…"))
                        } else if let reduced = sizes[option], let original {
                            if reduced < original {
                                Text(size(reduced)).fontWeight(.medium)
                                    .foregroundStyle(LyraReaderTheme.textPrimary)
                                    .help(reduced.formatted(.byteCount(style: .file, allowedUnits: .bytes)))
                            } else {
                                Text(aiReadingLabel("No reduction"))
                            }
                        } else {
                            Text(aiReadingLabel("Click to calculate"))
                        }
                    }
                    .font(.system(size: 12)).monospacedDigit()
                    .foregroundStyle(LyraReaderTheme.textSecondary)
                }
                Spacer(minLength: 0)
                if let original, let reduced = sizes[option], reduced < original {
                    let saved = Double(original - reduced) / Double(original)
                    Text("−" + saved.formatted(.percent.precision(.fractionLength(0...2))))
                        .font(.system(size: 12, weight: .medium)).monospacedDigit()
                        .foregroundStyle(selected ? LyraReaderTheme.accent : LyraReaderTheme.textSecondary)
                }
                Image(systemName: "checkmark").font(.system(size: 14, weight: .bold))
                    .foregroundStyle(LyraReaderTheme.accent).opacity(selected ? 1 : 0)
                    .accessibilityHidden(true)
            }
            .padding(.horizontal, 14).frame(height: 58)
            .background(selected ? LyraReaderTheme.accentSoft :
                            (hovered == option ? LyraReaderTheme.hoverBg : LyraReaderTheme.raisedBg), in: surface)
            .overlay(surface.strokeBorder(selected ? LyraReaderTheme.accentBorder : LyraReaderTheme.border,
                                          lineWidth: selected ? 1.5 : 1))
            .contentShape(surface)
        }
        .buttonStyle(.plain)
        .onHover { inside in hovered = inside ? option : nil }
        .help(option.explanation)
        .accessibilityAddTraits(selected ? .isSelected : [])
    }

    private var footer: some View {
        HStack(spacing: 10) {
            if saving {
                ProgressView().controlSize(.small)
                Text(aiReadingLabel("Verifying and saving…")).font(.callout)
            } else if let preview, smaller {
                Text(aiReadingLabel("Space saved") + "  " + size(preview.originalSize() - preview.reducedSize()))
                    .font(.callout).monospacedDigit().foregroundStyle(LyraReaderTheme.textSecondary)
            }
            Spacer(minLength: 0)
            Button(aiReadingLabel("Cancel")) { dismiss() }
                .buttonStyle(ReaderPanelButtonStyle()).frame(width: 86)
                .keyboardShortcut(.cancelAction).disabled(saving)
            Button(aiReadingLabel("Save As…")) { chooseDestination() }
                .buttonStyle(ReaderPanelButtonStyle(prominent: true)).frame(width: 100)
                .keyboardShortcut(.defaultAction)
                .disabled(saving || !smaller || state.hasUnsavedDocumentChanges)
        }
        .padding([.horizontal, .bottom], 16)
    }

    private func size(_ bytes: UInt64) -> String {
        ByteCountFormatter.string(fromByteCount: Int64(bytes), countStyle: .file)
    }

    private func chooseDestination() {
        guard let preview, smaller, !saving, !state.hasUnsavedDocumentChanges else { return }
        let panel = NSSavePanel()
        panel.title = aiReadingLabel("Reduce File Size")
        panel.allowedContentTypes = [.pdf]
        panel.directoryURL = source.deletingLastPathComponent()
        panel.nameFieldStringValue = source.deletingPathExtension().lastPathComponent + " (reduced).pdf"
        guard panel.runModal() == .OK, let url = panel.url else { return }
        saving = true
        failure = nil
        Task {
            defer { saving = false }
            do {
                try await state.engine.saveReducedCopy(preview, to: url)
                state.statusMessage = aiReadingLabel("Saved reduced copy") + " · " + url.lastPathComponent
                dismiss()
            } catch {
                failure = AIReadableError.message(error)
            }
        }
    }
}

/// A miniature of LyraReader's paper and wire-frame glasses. The number of
/// highlighted lines stays readable independently of the row's selection state.
private struct ReductionQualityIcon: View {
    let quality: ReductionQuality
    let selected: Bool

    private var highlights: Int {
        switch quality {
        case .lossless: 4
        case .high: 3
        case .medium: 2
        case .low: 1
        }
    }

    var body: some View {
        let paper = RoundedRectangle(cornerRadius: 3, style: .continuous)
        ZStack(alignment: .topLeading) {
            paper.fill(LinearGradient(colors: [LyraReaderTheme.raisedBg, LyraReaderTheme.toolbarBg],
                                      startPoint: .topLeading, endPoint: .bottomTrailing))
                .overlay(paper.strokeBorder(selected ? LyraReaderTheme.accentBorder :
                                                LyraReaderTheme.accentBorder.opacity(0.55)))
                .shadow(color: LyraReaderTheme.accent.opacity(0.18), radius: 1, y: 1)
                .frame(width: 26, height: 34)
                .offset(y: 3)
            VStack(alignment: .leading, spacing: 2) {
                ForEach(0..<4, id: \.self) { line in
                    Capsule()
                        .fill(line < highlights ? LyraReaderTheme.accentBorder :
                                LyraReaderTheme.controlBorder.opacity(0.32))
                        .frame(width: line == 3 ? 12 : 17, height: 2)
                }
            }
            .offset(x: 4.5, y: 17)
            glasses.rotationEffect(.degrees(34)).offset(x: 9, y: 4)
        }
        .frame(width: 33, height: 38, alignment: .topLeading)
        .accessibilityHidden(true)
    }

    private var glasses: some View {
        let gold = LinearGradient(colors: [LyraReaderTheme.accentBorder, LyraReaderTheme.accent],
                                  startPoint: .top, endPoint: .bottom)
        let lens = Circle()
            .fill(LinearGradient(colors: [LyraReaderTheme.raisedBg, LyraReaderTheme.accentSoft],
                                 startPoint: .topLeading, endPoint: .bottomTrailing))
            .overlay(Circle().strokeBorder(gold, lineWidth: 1.2))
            .frame(width: 9, height: 9)
        return HStack(spacing: 0) {
            lens
            Path { path in
                path.move(to: CGPoint(x: -0.5, y: 2))
                path.addQuadCurve(to: CGPoint(x: 4.5, y: 2), control: CGPoint(x: 2, y: -1))
            }
            .stroke(gold, lineWidth: 1.2)
            .frame(width: 4, height: 4)
            lens
        }
        .shadow(color: LyraReaderTheme.accentPressed.opacity(0.25), radius: 0.8, y: 1)
    }
}
