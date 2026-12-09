import CoreGraphics
import Foundation
import LyraReaderKit

// Reference display geometry for the **controlled engines** the native checks use.
//
// The production `RustEngine` answers every `PDFEngine` display method from
// `lyra-reader-session` through the typed UniFFI records. The checks' synthetic engines have no
// document handle and no Rust layout cache, so this file supplies the same algorithm from the
// engine primitives they already implement (`pageTopPt`, `contentHeightPt`, `visiblePages`).
// It is the old shell arithmetic, kept in the check target only; it is never a second
// production source of truth.

@MainActor
enum ReferenceDisplayLayout {
    static func rows(pageCount: Int, mode: ReaderLayoutMode) -> [[Int]] {
        guard pageCount > 0 else { return [] }
        switch mode {
        case .continuous:
            return (0..<pageCount).map { [$0] }
        case .facing:
            if pageCount == 1 { return [[0]] }
            var rows: [[Int]] = [[0]]
            var page = 1
            while page < pageCount {
                if page + 1 < pageCount {
                    rows.append([page, page + 1])
                    page += 2
                } else {
                    rows.append([page])
                    page += 1
                }
            }
            return rows
        }
    }

    static func row(forPage page: Int, mode: ReaderLayoutMode) -> Int {
        switch mode {
        case .continuous:
            return max(0, page)
        case .facing:
            if page <= 0 { return 0 }
            return 1 + (page - 1) / 2
        }
    }

    static func firstPage(inRow row: Int, mode: ReaderLayoutMode) -> Int {
        switch mode {
        case .continuous:
            return row
        case .facing:
            return row <= 0 ? 0 : 2 * row - 1
        }
    }

    static func pageTop(_ engine: PDFEngine, page: Int, state: DisplayLayoutState) -> CGFloat? {
        guard page >= 0 else { return nil }
        let row = row(forPage: page, mode: state.layoutMode)
        return engine.pageTopPt(page, gapPt: state.gapPt, layout: state.layoutMode)
            + state.insetPt
            + CGFloat(row) * state.extraRowGapPt
            + regionShift(beforeRow: row, state: state)
    }

    static func regionShift(beforeRow row: Int, state: DisplayLayoutState) -> CGFloat {
        state.paperGaps.reduce(0) { total, gap in
            Self.row(forPage: gap.page, mode: state.layoutMode) < row ? total + gap.gapPt : total
        }
    }

    static func rowBottom(_ engine: PDFEngine, row: Int, state: DisplayLayoutState) -> CGFloat {
        let next = firstPage(inRow: row + 1, mode: state.layoutMode)
        if next >= 0, next < state.pageCount {
            return engine.pageTopPt(next, gapPt: state.gapPt, layout: state.layoutMode) - state.gapPt
        }
        return engine.contentHeightPt(gapPt: state.gapPt, layout: state.layoutMode)
    }

    static func contentHeight(_ engine: PDFEngine, state: DisplayLayoutState) -> CGFloat {
        let rows = self.rows(pageCount: state.pageCount, mode: state.layoutMode).count
        let regionTotal = state.paperGaps.reduce(CGFloat.zero) { $0 + $1.gapPt }
        return engine.contentHeightPt(gapPt: state.gapPt, layout: state.layoutMode)
            + regionTotal
            + 2 * state.insetPt
            + CGFloat(max(0, rows - 1)) * state.extraRowGapPt
    }

    static func insideTearGap(_ page: Int, state: DisplayLayoutState) -> CGFloat {
        state.paperGaps.reversed().first { gap in
            gap.page == page
                && (gap.splitPt ?? 0).isFinite
                && (gap.splitPt ?? 0) > 0
                && gap.gapPt.isFinite
                && gap.gapPt > 0.01
        }?.gapPt ?? 0
    }

    static func paperGapTop(_ engine: PDFEngine, index: Int, state: DisplayLayoutState) -> CGFloat? {
        guard index >= 0, index < state.paperGaps.count else { return nil }
        let gap = state.paperGaps[index]
        let row = row(forPage: gap.page, mode: state.layoutMode)
        if let split = gap.splitPt, let top = pageTop(engine, page: gap.page, state: state) {
            return top + split
        }
        var top = rowBottom(engine, row: row, state: state)
            + regionShift(beforeRow: row, state: state)
            + state.insetPt
            + CGFloat(row) * state.extraRowGapPt
        for earlier in state.paperGaps.prefix(index) {
            guard Self.row(forPage: earlier.page, mode: state.layoutMode) == row else { continue }
            top += earlier.gapPt
        }
        return top
    }

