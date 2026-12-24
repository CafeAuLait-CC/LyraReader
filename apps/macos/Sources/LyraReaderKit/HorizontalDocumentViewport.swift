import AppKit
import SwiftUI

/// AppKit owns horizontal overflow; AppState keeps vertical scrolling and the page band.
struct HorizontalDocumentViewport<Content: View>: NSViewRepresentable {
    let contentWidth: CGFloat
    var liveWidth: (() -> CGFloat)? = nil
    let preservesHorizontalAnchor: Bool
    let onViewport: (CGSize, CGFloat) -> Void
    let onHorizontalScroll: (CGFloat) -> Void
    @ViewBuilder let content: () -> Content

    func makeNSView(context: Context) -> Viewport { Viewport(content: content()) }
    func updateNSView(_ view: Viewport, context: Context) {
        view.host.rootView = content()
        view.preservesHorizontalAnchor = preservesHorizontalAnchor
        view.documentWidth = contentWidth
        view.liveWidth = liveWidth
        view.onViewport = onViewport
        view.onHorizontalScroll = onHorizontalScroll
        view.needsLayout = true
    }

    // Switching between single and split readers replaces the viewport. A
    // queued size report from the outgoing scroll view must not overwrite the
    // new pane's dimensions while the old sidebar finishes animating.
    static func dismantleNSView(_ view: Viewport, coordinator: ()) {
        view.onViewport = nil
        view.liveWidth = nil
        view.onHorizontalScroll = nil
    }

    final class Viewport: NSScrollView {
        let host: NSHostingView<Content>
        // An inspector clips the existing drawing surface instead of recentering its paper.
        // Keep the uncovered width through both halves of the slide. Explicit zoom/layout
        // changes release that anchor so Fit Width can still use the visible viewport.
        var preservesHorizontalAnchor = false {
            didSet {
                if preservesHorizontalAnchor && !oldValue {
                    anchoredWidth = max(lastUncoveredWidth, contentSize.width)
                }
            }
        }
        private var anchoredWidth: CGFloat = 0
        private var lastUncoveredWidth: CGFloat = 0
        var liveWidth: (() -> CGFloat)?
        var documentWidth: CGFloat = 0 {
            didSet {
                if abs(documentWidth - oldValue) > 0.5, anchoredWidth > 0 {
                    anchoredWidth = contentSize.width
                }
            }
        }
        var onViewport: ((CGSize, CGFloat) -> Void)?
        var onHorizontalScroll: ((CGFloat) -> Void)?
        nonisolated(unsafe) private var observer: NSObjectProtocol?
        private var reportedSize: CGSize = .zero
        private var reportedX: CGFloat = -1
        private var reportedCanvasWidth: CGFloat = 0

        init(content: Content) {
            host = NSHostingView(rootView: content)
            host.sizingOptions = []
            super.init(frame: .zero)
            // ReaderWindow lays out the chrome. AppKit would otherwise push the
            // canvas down by the transparent titlebar's height in Focus Mode.
            host.safeAreaRegions = []
            automaticallyAdjustsContentInsets = false
            drawsBackground = false
            borderType = .noBorder
            hasVerticalScroller = false
            hasHorizontalScroller = true
            autohidesScrollers = true
            // An overlay scroller is visible only while a scroll is in flight and fades as
            // soon as it stops. Keep the legacy style so a document wider than the viewport
            // shows the bottom bar continuously; autohidesScrollers still removes it when the
            // content fits. tile() below restores the clip view's full height, so the bar
            // never takes page height or moves the document top.
            scrollerStyle = .legacy
            horizontalScrollElasticity = .none
            verticalScrollElasticity = .none
            documentView = host
            contentView.postsBoundsChangedNotifications = true
            observer = NotificationCenter.default.addObserver(
                forName: NSView.boundsDidChangeNotification, object: contentView, queue: .main
            ) { [weak self] _ in
                MainActor.assumeIsolated { self?.reportViewport() }
            }
        }
        @available(*, unavailable) required init?(coder: NSCoder) { fatalError() }
        deinit { if let observer { NotificationCenter.default.removeObserver(observer) } }

        override func tile() {
            super.tile()
            // AppKit may retile for a scroller change after a wheel event. The horizontal bar
            // overlaps the bottom edge instead of removing a strip of page height, so the
            // document cannot move vertically when the bar appears or disappears.
            if contentView.frame != bounds { contentView.frame = bounds }
        }

        override func layout() {
            super.layout()
            let size = contentSize
            if !preservesHorizontalAnchor, size.width >= anchoredWidth - 0.5 {
                anchoredWidth = 0
                lastUncoveredWidth = size.width
            }
            let width = max(size.width, liveWidth?() ?? documentWidth, anchoredWidth)
            let target = CGSize(width: width, height: size.height)
            if host.frame.size != target { host.setFrameSize(target) }
            let x = min(max(0, contentView.bounds.minX), max(0, width - size.width))
            if contentView.bounds.minX != x {
                contentView.scroll(to: CGPoint(x: x, y: 0))
                reflectScrolledClipView(contentView)
            }
            reportViewport()
        }

        private func reportViewport() {
            let size = contentSize
            let x = contentView.bounds.minX
            let canvasWidth = host.frame.width
            guard size != reportedSize || x != reportedX || canvasWidth != reportedCanvasWidth else { return }
            reportedSize = size
            reportedX = x
            reportedCanvasWidth = canvasWidth
            DispatchQueue.main.async { [weak self] in
                guard let self, self.reportedSize == size, self.reportedCanvasWidth == canvasWidth,
                      self.reportedX == x else { return }
                self.onViewport?(size, canvasWidth)
                self.onHorizontalScroll?(x)
            }
        }
    }
}

struct ReaderEditingPanelTransition<Content: View>: View {
    static var width: CGFloat { ReaderChrome.editingPanelWidthPt }
    let isVisible: Bool
    let progressOverride: Double?
    @ViewBuilder let content: () -> Content
    var body: some View {
        let progress = CGFloat(progressOverride.map { min(max($0, 0), 1) } ?? (isVisible ? 1 : 0))
        content()
            .frame(width: Self.width)
            .frame(width: Self.width * progress, alignment: .leading)
            .clipped()
            .allowsHitTesting(isVisible)
            .accessibilityHidden(!isVisible)
    }
}

struct DocumentEditedReporter: NSViewRepresentable {
    let isEdited: Bool
    func makeNSView(context: Context) -> NSView { NSView() }
    func updateNSView(_ view: NSView, context: Context) {
        DispatchQueue.main.async { [weak view] in view?.window?.isDocumentEdited = isEdited }
    }
}
