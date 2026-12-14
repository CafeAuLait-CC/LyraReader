import Foundation
import LyraReaderKit

@MainActor private final class DensityTileEngine: PreviewEngine {
    private(set) var rasters = 0
    override func visiblePages(scrollYPt: CGFloat, viewportHeightPt: CGFloat,
                               gapPt: CGFloat, marginPt: CGFloat) -> [PagePlacement] {
        (0..<3).compactMap { page in
            let top = CGFloat(page) * 1200
            guard top + 1200 >= scrollYPt - marginPt,
                  top <= scrollYPt + viewportHeightPt + marginPt else { return nil }
            return PagePlacement(index: page, topPt: top, leftPt: 0, widthPt: 600, heightPt: 1200)
        }
    }
    override func rasterizeTile(page: Int, lod: UInt8, tileX: Int, tileY: Int,
                                tileSize: Int) async throws -> TileImage {
        rasters += 1
        return TileImage(page: page, lod: lod, tileX: tileX, tileY: tileY, sizePx: tileSize,
                         bgra: Data(repeating: 255, count: tileSize * tileSize * 4),
                         generation: UInt64(rasters + 1000))
    }
}

extension ReaderChecks {
    @MainActor static func screenDensityChecks(url: URL) async throws {
        let density: CGFloat = 3.013888934
        let image = PageImage(pixelWidth: 1845, pixelHeight: 2388,
                              pointSize: CGSize(width: 612, height: 792),
                              bgra: Data(), generation: 1, rasterScale: density)
        let quad = CanvasPage(placement: PagePlacement(index: -1, topPt: 0, leftPt: 0,
                                                       widthPt: 612, heightPt: 792), image: image)
        require(abs(quad.source.width * 1845 - 612 * density) < 1e-8
                && abs(quad.source.height * 2388 - 792 * density) < 1e-8,
                "fractional page pixels are clipped instead of squeezed into the paper")
        let engine = DensityTileEngine()
        let state = AppState(engine: engine, tileCacheBudgetBytes: 256 * 1024 * 1024,
                             preferFullPageRasters: false)
        state.setDeviceScale(2)
        state.zoomPercent = 140
        state.setViewportSize(CGSize(width: 900, height: 640))
        state.open(url: url)
        state.zoomPercent = 140
        state.reloadVisiblePages()
        func settled(_ scale: Double) -> Bool {
            let tiles = state.canvasPages.filter { $0.placement.index >= 0 }
            return state.scheduledTileWork == (0, 0) && !tiles.isEmpty
                && state.pinnedTiles.allSatisfy { $0.rasterScale == scale && state.isTileCached($0) }
                && tiles.allSatisfy { $0.image.rasterScale == CGFloat(scale) }
        }
        try await eventually("fractional screen density is used by tiles", { settled(2.8) })
        let original = state.pinnedTiles
        state.zoomPercent = 150
        state.reloadVisiblePages()
        try await eventually("a zoom inside the same LOD requests new density", { settled(3.0) })
        require(original.isDisjoint(with: state.pinnedTiles), "same-LOD densities have distinct cache keys")
        let beforeReturn = engine.rasters
        state.zoomPercent = 140
        state.reloadVisiblePages()
        try await eventually("returning to a cached fractional density is sharp", { settled(2.8) })
        require(engine.rasters == beforeReturn, "zoom-back reuses the original density's cached tiles")
        state.closeTab(0)
    }
}
