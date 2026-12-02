import AppKit
import QuartzCore

/// The in-place translation layer.
///
/// It sits above the page raster and the annotation layer, and below the region marquee. The
/// drawing is deliberately plain AppKit: a paper-coloured rectangle and the translated text for
/// every visible block, plus one small control chip per block. Nothing here touches the page
/// bitmap, so removing an overlay reveals exactly the pixels that were under it.
final class TranslationOverlayView: NSView {
    var onToggle: ((String) -> Void)?
    var onCancel: ((String) -> Void)?
    /// Drawing, erasing, and region placement keep canvas ownership while armed.
    var canSelectText: (() -> Bool)?

    private var overlays: [TranslationOverlay] = []
    /// Display **segments**, not one entry per page. A torn page is two placements that share an
    /// index and carry `sourceTopPt`/`sourceHeightPt`; the same page-local translation is mapped
    /// piecewise through them.
    private var frames: [PagePlacement] = []
    private var zoom: CGFloat = 1
    private var scrollYPt: CGFloat = 0
    private var contentWidthPt: CGFloat = 0
    private var paperAppearance: PaperAppearance = .original
    private var paperColors: [Int: TranslationPaperColor] = [:]
    private var chips: [String: TranslationChipView] = [:]
    private var textPieces: [String: TranslationTextPieceView] = [:]
    private var layoutSize: CGSize = .zero
    /// Chips that had no room outside their block and were placed in its top-right corner.
    /// The text drawing excludes the chip's rectangle, so it never covers the translated words
    /// it belongs to even at extreme zoom.
    private var insideChips: Set<String> = []

    override var isFlipped: Bool { true }
    override var isOpaque: Bool { false }

    override init(frame frameRect: NSRect) {
        super.init(frame: frameRect)
        wantsLayer = true
        layer?.backgroundColor = NSColor.clear.cgColor
        autoresizingMask = [.width, .height]
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) { fatalError("TranslationOverlayView is programmatic") }

    /// AppKit supplies points in the superview's coordinates. Let the normal view hierarchy
    /// convert them for chips and selectable text; empty paper still passes through to the PDF.
    override func hitTest(_ point: NSPoint) -> NSView? {
        let hit = super.hitTest(point)
        if hit is NSTextView, canSelectText?() == false { return nil }
        return hit === self ? nil : hit
    }

    func update(overlays: [TranslationOverlay], frames: [PagePlacement], zoom: CGFloat,
                scrollYPt: CGFloat, contentWidthPt: CGFloat,
                paperAppearance: PaperAppearance,
                paperColors: [Int: TranslationPaperColor] = [:]) {
        let framesChanged = frames != self.frames
        let overlaysChanged = overlays != self.overlays
        let viewChanged = zoom != self.zoom || scrollYPt != self.scrollYPt
            || contentWidthPt != self.contentWidthPt || framesChanged
            || paperAppearance != self.paperAppearance
            || paperColors != self.paperColors || bounds.size != layoutSize
        self.overlays = overlays
        self.frames = frames
        self.zoom = zoom
        self.scrollYPt = scrollYPt
        self.contentWidthPt = contentWidthPt
        self.paperAppearance = paperAppearance
        self.paperColors = paperColors
        if overlaysChanged || viewChanged {
            layoutSize = bounds.size
            rebuildChips()
            rebuildTextPieces()
            needsDisplay = true
        }
    }

    override func layout() {
        super.layout()
        guard bounds.size != layoutSize else { return }
        layoutSize = bounds.size
        rebuildChips()
        rebuildTextPieces()
        needsDisplay = true
    }

    private var contentOffsetX: CGFloat {
        max(0, (bounds.width - contentWidthPt * zoom) / 2)
    }

    private func segments(for page: Int) -> [PagePlacement] {
        frames.filter { $0.index == page }
    }

    /// The view rectangles a page-local rectangle occupies, one per display segment. For an
    /// untorn page this is one rectangle; a block crossing a tear is two, clipped to the pieces
    /// and separated by the card's gap. This is the same `CanvasGeometry.viewRects` the
    /// annotation overlay and the marquee use, so all three agree.
    func viewRects(page: Int, rect: CGRect) -> [CGRect] {
        CanvasGeometry.viewRects(
            pageSegments: segments(for: page),
            region: rect,
            scrollYPt: scrollYPt,
            zoom: zoom,
            contentOffsetX: contentOffsetX
        )
    }

