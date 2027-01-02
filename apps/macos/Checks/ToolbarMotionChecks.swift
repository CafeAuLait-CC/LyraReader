import AppKit
import SwiftUI
@testable import LyraReaderKit

@MainActor private final class ToolbarMotionModel: ObservableObject {
    @Published var width: CGFloat = 1100
    var markers: [String: NSView] = [:]
}

private struct ToolbarMotionMarker: NSViewRepresentable {
    let id: String
    let model: ToolbarMotionModel
    func makeNSView(context: Context) -> NSView {
        let view = NSView()
        model.markers[id] = view
        return view
    }
    func updateNSView(_ view: NSView, context: Context) { model.markers[id] = view }
}

private struct ToolbarMotionRow: View {
    @ObservedObject var model: ToolbarMotionModel
    var body: some View {
        ReaderSecondaryRow {
            HStack(spacing: ReaderSecondaryRowMetrics.itemSpacing) {
                Button {} label: {
                    Label("Active tool", systemImage: "signature")
                        .background(ToolbarMotionMarker(id: "active", model: model))
                        // Pressed/selected Button updates can replace the label transaction.
                        // Reproduce that isolation instead of merely calling the tool action.
                        .transaction { $0.animation = nil }
                }.lyraToolStyle(selected: model.width < 1100)
                Button {} label: {
                    Label("Neighbor", systemImage: "calendar")
                        .background(ToolbarMotionMarker(id: "neighbor", model: model))
                }.lyraToolStyle()
            }
        }
        .frame(width: model.width)
        .animation(ReaderMotion.panelAnimation, value: model.width)
        .frame(maxWidth: .infinity, alignment: .leading)
    }
}

extension ReaderChecks {
    /// Sample the reversible transition without depending on display timing.
    @MainActor private static func checkPaletteMotion() {
        func sample(_ part: PaletteReveal.Part, _ tick: Int) -> PaletteReveal {
            var frame = PaletteReveal(part, expanded: false)
            frame.animatableData = CGFloat(tick) / 240
            return frame
        }

        for count in 6...8 {
            let anchored = (0...240).allSatisfy { tick in
                let first = sample(.swatch(0, count: count), tick)
                let compact = sample(.compact, tick)
                return first.offset == 0 && compact.offset == 0
                    && abs(first.visibility + compact.visibility - 1) < 0.001
            }
            require(anchored, "the compact and first colours swap at a fixed centre")
            var previousStart = 0
            var ordered = true
            var uniform = true
            for index in 1..<count {
                let part = PaletteReveal.Part.swatch(index, count: count)
                let frames = (0...240).map { sample(part, $0) }
                guard let start = frames.firstIndex(where: { $0.visibility > 0.001 }),
                      let end = frames.firstIndex(where: { $0.visibility >= 0.999 }) else {
                    fail("each palette slot must become fully visible")
                }
                ordered = ordered && start > previousStart
                previousStart = start
                uniform = uniform && abs(end - start - 84) <= 1
                    && abs(frames[0].offset + 6) < 0.001 && abs(frames[240].offset) < 0.001
                for tick in (start + 1)..<end {
                    uniform = uniform && abs(frames[tick].offset - frames[tick - 1].offset - 6.0 / 84) < 0.001
                }
            }
            require(ordered, "the \(count) swatches appear from left to right")
            require(uniform, "the trailing swatches follow the same short, constant-speed slide")
        }
    }

    @MainActor static func toolbarMotionChecks(root: URL) async throws {
        _ = NSApplication.shared
        let savedMotion = ReaderMotion.reduceMotionOverride
        ReaderMotion.reduceMotionOverride = false
        defer { ReaderMotion.reduceMotionOverride = savedMotion }
        checkPaletteMotion()
        let model = ToolbarMotionModel()
        let host = NSHostingView(rootView: ToolbarMotionRow(model: model))
        let window = NSWindow(contentRect: CGRect(x: 0, y: 0, width: 1200, height: 80),
                              styleMask: [.titled], backing: .buffered, defer: false)
        window.contentView = host
        window.orderFrontRegardless()
        defer { window.orderOut(nil); window.contentView = nil }
        try await eventually("both toolbar motion markers are mounted", {
            host.layoutSubtreeIfNeeded()
            return model.markers.count == 2
        })
        try await Task.sleep(for: .milliseconds(300))
        func positions() -> (CGFloat, CGFloat) {
            host.layoutSubtreeIfNeeded()
            let active = model.markers["active"]!
            let neighbor = model.markers["neighbor"]!
            return (host.convert(active.bounds, from: active).minX,
                    host.convert(neighbor.bounds, from: neighbor).minX)
        }
        let initial = positions()
        let gap = initial.1 - initial.0
        for target: CGFloat in [800, 1100] {
            model.width = target
            let deadline = ProcessInfo.processInfo.systemUptime + 0.38
            var intermediate: Set<Int> = []
            var maximumGapError: CGFloat = 0
            while ProcessInfo.processInfo.systemUptime < deadline {
                let (active, neighbor) = positions()
                maximumGapError = max(maximumGapError, abs(neighbor - active - gap))
                intermediate.insert(Int((active * 2).rounded()))
                try await Task.sleep(for: .milliseconds(8))
            }
            require(maximumGapError < 0.75,
                    "the isolated active label follows its neighbor throughout the slide (error \(maximumGapError) pt)")
            require(intermediate.count >= 4,
                    "the toolbar moves through intermediate positions in both directions")
        }
        ReaderMotion.reduceMotionOverride = true
        require(ReaderMotion.paletteAnimation == nil, "Reduce Motion skips the swatch sequence")
        model.width = 800
        try await Task.sleep(for: .milliseconds(60))
        let reduced = positions()
        require(abs(reduced.0 - (initial.0 - 150)) < 0.75,
                "Reduce Motion places the entire tool group at its destination immediately")
    }
}