    static func currentPage(
        _ engine: PDFEngine,
        displayY: CGFloat,
        state: DisplayLayoutState
    ) -> Int? {
        for index in state.paperGaps.indices {
            guard let top = paperGapTop(engine, index: index, state: state) else { continue }
            let height = state.paperGaps[index].gapPt
            if displayY >= top && displayY < top + height { return state.paperGaps[index].page }
        }
        let visible = visiblePages(
            engine, scroll: displayY, viewportHeight: 1, margin: 0, state: state)
        guard !visible.isEmpty else { return nil }
        let above = visible.filter { $0.topPt <= displayY + 0.5 }
        if let best = above.max(by: { $0.topPt < $1.topPt }) { return best.index }
        return visible.first?.index
    }

    static func anchor(
        _ engine: PDFEngine,
        displayY: CGFloat,
        fallbackPage: Int,
        state: DisplayLayoutState
    ) -> DisplayAnchor? {
        let page = currentPage(engine, displayY: displayY + state.insetPt, state: state)
            ?? fallbackPage
        guard let top = pageTop(engine, page: page, state: state) else { return nil }
        return DisplayAnchor(page: page, offsetYPt: max(-state.insetPt, displayY - top))
    }

    static func restore(
        _ engine: PDFEngine,
        anchor: DisplayAnchor,
        viewportHeight: CGFloat,
        state: DisplayLayoutState
    ) -> CGFloat? {
        guard let top = pageTop(engine, page: anchor.page, state: state) else { return nil }
        let maximum = max(0, contentHeight(engine, state: state) - viewportHeight)
        return min(max(0, top + anchor.offsetYPt), maximum)
    }

    static func unshifted(
        _ engine: PDFEngine,
        displayY: CGFloat,
        fallbackPage: Int,
        state: DisplayLayoutState
    ) -> CGFloat? {
        if state.paperGaps.isEmpty && state.insetPt <= 0 && state.extraRowGapPt <= 0 {
            return displayY
        }
        let page = currentPage(engine, displayY: displayY + state.insetPt, state: state)
            ?? fallbackPage
        guard let top = pageTop(engine, page: page, state: state) else { return nil }
        let position = max(displayY, top)
        let row = row(forPage: page, mode: state.layoutMode)
        var result = position - state.insetPt - CGFloat(row) * state.extraRowGapPt
        for index in state.paperGaps.indices {
            guard let gapTop = paperGapTop(engine, index: index, state: state) else { continue }
            if position >= gapTop {
                result -= min(state.paperGaps[index].gapPt, position - gapTop)
            }
        }
        return max(0, result)
    }

    static func fittedShift(_ state: DisplayLayoutState, page: Int) -> CGFloat? {
        guard page >= 0 else { return nil }
        return CGFloat(row(forPage: page, mode: state.layoutMode)) * state.extraRowGapPt
    }