    /// The union of the pieces: useful for a quick visibility test, never for drawing a torn
    /// block (the union would paint across the card's gap).
    func viewRect(page: Int, rect: CGRect) -> CGRect? {
        let rects = viewRects(page: page, rect: rect)
        guard var union = rects.first else { return nil }
        for rect in rects.dropFirst() { union = union.union(rect) }
        return union
    }

    /// One display segment's full view rectangle.
    private func segmentViewRect(_ segment: PagePlacement) -> CGRect {
        CGRect(
            x: contentOffsetX + segment.leftPt * zoom,
            y: (segment.topPt - scrollYPt) * zoom,
            width: segment.widthPt * zoom,
            height: segment.heightPt * zoom
        )
    }

    /// The card's gap in view space, when the page is torn.
    func gapFrame(forPage page: Int) -> CGRect? {
        let pieces = segments(for: page)
        guard pieces.count >= 2 else { return nil }
        let top = pieces[0]
        let bottom = pieces[1]
        let topBottom = (top.topPt + top.heightPt - scrollYPt) * zoom
        let bottomTop = (bottom.topPt - scrollYPt) * zoom
        guard bottomTop > topBottom + 0.01 else { return nil }
        return CGRect(x: contentOffsetX + top.leftPt * zoom, y: topBottom,
                      width: top.widthPt * zoom, height: bottomTop - topBottom)
    }

    // MARK: - Check accessors

    /// Number of controls currently shown. A block scrolled off screen contributes zero.
    var visibleChipCount: Int { chips.values.filter { !$0.isHidden }.count }

    /// The chip rectangle for one overlay, in this view's coordinates. Nil when hidden.
    func chipFrameForCheck(_ id: String) -> CGRect? {
        guard let chip = chips[id], !chip.isHidden else { return nil }
        return chip.frame
    }

    /// The block rectangle for one overlay, in this view's coordinates. For a torn block this
    /// is the union of its pieces; use `blockRectsForCheck` to see the pieces themselves.
    func blockFrameForCheck(_ id: String) -> CGRect? {
        guard let overlay = overlays.first(where: { $0.id == id }) else { return nil }
        return viewRect(page: overlay.page, rect: overlay.rect)
    }

    /// The pieces of a block in this view's coordinates: one for an untorn page, two when the
    /// block crosses the tear.
    func blockRectsForCheck(_ id: String) -> [CGRect] {
        guard let overlay = overlays.first(where: { $0.id == id }) else { return [] }
        return viewRects(page: overlay.page, rect: overlay.rect)
    }

    /// The gap between the two display segments, in this view's coordinates.
    func gapFrameForCheck(page: Int) -> CGRect? {
        gapFrame(forPage: page)
    }

    private func rebuildChips() {
        var live: Set<String> = []
        for overlay in overlays {
            let blocks = viewRects(page: overlay.page, rect: overlay.rect)
            let visible = blocks.filter { $0.intersects(bounds.insetBy(dx: -1, dy: -1)) }
            guard let anchor = chipAnchor(visible) else { continue }
            live.insert(overlay.id)
            let overlayID = overlay.id
            let chip = chips[overlayID] ?? {
                let chip = TranslationChipView()
                chip.onPrimary = { [weak self] in self?.onToggle?(overlayID) }
                chip.onCancel = { [weak self] in self?.onCancel?(overlayID) }
                chip.onDisclose = { [weak self, weak chip] in
                    guard let self, let chip,
                          let current = self.overlays.first(where: { $0.id == overlayID }) else {
                        return
                    }
                    self.presentDisclosure(current, from: chip)
                }
                chips[overlayID] = chip
                addSubview(chip)
                return chip
            }()
            chip.configure(overlay)
            let size = chip.preferredSize()
            let placement = chipFrame(block: anchor, size: size,
                                      page: overlay.page, blockRects: visible)
            chip.frame = placement.frame
            insideChips.remove(overlay.id)
            if placement.inside { insideChips.insert(overlay.id) }
            chip.isHidden = false
        }
        for (id, chip) in chips where !live.contains(id) {
            chip.removeFromSuperview()
            chips.removeValue(forKey: id)
            insideChips.remove(id)
        }
    }

