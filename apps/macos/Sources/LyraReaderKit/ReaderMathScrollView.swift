import AppKit
import SwiftUI

/// A formula keeps its typeset size; a narrow reader exposes the rest through native scrolling.
struct ReaderMathScrollableImage: NSViewRepresentable {
    let image: NSImage
    let source: String

    func makeNSView(context: Context) -> ReaderMathScrollView {
        let view = ReaderMathScrollView()
        view.update(image: image, source: source)
        return view
    }
    func updateNSView(_ view: ReaderMathScrollView, context: Context) {
        view.update(image: image, source: source)
    }
    func sizeThatFits(_ proposal: ProposedViewSize, nsView: ReaderMathScrollView, context: Context) -> CGSize? {
        nsView.fittingSize(for: proposal.width)
    }
}

final class ReaderMathScrollView: NSScrollView {
    private let canvas = ReaderMathCanvas()
    private var imageSize = CGSize.zero
    private(set) var source = ""
    var overflows: Bool { imageSize.width + 4 > contentView.bounds.width + 0.5 }
    override var acceptsFirstResponder: Bool { overflows }
    // NSScrollView normally delegates key-view eligibility to its document view. This
    // image document has no editor, so the overflowing viewport is the keyboard control.
    override var canBecomeKeyView: Bool { overflows && window != nil && !isHiddenOrHasHiddenAncestor }
    override func becomeFirstResponder() -> Bool {
        guard canBecomeKeyView else { return false }
        needsDisplay = true
        return true
    }
    override func resignFirstResponder() -> Bool {
        needsDisplay = true
        return true
    }
    override var focusRingMaskBounds: NSRect { bounds }
    override func drawFocusRingMask() { bounds.fill() }

    init() {
        super.init(frame: .zero)
        drawsBackground = false
        borderType = .noBorder
        hasHorizontalScroller = true
        hasVerticalScroller = false
        autohidesScrollers = true
        horizontalScrollElasticity = .none
        verticalScrollElasticity = .none
        focusRingType = .exterior
        canvas.owner = self
        documentView = canvas
    }
    required init?(coder: NSCoder) { nil }

    func fittingSize(for proposedWidth: CGFloat?) -> CGSize {
        let naturalWidth = imageSize.width + 4
        let width = proposedWidth.flatMap { $0.isFinite ? max(0, $0) : nil } ?? naturalWidth
        return CGSize(width: width, height: height(for: width))
    }
    func height(for width: CGFloat) -> CGFloat {
        let barHeight = scrollerStyle == .legacy
            ? NSScroller.scrollerWidth(for: .regular, scrollerStyle: .legacy) : 12
        return imageSize.height + 4 + (imageSize.width + 4 > width + 0.5 ? barHeight : 0)
    }
    func update(image: NSImage, source: String) {
        self.source = source
        imageSize = image.size
        canvas.image = image
        setAccessibilityLabel(String(localized: "Mathematics: \(source)"))
        tile()
    }
    override func tile() {
        super.tile()
        let width = max(contentView.bounds.width, imageSize.width + 4)
        let next = CGSize(width: width, height: max(contentView.bounds.height, imageSize.height + 4))
        if canvas.frame.size != next { canvas.setFrameSize(next) }
        canvas.bottomPadding = overflows && scrollerStyle == .overlay ? 14 : 2
        canvas.needsDisplay = true
        let maximum = max(0, width - contentView.bounds.width)
        contentView.scroll(to: CGPoint(x: min(maximum, max(0, contentView.bounds.minX)), y: 0))
        reflectScrolledClipView(contentView)
    }
    override func scrollWheel(with event: NSEvent) {
        if !event.modifierFlags.contains(.shift),
           abs(event.scrollingDeltaY) > abs(event.scrollingDeltaX), let nextResponder {
            // A horizontal formula must not swallow vertical transcript navigation. Native
            // handling remains responsible for horizontal gestures and Shift-wheel input.
            nextResponder.scrollWheel(with: event)
        } else {
            super.scrollWheel(with: event)
        }
    }

    override func keyDown(with event: NSEvent) {
        // The reader's outer vertical scroll and shortcuts keep their normal responders.
        // Navigation applies only while this overflowing formula itself owns keyboard focus.
        let ownsFocus = window?.firstResponder === self
        let unmodified = event.modifierFlags.intersection([.command, .control, .option]).isEmpty
        // A resize may make an already-focused formula fit. Tab must still release that
        // existing focus even though the view is no longer a new key-view candidate.
        if ownsFocus, unmodified, event.keyCode == 48 {
            if event.modifierFlags.contains(.shift) { window?.selectPreviousKeyView(self) }
            else { window?.selectNextKeyView(self) }
            return
        }
        guard ownsFocus, overflows, unmodified else {
            super.keyDown(with: event)
            return
        }
        let maximum = max(0, canvas.bounds.width - contentView.bounds.width)
        let x: CGFloat
        switch event.keyCode {
        case 123: x = max(0, contentView.bounds.minX - 40)
        case 124: x = min(maximum, contentView.bounds.minX + 40)
        case 115: x = 0
        case 119: x = maximum
        default: super.keyDown(with: event); return
        }
        contentView.scroll(to: CGPoint(x: x, y: 0))
        reflectScrolledClipView(contentView)
    }
    @objc func copy(_ sender: Any?) {
        NSPasteboard.general.clearContents()
        NSPasteboard.general.setString(source, forType: .string)
    }
}

private final class ReaderMathCanvas: NSView {
    weak var owner: ReaderMathScrollView?
    var image: NSImage?
    var bottomPadding: CGFloat = 2
    override func draw(_ dirtyRect: NSRect) {
        guard let image else { return }
        image.draw(in: CGRect(x: (bounds.width - image.size.width) / 2, y: bottomPadding,
                              width: image.size.width, height: image.size.height))
    }
    override func mouseDown(with event: NSEvent) {
        if let owner, owner.overflows { window?.makeFirstResponder(owner) }
        super.mouseDown(with: event)
    }
}