    static func visiblePages(
        _ engine: PDFEngine,
        scroll: CGFloat,
        viewportHeight: CGFloat,
        margin: CGFloat,
        state: DisplayLayoutState
    ) -> [PagePlacement] {
        if state.paperGaps.isEmpty && state.insetPt <= 0 && state.extraRowGapPt <= 0 {
            return engine.visiblePages(
                scrollYPt: scroll, viewportHeightPt: viewportHeight,
                gapPt: state.gapPt, marginPt: margin, layout: state.layoutMode)
        }
        let regionTotal = state.paperGaps.reduce(CGFloat.zero) { $0 + $1.gapPt }
        let raw: [PagePlacement]
        if state.extraRowGapPt > 0, state.pageCount > 0 {
            let rowCount = row(forPage: state.pageCount - 1, mode: state.layoutMode) + 1
            var low = 0
            var high = rowCount
            while low < high {
                let mid = (low + high) / 2
                let first = firstPage(inRow: mid, mode: state.layoutMode)
                if (pageTop(engine, page: first, state: state) ?? 0) <= scroll - margin {
                    low = mid + 1
                } else {
                    high = mid
                }
            }
            let row = max(0, low - 1)
            let first = firstPage(inRow: row, mode: state.layoutMode)
            let baseTop = engine.pageTopPt(first, gapPt: state.gapPt, layout: state.layoutMode)
            let rowHeight = rowBottom(engine, row: row, state: state) - baseTop
            raw = engine.visiblePages(
                scrollYPt: baseTop,
                viewportHeightPt: viewportHeight + 2 * margin + rowHeight + state.gapPt + regionTotal,
                gapPt: state.gapPt, marginPt: 0, layout: state.layoutMode)
        } else {
            let totalGap = regionTotal + state.insetPt
            raw = engine.visiblePages(
                scrollYPt: max(0, scroll - totalGap),
                viewportHeightPt: viewportHeight + totalGap,
                gapPt: state.gapPt, marginPt: margin, layout: state.layoutMode)
        }
        let top = scroll - margin
        let bottom = scroll + viewportHeight + margin
        return raw.compactMap { placement in
            let shift = regionShift(
                beforeRow: row(forPage: placement.index, mode: state.layoutMode), state: state)
                + state.insetPt
                + CGFloat(row(forPage: placement.index, mode: state.layoutMode)) * state.extraRowGapPt
            let shiftedTop = placement.topPt + shift
            let displayHeight = placement.heightPt + insideTearGap(placement.index, state: state)
            guard shiftedTop < bottom, shiftedTop + displayHeight > top else { return nil }
            return PagePlacement(
                index: placement.index,
                topPt: shiftedTop,
                leftPt: placement.leftPt,
                widthPt: placement.widthPt,
                heightPt: placement.heightPt)
        }
    }
}

extension PreviewEngine {
    func displayPageTopPt(page: Int, state: DisplayLayoutState) -> CGFloat? {
        ReferenceDisplayLayout.pageTop(self, page: page, state: state)
    }
    func displayContentHeightPt(state: DisplayLayoutState) -> CGFloat {
        ReferenceDisplayLayout.contentHeight(self, state: state)
    }
    func displayVisiblePages(
        scrollYPt: CGFloat, viewportHeightPt: CGFloat, marginPt: CGFloat,
        state: DisplayLayoutState
    ) -> [PagePlacement] {
        ReferenceDisplayLayout.visiblePages(
            self, scroll: scrollYPt, viewportHeight: viewportHeightPt,
            margin: marginPt, state: state)
    }
    func displayAnchor(
        displayYPt: CGFloat, fallbackPage: Int, state: DisplayLayoutState
    ) -> DisplayAnchor? {
        ReferenceDisplayLayout.anchor(
            self, displayY: displayYPt, fallbackPage: fallbackPage, state: state)
    }
    func restoreDisplayAnchor(
        _ anchor: DisplayAnchor, viewportHeightPt: CGFloat, state: DisplayLayoutState
    ) -> CGFloat? {
        ReferenceDisplayLayout.restore(
            self, anchor: anchor, viewportHeight: viewportHeightPt, state: state)
    }
    func displayPage(atDisplayYPt displayYPt: CGFloat, state: DisplayLayoutState) -> Int? {
        ReferenceDisplayLayout.currentPage(self, displayY: displayYPt, state: state)
    }
    func unshiftedPaperScrollY(
        displayYPt: CGFloat, fallbackPage: Int, state: DisplayLayoutState
    ) -> CGFloat? {
        ReferenceDisplayLayout.unshifted(
            self, displayY: displayYPt, fallbackPage: fallbackPage, state: state)
    }
    func paperGapTopPt(index: Int, state: DisplayLayoutState) -> CGFloat? {
        ReferenceDisplayLayout.paperGapTop(self, index: index, state: state)
    }
    func fittedPageShiftPt(page: Int, state: DisplayLayoutState) -> CGFloat? {
        ReferenceDisplayLayout.fittedShift(state, page: page)
    }
}