    /// Which visible piece of a split block anchors the chip: the one with the most visible area,
    /// topmost on a tie. A block whose top piece is scrolled off screen still gets a reachable
    /// chip on the piece that is visible.
    private func chipAnchor(_ visible: [CGRect]) -> CGRect? {
        visible.max { lhs, rhs in
            let a = lhs.intersection(bounds)
            let b = rhs.intersection(bounds)
            let areaA = a.isNull ? 0 : a.width * a.height
            let areaB = b.isNull ? 0 : b.width * b.height
            if abs(areaA - areaB) > 0.5 { return areaA < areaB }
            return lhs.minY > rhs.minY
        }
    }

    /// Candidate positions, in order: to the right of the block, above it, below it, to the
    /// left. A candidate must be fully inside the canvas, must not intersect any piece of the
    /// block, and must not sit in the card's gap. When no such candidate exists (a paragraph
    /// wider than the viewport at deep zoom), the chip goes into the anchor piece's top-right
    /// corner and the text drawing excludes the chip's rectangle.
    private func chipFrame(block: CGRect, size: CGSize, page: Int,
                           blockRects: [CGRect]) -> (frame: CGRect, inside: Bool) {
        let gap: CGFloat = 4
        let margin: CGFloat = 4
        let viewport = bounds.insetBy(dx: margin, dy: margin)
        let candidates = [
            CGRect(x: block.maxX + gap, y: block.minY, width: size.width, height: size.height),
            CGRect(x: block.maxX - size.width, y: block.minY - size.height - gap,
                   width: size.width, height: size.height),
            CGRect(x: block.maxX - size.width, y: block.maxY + gap,
                   width: size.width, height: size.height),
            CGRect(x: block.minX - size.width - gap, y: block.minY,
                   width: size.width, height: size.height),
        ]
        let blocked = blockRects.map { $0.insetBy(dx: -1, dy: -1) }
        let tearGap = gapFrame(forPage: page)?.insetBy(dx: -2, dy: -2)
        for candidate in candidates {
            let clamped = clamp(candidate, to: viewport)
            guard viewport.contains(clamped) else { continue }
            if blocked.contains(where: { $0.intersects(clamped) }) { continue }
            if let tearGap, tearGap.intersects(clamped) { continue }
            return (clamped, false)
        }
        // The reader still needs the control. Put it in the anchor's own top-right corner; the
        // text clip excludes the chip rectangle in `draw`.
        let inside = clamp(
            CGRect(x: block.maxX - size.width - 2, y: block.minY + 2,
                   width: size.width, height: size.height),
            to: viewport
        )
        return (inside, true)
    }

    private func clamp(_ rect: CGRect, to viewport: CGRect) -> CGRect {
        var result = rect
        result.origin.x = min(max(result.minX, viewport.minX), max(viewport.minX, viewport.maxX - result.width))
        result.origin.y = min(max(result.minY, viewport.minY), max(viewport.minY, viewport.maxY - result.height))
        return result
    }

    override func draw(_ dirtyRect: NSRect) {
        guard let context = NSGraphicsContext.current?.cgContext else { return }
        context.saveGState()
        context.setShouldAntialias(true)
        for overlay in overlays {
            guard overlay.phase == .translated else { continue }
            let blocks = viewRects(page: overlay.page, rect: overlay.rect)
            guard blocks.contains(where: { $0.intersects(bounds.insetBy(dx: -1, dy: -1)) })
            else { continue }
            let paper = paperColors[overlay.page] ?? overlay.paperColor
                ?? .forAppearance(paperAppearance)
            context.setFillColor(paper.nsColor.cgColor)
            for block in blocks { context.fill(block) }


        }
        context.restoreGState()
    }

