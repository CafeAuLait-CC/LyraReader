import CoreGraphics
import Foundation

/// What a split window shows beside its primary document.
///
/// The two modes are deliberately about *content*, not about a window layout: the window always
/// keeps its primary pane at the width it had before the split, and the second surface is either a
/// second document reader or the Lyra workspace. See ``ReaderSplitGeometry`` for the width
/// arithmetic and ``ReaderSession`` for the lifecycle.
public enum ReaderSplitMode: String, CaseIterable, Equatable, Sendable {
    /// Two independent document readers side by side, each with its own tabs, scroll and zoom.
    case document
    /// The primary document plus the Lyra assistant (chat, summary, translation, reading notes)
    /// as a full-height pane instead of the narrow right-hand drawer.
    case lyra

    /// The narrowest second surface this pane can use and still be useful.
    ///
    /// The document pane shows the same compact controls as a narrow reader window (a tab strip,
    /// a compact header with zoom and search, and the canvas), so it works at 320 pt. The Lyra
    /// pane's workspace bar falls back to icons at that point, but 360 pt keeps the assistant's
    /// message column readable, which is what the right drawer already assumes at its minimum.
    public var minimumPaneWidth: CGFloat {
        switch self {
        case .document: ReaderSplitGeometry.minimumDocumentPaneWidth
        case .lyra: ReaderSplitGeometry.minimumLyraPaneWidth
        }
    }
}

/// The arithmetic of opening a split: how wide the window has to become so that the primary
/// document keeps the exact width it had before the split.
///
/// **The rule.** A split never takes width away from the primary pane. The window grows by the
/// new pane's width plus the divider. The primary pane keeps the *window content width it had
/// before the split*, so its canvas content width is unchanged, and the reader's page geometry
/// does not reflow.
///
/// **Screens.** On a screen that cannot hold the preferred second width the window is clamped to
/// the screen and the second pane receives whatever is left — never the primary. If that remainder
/// cannot reach the pane's minimum, the split is refused with a spoken reason instead of opening a
/// useless sliver or silently halving the document. The pure function here is what both the shell
/// and the checks use, so the rule is testable without a particular physical display.
public enum ReaderSplitGeometry {
    /// The lane between the two panes: two hairlines and the split controls (swap/close).
    public static let dividerWidth: CGFloat = 22

    /// The minimum document pane that still shows a tab strip, compact header and a usable canvas.
    public static let minimumDocumentPaneWidth: CGFloat = 320

    /// The minimum Lyra pane, matching the assistant drawer's readable minimum.
    public static let minimumLyraPaneWidth: CGFloat = 360

    /// The Lyra pane's preferred width range. Within it the width tracks half of the primary
    /// pane, so a small window gets a 480 pt assistant and a large one gets a 640 pt reading
    /// column rather than a narrow strip beside an enormous page.
    public static let lyraPaneWidthRange: ClosedRange<CGFloat> = 480...640

    /// A plan that fits the current screen (or an unbounded one).
    public struct Plan: Equatable, Sendable {
        public let mode: ReaderSplitMode
        /// The captured primary pane (window content) width. The primary pane is pinned to it.
        public let primaryWidth: CGFloat
        /// The width allocated to the second surface.
        public let secondaryWidth: CGFloat
        public let dividerWidth: CGFloat
        /// Whether the screen could not hold the preferred secondary width.
        public let wasClamped: Bool

        public init(mode: ReaderSplitMode, primaryWidth: CGFloat, secondaryWidth: CGFloat,
                    dividerWidth: CGFloat = ReaderSplitGeometry.dividerWidth,
                    wasClamped: Bool) {
            self.mode = mode
            self.primaryWidth = primaryWidth
            self.secondaryWidth = secondaryWidth
            self.dividerWidth = dividerWidth
            self.wasClamped = wasClamped
        }

        /// The window content width the split needs. The window is set to exactly this (clamped by
        /// the caller to the screen), and the pane layout gives `primaryWidth` to the primary.
        public var totalContentWidth: CGFloat { primaryWidth + dividerWidth + secondaryWidth }

        /// The narrowest window content width that still honours this plan's primary pane.
        public var minimumContentWidth: CGFloat {
            primaryWidth + dividerWidth + mode.minimumPaneWidth
        }
    }

    /// Why a split could not be planned. The messages are shown in the shell's existing error
    /// surface and never silently swallowed.
    public enum Refusal: Equatable, Sendable {
        case invalidPrimaryWidth(CGFloat)
        case notEnoughRoom(availableWidth: CGFloat, requiredWidth: CGFloat)

        public var message: String {
            switch self {
            case .invalidPrimaryWidth:
                return "This window has no measurable width to split. Resize it and try again."
            case .notEnoughRoom:
                return "There isn’t enough room on this screen for a second pane without narrowing "
                    + "this document. Make the window narrower or use a wider display, then split again."
            }
        }
    }

    public enum Outcome: Equatable, Sendable {
        case opened(Plan)
        case refused(Refusal)
    }

    /// Plans a split for `mode`.
    ///
    /// - Parameters:
    ///   - primaryWidth: the window content width before the split; the primary keeps it.
    ///   - availableWidth: the current screen's visible width in points, or `nil` when the window
    ///     is not on a screen (a headless check). `nil` means "unbounded": the preferred width is
    ///     used and no clamp is recorded.
    public static func resolve(mode: ReaderSplitMode, primaryWidth: CGFloat,
                               availableWidth: CGFloat?) -> Outcome {
        guard primaryWidth.isFinite, primaryWidth >= 1 else {
            return .refused(.invalidPrimaryWidth(primaryWidth))
        }
        let preferred: CGFloat
        switch mode {
        case .document:
            // Two equally wide readers: the requested "the primary stays, the window grows by the
            // same width" shape. The second document is a full reader, tabs included.
            preferred = primaryWidth
        case .lyra:
            preferred = preferredLyraPaneWidth(primaryWidth: primaryWidth)
        }

        var secondary = preferred
        var clamped = false
        if let availableWidth {
            guard availableWidth.isFinite, availableWidth >= 1 else {
                return .refused(.notEnoughRoom(availableWidth: availableWidth,
                                               requiredWidth: primaryWidth + dividerWidth + mode.minimumPaneWidth))
            }
            let room = availableWidth - primaryWidth - dividerWidth
            let required = primaryWidth + dividerWidth + mode.minimumPaneWidth
            guard room >= mode.minimumPaneWidth else {
                return .refused(.notEnoughRoom(availableWidth: availableWidth, requiredWidth: required))
            }
            if secondary > room {
                secondary = room
                clamped = true
            }
        }

        let plan = Plan(mode: mode, primaryWidth: primaryWidth, secondaryWidth: secondary,
                        wasClamped: clamped)
        return .opened(plan)
    }

    /// The width a Lyra pane asks for at a given primary width, before the screen clamp.
    public static func preferredLyraPaneWidth(primaryWidth: CGFloat) -> CGFloat {
        guard primaryWidth.isFinite, primaryWidth >= 1 else {
            return lyraPaneWidthRange.lowerBound
        }
        return min(lyraPaneWidthRange.upperBound,
                   max(lyraPaneWidthRange.lowerBound, primaryWidth * 0.5))
    }
}
