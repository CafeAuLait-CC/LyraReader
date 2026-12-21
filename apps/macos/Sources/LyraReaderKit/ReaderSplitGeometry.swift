import CoreGraphics
import Foundation

public enum ReaderSplitMode: String, CaseIterable, Equatable, Sendable {
    case document, lyra
}

public enum ReaderSplitGeometry {
    static let minimumWindowWidth: CGFloat = 900
    public static let dividerWidth: CGFloat = 1
    public static let minimumDocumentPaneWidth: CGFloat = 360
    public static let minimumLyraPaneWidth: CGFloat = 360

    public struct Plan: Equatable, Sendable {
        public let mode: ReaderSplitMode
        public let primaryWidth: CGFloat
        public let secondaryWidth: CGFloat
        public var dividerWidth: CGFloat { ReaderSplitGeometry.dividerWidth }
        public var totalContentWidth: CGFloat { primaryWidth + dividerWidth + secondaryWidth }
        // The shared header has the same minimum as a regular reader window.
        public var minimumContentWidth: CGFloat { minimumWindowWidth }
        public var initialFraction: CGFloat { primaryWidth / (primaryWidth + secondaryWidth) }

        public func primaryWidth(in width: CGFloat, fraction: CGFloat) -> CGFloat {
            let usable = max(0, width - dividerWidth)
            let minimum = mode == .lyra ? minimumLyraPaneWidth : minimumDocumentPaneWidth
            return max(min(minimumDocumentPaneWidth, usable / 2),
                       min(usable - minimum, (usable * fraction).rounded()))
        }
    }

    /// The window owns its frame. Only distribute the existing content width.
    static func plan(mode: ReaderSplitMode, windowWidth: CGFloat) -> Plan? {
        guard windowWidth.isFinite, windowWidth >= minimumWindowWidth else { return nil }
        let usable = windowWidth - dividerWidth
        let secondary = mode == .document
            ? floor(usable / 2)
            : min(640, max(minimumLyraPaneWidth, (usable * 0.35).rounded()))
        return Plan(mode: mode, primaryWidth: usable - secondary, secondaryWidth: secondary)
    }
}