    /// Each paper segment clips the same text layout. Moving a tear or scrolling changes only
    /// frames, so the text view keeps its selection and never selects the covered PDF glyphs.
    private func rebuildTextPieces() {
        var live: Set<String> = []
        for overlay in overlays where overlay.phase == .translated {
            guard let translated = overlay.translatedText, !translated.isEmpty else { continue }
            let pieces = segments(for: overlay.page)
            guard let first = pieces.first else { continue }
            let fit = overlay.fit ?? TranslationTextLayout.fit(
                text: translated, in: overlay.rect, sourceFontPt: overlay.sourceFontPt)
            let local = overlay.rect.insetBy(dx: TranslationTextLayout.horizontalInsetPt,
                                             dy: TranslationTextLayout.verticalInsetPt)
            guard local.width > 0.5, local.height > 0.5 else { continue }
            let paper = paperColors[overlay.page] ?? overlay.paperColor
                ?? .forAppearance(paperAppearance)
            for (index, segment) in pieces.enumerated() {
                let offset = segment.topPt - first.topPt - segment.sourceTopPt
                let block = CGRect(x: contentOffsetX + (first.leftPt + overlay.rect.minX) * zoom,
                                   y: (first.topPt + overlay.rect.minY + offset - scrollYPt) * zoom,
                                   width: overlay.rect.width * zoom, height: overlay.rect.height * zoom)
                    .intersection(segmentViewRect(segment))
                guard !block.isNull, block.intersects(bounds) else { continue }
                let key = "\(overlay.id):\(index)"
                live.insert(key)
                let piece = textPieces[key] ?? {
                    let view = TranslationTextPieceView(frame: block)
                    addSubview(view, positioned: .below, relativeTo: chips[overlay.id])
                    textPieces[key] = view
                    return view
                }()
                piece.frame = block
                let fullText = CGRect(x: contentOffsetX + (first.leftPt + local.minX) * zoom,
                                      y: (first.topPt + local.minY + offset - scrollYPt) * zoom,
                                      width: local.width * zoom, height: local.height * zoom)
                    .offsetBy(dx: -block.minX, dy: -block.minY)
                let excluded = insideChips.contains(overlay.id) ? chips[overlay.id]?.frame : nil
                piece.configure(text: translated, fontSize: max(0.5, fit.fontSizePt * zoom),
                                color: paper.inkColor, textFrame: fullText,
                                excluded: excluded?.offsetBy(dx: -block.minX, dy: -block.minY))
            }
        }
        for (key, piece) in textPieces where !live.contains(key) {
            piece.removeFromSuperview()
            textPieces.removeValue(forKey: key)
        }
    }

    // MARK: - Disclosure

    private var disclosurePopover: NSPopover?

    private func presentDisclosure(_ overlay: TranslationOverlay, from chip: TranslationChipView) {
        guard let text = overlay.translatedText, !text.isEmpty else { return }
        disclosurePopover?.close()
        let popover = NSPopover()
        popover.behavior = .transient
        let controller = TranslationDisclosureController(
            title: overlay.isBlock ? "Full translation" : "Full translation of the selection",
            text: text,
            source: overlay.sourceText
        )
        popover.contentViewController = controller
        popover.contentSize = NSSize(width: 440, height: 260)
        popover.show(relativeTo: chip.bounds, of: chip, preferredEdge: .maxY)
        disclosurePopover = popover
    }
}

/// A selectable native text layout clipped to one piece of paper, including a torn page.
private final class TranslationTextPieceView: NSView {
    let textView = TranslationSelectableTextView(frame: .zero)
    private let clipMask = CAShapeLayer()
    private var excluded: CGRect?
    override var isFlipped: Bool { true }

    override init(frame: NSRect) {
        super.init(frame: frame)
        wantsLayer = true
        layer?.mask = clipMask
        textView.isEditable = false
        textView.isSelectable = true
        textView.isRichText = false
        textView.drawsBackground = false
        textView.textContainerInset = .zero
        textView.textContainer?.lineFragmentPadding = 0
        textView.isHorizontallyResizable = false
        textView.isVerticallyResizable = false
        textView.autoresizingMask = []
        textView.textContainer?.widthTracksTextView = false
        textView.textContainer?.heightTracksTextView = false
        addSubview(textView)
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) { fatalError("TranslationTextPieceView is programmatic") }

    func configure(text: String, fontSize: CGFloat, color: NSColor,
                   textFrame: CGRect, excluded: CGRect?) {
        if textView.string != text { textView.string = text }
        textView.font = NSFont.systemFont(ofSize: fontSize)
        textView.textColor = color
        textView.frame = textFrame
        textView.textContainer?.containerSize = textFrame.size
        self.excluded = excluded
        let path = CGMutablePath()
        path.addRect(bounds)
        if let excluded, excluded.intersects(bounds) { path.addRect(excluded.intersection(bounds)) }
        clipMask.frame = bounds
        clipMask.path = path
        clipMask.fillRule = .evenOdd
        if let container = textView.textContainer { textView.layoutManager?.ensureLayout(for: container) }
    }

    override func hitTest(_ point: NSPoint) -> NSView? {
        let local = convert(point, from: superview)
        guard bounds.contains(local), excluded?.contains(local) != true else { return nil }
        // The cover's inset also belongs to the translation, never to the hidden source text.
        let hit = super.hitTest(point)
        return hit === self || hit == nil ? textView : hit
    }
}

