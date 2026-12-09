import CoreGraphics
import Foundation
import LyraReaderBindings

/// One conversation card's inserted gap, in display space.
///
/// `splitPt` is a page-local inside-page tear; `nil` is a gap at the page's row foot. The
/// placement rules live in `lyra-reader-session`; this is only the shell-facing value.
public struct PaperGap: Sendable, Equatable, Hashable {
    public var page: Int
    public var splitPt: CGFloat?
    public var gapPt: CGFloat

    public init(page: Int, splitPt: CGFloat?, gapPt: CGFloat) {
        self.page = page
        self.splitPt = splitPt
        self.gapPt = gapPt
    }
}

/// The display-only vertical space the shell adds around the engine's page rows.
///
/// The engine's `DocumentLayout` is the paper geometry. The document inset, the temporary Fit
/// Page row gap and open conversation cards are presentation: they change where a page is
/// drawn and what a saved reading position means, but never the layout itself. Grouping them
/// here is what lets `PDFEngine` answer display questions with one value.
public struct DisplayLayoutState: Sendable, Equatable {
    /// The document's page count. The production engine reads it from its own layout; the
    /// controlled engines in the native checks have no layout cache, so the shell passes it.
    public var pageCount: Int
    public var layoutMode: ReaderLayoutMode
    public var gapPt: CGFloat
    /// Space at both document edges, in content points (the preset inset divided by zoom).
    public var insetPt: CGFloat
    /// Temporary extra space between rows while Fit Page is active.
    public var extraRowGapPt: CGFloat
    /// Open conversation cards, in the order the shell holds them.
    public var paperGaps: [PaperGap]

    public init(
        pageCount: Int,
        layoutMode: ReaderLayoutMode,
        gapPt: CGFloat,
        insetPt: CGFloat,
        extraRowGapPt: CGFloat,
        paperGaps: [PaperGap]
    ) {
        self.pageCount = pageCount
        self.layoutMode = layoutMode
        self.gapPt = gapPt
        self.insetPt = insetPt
        self.extraRowGapPt = extraRowGapPt
        self.paperGaps = paperGaps
    }
}

/// A reading position: the page under the viewport top and the offset from its display top.
public struct DisplayAnchor: Sendable, Equatable {
    public var page: Int
    public var offsetYPt: CGFloat

    public init(page: Int, offsetYPt: CGFloat) {
        self.page = page
        self.offsetYPt = offsetYPt
    }
}

extension PDFEngine {
    /// The UniFFI records for one display state.
    ///
    /// Production answers come from `lyra-reader-session` through these typed values; controlled
    /// engines in the native checks implement the same protocol directly.
    func layoutPresentationRecord(_ state: DisplayLayoutState) -> LayoutPresentationRecord {
        LayoutPresentationRecord(
            insetPt: Double(state.insetPt),
            extraRowGapPt: Double(state.extraRowGapPt)
        )
    }

    func paperGapRecords(_ state: DisplayLayoutState) -> [PaperGapRecord] {
        state.paperGaps.map { gap in
            PaperGapRecord(
                page: UInt32(clamping: gap.page),
                splitPt: gap.splitPt.map(Double.init),
                gapPt: Double(gap.gapPt)
            )
        }
    }
}
