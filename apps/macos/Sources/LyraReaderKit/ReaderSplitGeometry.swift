import CoreGraphics
import Foundation

public enum ReaderSplitMode: String, CaseIterable, Equatable, Sendable {
    case document, lyra

    public var minimumPaneWidth: CGFloat {
        self == .document ? ReaderSplitGeometry.minimumDocumentPaneWidth : ReaderSplitGeometry.minimumLyraPaneWidth
    }

    var minimumPrimaryWidth: CGFloat {
        // The Lyra layout keeps the document's full toolbar on its own side.
        self == .document ? ReaderSplitGeometry.minimumDocumentPaneWidth : 720
    }

    var minimumWidth: CGFloat {
        max(900, minimumPrimaryWidth + ReaderSplitGeometry.dividerWidth + minimumPaneWidth)
    }
}

public enum ReaderSplitGeometry {
    public static let dividerWidth: CGFloat = 1
    public static let minimumDocumentPaneWidth: CGFloat = 360
    public static let minimumLyraPaneWidth: CGFloat = 360
    public static let lyraPaneWidthRange: ClosedRange<CGFloat> = 480...640

    public struct Plan: Equatable, Sendable {
        public let mode: ReaderSplitMode
        /// Restore the original window independently of the initial or dragged split ratio.
        public let originalWidth: CGFloat
        public let primaryWidth: CGFloat
        public let secondaryWidth: CGFloat
        public let wasClamped: Bool
        public var dividerWidth: CGFloat { ReaderSplitGeometry.dividerWidth }
        public var totalContentWidth: CGFloat { primaryWidth + dividerWidth + secondaryWidth }
        public var minimumContentWidth: CGFloat { mode.minimumWidth }
        public var initialFraction: CGFloat { primaryWidth / (primaryWidth + secondaryWidth) }

        /// Both screen fitting and pointer drags use the same bounds, even after a swap.
        public func primaryWidth(in width: CGFloat, fraction: CGFloat) -> CGFloat {
            let usable = width - dividerWidth
            return max(mode.minimumPrimaryWidth, min(usable - mode.minimumPaneWidth, (usable * fraction).rounded()))
        }
    }

    public enum Refusal: Equatable, Sendable {
        case invalidPrimaryWidth(CGFloat)
        case notEnoughRoom(availableWidth: CGFloat, requiredWidth: CGFloat)

        public var message: String {
            switch self {
            case .invalidPrimaryWidth: "This window has no measurable width to split. Resize it and try again."
            case .notEnoughRoom: "There isn’t enough room for both panes on this screen. Try a wider display."
            }
        }
    }

    public enum Outcome: Equatable, Sendable {
        case opened(Plan)
        case refused(Refusal)
    }

    public static func resolve(mode: ReaderSplitMode, primaryWidth: CGFloat,
                               availableWidth: CGFloat?) -> Outcome {
        guard primaryWidth.isFinite, primaryWidth >= 1 else {
            return .refused(.invalidPrimaryWidth(primaryWidth))
        }
        let secondary = mode == .document ? primaryWidth : preferredLyraPaneWidth(primaryWidth: primaryWidth)
        let ideal = max(mode.minimumWidth, primaryWidth + dividerWidth + secondary)
        let available = availableWidth ?? ideal
        guard available.isFinite, available >= mode.minimumWidth else {
            return .refused(.notEnoughRoom(availableWidth: available, requiredWidth: mode.minimumWidth))
        }
        let usable = min(ideal, available) - dividerWidth
        let desired = mode == .document ? usable / 2 : (available < ideal ? usable * 0.65 : primaryWidth)
        let first = max(mode.minimumPrimaryWidth, min(usable - mode.minimumPaneWidth, desired.rounded()))
        return .opened(Plan(mode: mode, originalWidth: primaryWidth, primaryWidth: first,
                            secondaryWidth: usable - first, wasClamped: available < ideal))
    }

    public static func preferredLyraPaneWidth(primaryWidth: CGFloat) -> CGFloat {
        guard primaryWidth.isFinite, primaryWidth >= 1 else { return lyraPaneWidthRange.lowerBound }
        return min(lyraPaneWidthRange.upperBound, max(lyraPaneWidthRange.lowerBound, primaryWidth * 0.5))
    }
}