private final class TranslationSelectableTextView: NSTextView {
    override func acceptsFirstMouse(for event: NSEvent?) -> Bool { true }
}

/// The small control next to a translated block: Show original / Translate, plus Cancel while a
/// request is in flight and a disclosure when the fitted text was clipped.
final class TranslationChipView: NSView {
    var onPrimary: (() -> Void)?
    var onCancel: (() -> Void)?
    var onDisclose: (() -> Void)?

    private let primary = ReaderPointingButton()
    private let cancel = ReaderPointingButton()
    private let disclose = ReaderPointingButton()
    private var primaryAction: (() -> Void)?
    private var cancelAction: (() -> Void)?
    private var discloseAction: (() -> Void)?
    private var hovered = false
    private var showsTranslation = false

    static let height: CGFloat = 22
    static let font = NSFont.systemFont(ofSize: 10, weight: .medium)

    override var isFlipped: Bool { true }
    override var isOpaque: Bool { false }

    override init(frame frameRect: NSRect) {
        super.init(frame: frameRect)
        wantsLayer = true
        layer?.cornerRadius = 5
        layer?.borderWidth = 0.5
        layer?.masksToBounds = false
        layer?.backgroundColor = NSColor.clear.cgColor
        layer?.borderWidth = 0
        configure(primary, size: 10, weight: .medium)
        configure(cancel, size: 11, weight: .semibold)
        configure(disclose, size: 11, weight: .semibold)
        cancel.title = "×"
        disclose.title = "⋯"
        cancel.target = self
        cancel.action = #selector(cancelPressed)
        disclose.target = self
        disclose.action = #selector(disclosePressed)
        primary.target = self
        primary.action = #selector(primaryPressed)
        addSubview(primary)
        addSubview(cancel)
        addSubview(disclose)
        cancel.toolTip = "Cancel this translation"
        cancel.setAccessibilityLabel("Cancel translation")
        disclose.toolTip = "Show the full translation that did not fit"
        disclose.setAccessibilityLabel("Show full translation")
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) { fatalError("TranslationChipView is programmatic") }

    private func configure(_ button: NSButton, size: CGFloat, weight: NSFont.Weight) {
        button.isBordered = false
        button.bezelStyle = .inline
        button.font = NSFont.systemFont(ofSize: size, weight: weight)
        button.contentTintColor = LyraReaderTheme.accentColor
        button.focusRingType = .exterior
    }

    override func viewDidChangeEffectiveAppearance() {
        super.viewDidChangeEffectiveAppearance()
        needsDisplay = true
        for button in [primary, cancel, disclose] { button.contentTintColor = LyraReaderTheme.accentColor }
    }

    override func updateTrackingAreas() {
        super.updateTrackingAreas()
        for area in trackingAreas { removeTrackingArea(area) }
        addTrackingArea(NSTrackingArea(rect: .zero, options: [.mouseEnteredAndExited, .activeInKeyWindow, .inVisibleRect],
                                      owner: self, userInfo: nil))
    }
    override func mouseEntered(with event: NSEvent) { hovered = true; needsDisplay = true }
    override func mouseExited(with event: NSEvent) { hovered = false; needsDisplay = true }

    override func draw(_ dirtyRect: NSRect) {
        let surface = hovered ? LyraReaderTheme.hoverBgColor
            : (showsTranslation ? LyraReaderTheme.accentSoftColor : LyraReaderTheme.raisedBgColor)
        surface.setFill()
        NSBezierPath(roundedRect: bounds, xRadius: 5, yRadius: 5).fill()
        LyraReaderTheme.accentColor.withAlphaComponent(hovered ? 0.8 : 0.5).setStroke()
        let outline = NSBezierPath(roundedRect: bounds.insetBy(dx: 0.5, dy: 0.5), xRadius: 4.5, yRadius: 4.5)
        outline.lineWidth = 1
        outline.stroke()
    }