extension ContentScrollEngine {
    func displayPageTopPt(page: Int, state: DisplayLayoutState) -> CGFloat? {
        ReferenceDisplayLayout.pageTop(self, page: page, state: state)
    }
    func displayContentHeightPt(state: DisplayLayoutState) -> CGFloat {
        ReferenceDisplayLayout.contentHeight(self, state: state)
    }
    func displayVisiblePages(
        scrollYPt: CGFloat, viewportHeightPt: CGFloat, marginPt: CGFloat,
        state: DisplayLayoutState
    ) -> [PagePlacement] {
        ReferenceDisplayLayout.visiblePages(
            self, scroll: scrollYPt, viewportHeight: viewportHeightPt,
            margin: marginPt, state: state)
    }
    func displayAnchor(
        displayYPt: CGFloat, fallbackPage: Int, state: DisplayLayoutState
    ) -> DisplayAnchor? {
        ReferenceDisplayLayout.anchor(
            self, displayY: displayYPt, fallbackPage: fallbackPage, state: state)
    }
    func restoreDisplayAnchor(
        _ anchor: DisplayAnchor, viewportHeightPt: CGFloat, state: DisplayLayoutState
    ) -> CGFloat? {
        ReferenceDisplayLayout.restore(
            self, anchor: anchor, viewportHeight: viewportHeightPt, state: state)
    }
    func displayPage(atDisplayYPt displayYPt: CGFloat, state: DisplayLayoutState) -> Int? {
        ReferenceDisplayLayout.currentPage(self, displayY: displayYPt, state: state)
    }
    func unshiftedPaperScrollY(
        displayYPt: CGFloat, fallbackPage: Int, state: DisplayLayoutState
    ) -> CGFloat? {
        ReferenceDisplayLayout.unshifted(
            self, displayY: displayYPt, fallbackPage: fallbackPage, state: state)
    }
    func paperGapTopPt(index: Int, state: DisplayLayoutState) -> CGFloat? {
        ReferenceDisplayLayout.paperGapTop(self, index: index, state: state)
    }
    func fittedPageShiftPt(page: Int, state: DisplayLayoutState) -> CGFloat? {
        ReferenceDisplayLayout.fittedShift(state, page: page)
    }
}

extension FailureInjectingEngine {
    func displayPageTopPt(page: Int, state: DisplayLayoutState) -> CGFloat? {
        ReferenceDisplayLayout.pageTop(self, page: page, state: state)
    }
    func displayContentHeightPt(state: DisplayLayoutState) -> CGFloat {
        ReferenceDisplayLayout.contentHeight(self, state: state)
    }
    func displayVisiblePages(
        scrollYPt: CGFloat, viewportHeightPt: CGFloat, marginPt: CGFloat,
        state: DisplayLayoutState
    ) -> [PagePlacement] {
        ReferenceDisplayLayout.visiblePages(
            self, scroll: scrollYPt, viewportHeight: viewportHeightPt,
            margin: marginPt, state: state)
    }
    func displayAnchor(
        displayYPt: CGFloat, fallbackPage: Int, state: DisplayLayoutState
    ) -> DisplayAnchor? {
        ReferenceDisplayLayout.anchor(
            self, displayY: displayYPt, fallbackPage: fallbackPage, state: state)
    }
    func restoreDisplayAnchor(
        _ anchor: DisplayAnchor, viewportHeightPt: CGFloat, state: DisplayLayoutState
    ) -> CGFloat? {
        ReferenceDisplayLayout.restore(
            self, anchor: anchor, viewportHeight: viewportHeightPt, state: state)
    }
    func displayPage(atDisplayYPt displayYPt: CGFloat, state: DisplayLayoutState) -> Int? {
        ReferenceDisplayLayout.currentPage(self, displayY: displayYPt, state: state)
    }
    func unshiftedPaperScrollY(
        displayYPt: CGFloat, fallbackPage: Int, state: DisplayLayoutState
    ) -> CGFloat? {
        ReferenceDisplayLayout.unshifted(
            self, displayY: displayYPt, fallbackPage: fallbackPage, state: state)
    }
    func paperGapTopPt(index: Int, state: DisplayLayoutState) -> CGFloat? {
        ReferenceDisplayLayout.paperGapTop(self, index: index, state: state)
    }
    func fittedPageShiftPt(page: Int, state: DisplayLayoutState) -> CGFloat? {
        ReferenceDisplayLayout.fittedShift(state, page: page)
    }
}