    func configure(_ overlay: TranslationOverlay) {
        let title: String
        var showCancel = false
        var showDisclose = false
        var primaryEnabled = true
        switch overlay.phase {
        case .translating:
            title = "Translating…"
            primaryEnabled = false
            showCancel = true
            primary.setAccessibilityLabel("Translating")
        case .translated:
            title = "Show original"
            showDisclose = overlay.isClipped
            primary.setAccessibilityLabel("Show original text")
        case .original:
            title = "Translate"
            primary.setAccessibilityLabel("Show the cached translation")
        case .failed(let message):
            title = "Retry translation"
            primary.toolTip = message
            primary.setAccessibilityLabel("Retry translation")
        }
        showsTranslation = overlay.phase == .translated
        primary.title = title
        primary.image = NSImage(systemSymbolName: showsTranslation ? "arrow.uturn.backward" : "character.bubble",
                                accessibilityDescription: nil)
        primary.imagePosition = .imageLeading
        primary.contentTintColor = LyraReaderTheme.accentColor
        needsDisplay = true
        primary.isEnabled = primaryEnabled
        primaryAction = onPrimary
        cancelAction = onCancel
        discloseAction = onDisclose
        cancel.isHidden = !showCancel
        disclose.isHidden = !showDisclose
        toolTip = title
        setAccessibilityLabel(title)
        needsLayout = true
    }

    func preferredSize() -> CGSize {
        let labelWidth = ceil((primary.title as NSString).size(
            withAttributes: [.font: Self.font]).width)
        var width: CGFloat = 28 + labelWidth
        if !cancel.isHidden { width += 4 + 14 }
        if !disclose.isHidden { width += 4 + 14 }
        return CGSize(width: max(48, width), height: Self.height)
    }

    override func layout() {
        super.layout()
        var x: CGFloat = 7
        let labelWidth = ceil((primary.title as NSString).size(
            withAttributes: [.font: Self.font]).width)
        primary.frame = CGRect(x: x, y: 1, width: labelWidth + 16, height: Self.height - 2)
        x += labelWidth + 16 + 3
        if !disclose.isHidden {
            disclose.frame = CGRect(x: x, y: 1, width: 16, height: Self.height - 2)
            x += 16 + 2
        }
        if !cancel.isHidden {
            cancel.frame = CGRect(x: x, y: 0, width: 16, height: Self.height)
        }
    }


    @objc private func primaryPressed() { primaryAction?() }
    @objc private func cancelPressed() { cancelAction?() }
    @objc private func disclosePressed() { discloseAction?() }
}

/// A selectable full-text view for a clipped translation. The popover is a disclosure, not a
/// second presentation of the translation: it opens on demand and never changes the page layout.
final class TranslationDisclosureController: NSViewController {
    private let headline: String
    private let text: String
    private let source: String

    init(title: String, text: String, source: String) {
        self.headline = title
        self.text = text
        self.source = source
        super.init(nibName: nil, bundle: nil)
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) { fatalError("TranslationDisclosureController is programmatic") }

    override func loadView() {
        let root = NSView(frame: NSRect(x: 0, y: 0, width: 440, height: 260))
        let scroll = NSScrollView(frame: root.bounds.insetBy(dx: 12, dy: 12))
        scroll.hasVerticalScroller = true
        scroll.autohidesScrollers = true
        scroll.borderType = .noBorder
        let textView = NSTextView(frame: scroll.bounds)
        textView.isEditable = false
        textView.isSelectable = true
        textView.drawsBackground = false
        textView.textContainerInset = NSSize(width: 6, height: 8)
        let body = NSMutableAttributedString()
        body.append(NSAttributedString(
            string: headline + "\n",
            attributes: [.font: NSFont.systemFont(ofSize: 12, weight: .semibold),
                         .foregroundColor: NSColor.labelColor]))
        body.append(NSAttributedString(
            string: "The full translation, including the part the fitted overlay clipped:\n\n",
            attributes: [.font: NSFont.systemFont(ofSize: 11),
                         .foregroundColor: NSColor.secondaryLabelColor]))
        body.append(NSAttributedString(
            string: text + "\n\n",
            attributes: [.font: NSFont.systemFont(ofSize: 12),
                         .foregroundColor: NSColor.labelColor]))
        body.append(NSAttributedString(
            string: "Source\n",
            attributes: [.font: NSFont.systemFont(ofSize: 11, weight: .semibold),
                         .foregroundColor: NSColor.secondaryLabelColor]))
        body.append(NSAttributedString(
            string: source,
            attributes: [.font: NSFont.systemFont(ofSize: 11),
                         .foregroundColor: NSColor.secondaryLabelColor]))
        textView.textStorage?.setAttributedString(body)
        scroll.documentView = textView
        root.addSubview(scroll)
        view = root
    }
}
