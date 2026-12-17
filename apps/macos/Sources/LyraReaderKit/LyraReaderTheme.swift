import AppKit
import SwiftUI

/// Native semantic colors from docs/Lyra-Palette (sRGB). PDF pixels keep their source colors.
@MainActor
public enum LyraReaderTheme {
    private static let noteBackground: (light: UInt32, dark: UInt32) = (0xFFF0E6, 0x463126)
    private static let noteForeground: (light: UInt32, dark: UInt32) = (0x8A4C26, 0xF3BD94)

    private static func adaptive(_ light: UInt32, _ dark: UInt32) -> NSColor {
        adaptive(light, dark, alpha: 1)
    }

    private static func adaptive(_ light: UInt32, _ dark: UInt32, alpha: CGFloat) -> NSColor {
        NSColor(name: nil) { @Sendable appearance in
            let hex = appearance.bestMatch(from: [.aqua, .darkAqua]) == .darkAqua ? dark : light
            return NSColor(srgbRed: CGFloat((hex >> 16) & 255) / 255,
                           green: CGFloat((hex >> 8) & 255) / 255,
                           blue: CGFloat(hex & 255) / 255, alpha: alpha)
        }
    }

    /// Paper-bound stickers use the note tokens; inline comments retain their markup tint.
    /// Both choose their appearance from the paper rather than the containing window.
    static func noteIconColors(state: NoteGlyph.State, darkPaper: Bool,
                               highlight: AnnotationColor? = nil) -> (paper: NSColor, fold: NSColor, ink: NSColor) {
        func color(_ hex: UInt32) -> NSColor {
            NSColor(srgbRed: CGFloat((hex >> 16) & 255) / 255,
                    green: CGFloat((hex >> 8) & 255) / 255, blue: CGFloat(hex & 255) / 255, alpha: 1)
        }
        guard let highlight else {
            let base = color(darkPaper ? noteBackground.dark : noteBackground.light)
            let ink = color(darkPaper ? noteForeground.dark : noteForeground.light)
            // Give the small marker a visible colour change without moving its silhouette.
            let amount: CGFloat = switch state { case .normal: 0; case .hovered: 0.24; case .active: 0.36 }
            let paper = NSColor(
                srgbRed: base.redComponent * (1 - amount) + ink.redComponent * amount,
                green: base.greenComponent * (1 - amount) + ink.greenComponent * amount,
                blue: base.blueComponent * (1 - amount) + ink.blueComponent * amount, alpha: 1)
            return (paper, paper, ink)
        }
        let colors: (UInt32, UInt32, UInt32)
        if darkPaper {
            switch state {
            case .normal: colors = (0x413B2E, 0x534A35, 0xC1AB7F)
            case .hovered: colors = (0x4A4231, 0x60533B, 0xD3BC8C)
            case .active: colors = (0x51452F, 0x6D5938, 0xE7C07B)
            }
        } else {
            switch state {
            case .normal: colors = (0xF5ECD7, 0xE8DABE, 0x857252)
            case .hovered: colors = (0xEFE0BC, 0xDFCCA0, 0x79613A)
            case .active: colors = (0xEBD7A6, 0xD7BB7D, 0x735423)
            }
        }
        let base = (paper: color(colors.0), fold: color(colors.1), ink: color(colors.2))
        // Keep the paper artwork and its interaction states, with an opaque pastel tint from
        // the attached markup. Highlight opacity belongs to the text, not to this badge.
        let amount: CGFloat = darkPaper ? 0.28 : 0.4
        // A neutral light base keeps pale pink/blue highlights from inheriting the ordinary
        // sticker's yellow cast. Its brightness still follows the existing hover/open palette.
        let neutral = max(base.paper.redComponent, base.paper.greenComponent, base.paper.blueComponent)
        let tintedPaper = NSColor(
            srgbRed: (darkPaper ? base.paper.redComponent : neutral) * (1 - amount) + CGFloat(highlight.red) / 255 * amount,
            green: (darkPaper ? base.paper.greenComponent : neutral) * (1 - amount) + CGFloat(highlight.green) / 255 * amount,
            blue: (darkPaper ? base.paper.blueComponent : neutral) * (1 - amount) + CGFloat(highlight.blue) / 255 * amount, alpha: 1)
        // The pastel tint otherwise washes out the very small change in the base palette.
        // Deepen coloured markers on light paper; lift them on dark paper to retain contrast.
        let feedback: CGFloat = switch state { case .normal: 0; case .hovered: 0.18; case .active: 0.28 }
        let target: CGFloat = darkPaper ? 1 : 0
        let paper = NSColor(
            srgbRed: tintedPaper.redComponent * (1 - feedback) + target * feedback,
            green: tintedPaper.greenComponent * (1 - feedback) + target * feedback,
            blue: tintedPaper.blueComponent * (1 - feedback) + target * feedback, alpha: 1)
        let fold = NSColor(srgbRed: paper.redComponent * 0.86,
                           green: paper.greenComponent * 0.86, blue: paper.blueComponent * 0.86, alpha: 1)
        return (paper, fold, base.ink)
    }

    public static let windowBg = Color(nsColor: adaptive(0xFAFAFA, 0x201F1D))
    public static let titlebarBg = Color(nsColor: adaptive(0xF4F1EC, 0x24221F))
    public static let toolbarBg = Color(nsColor: adaptive(0xF7F4EF, 0x28251F))
    public static let tabbarBg = Color(nsColor: adaptive(0xF0EBE3, 0x211F1C))
    public static let sidebarBg = Color(nsColor: sidebarColor)
    public static let panelBgColor = adaptive(0xF8F6F2, 0x2B2823)
    public static let panelBg = Color(nsColor: panelBgColor)
    /// The floating preview's card colour.
    public static let raisedBgColor = adaptive(0xFFFDFA, 0x343029)
    public static let raisedBg = Color(nsColor: raisedBgColor)
    public static let menuBg = Color(nsColor: adaptive(0xFFFDFA, 0x343029))
    public static let fieldBg = Color(nsColor: adaptive(0xFFFDFA, 0x1F1D1A))
    public static let canvasBg = Color(nsColor: adaptive(0xE7E2D9, 0x171716))
    /// Low-emphasis scrim for an in-pane history overlay (not a modal dialog): the
    /// palette's modal-overlay hue at 10%, so the document stays readable beneath it.
    public static let historyScrim = Color(nsColor: adaptive(0x302B25, 0x000000, alpha: 0.10))
    public static let emptyBg = Color(nsColor: adaptive(0xEEEAE3, 0x1B1A18))
    public static let statusbarBg = Color(nsColor: adaptive(0xF4F1EC, 0x24221F))
    /// Dynamic NSColor forms of the text tokens, for callers that must resolve them under a
    /// concrete appearance (the preview typography checks do exactly that).
    public static let textPrimaryColor = adaptive(0x302B25, 0xF1ECE3)
    public static let textPrimary = Color(nsColor: textPrimaryColor)
    public static let textSecondaryColor = adaptive(0x655C50, 0xC8BFAF)
    public static let textSecondary = Color(nsColor: textSecondaryColor)
    public static let textTertiary = Color(nsColor: adaptive(0x675C50, 0xB4A995))
    public static let textPlaceholder = Color(nsColor: adaptive(0x786E62, 0xB0A38F))
    public static let textDisabled = Color(nsColor: adaptive(0xA79E90, 0x736D62))
    public static let iconPrimary = Color(nsColor: adaptive(0x5F564B, 0xD4C9B7))
    public static let iconSecondary = Color(nsColor: adaptive(0x7B7062, 0xADA18C))
    public static let border = Color(nsColor: adaptive(0xDDD6CA, 0x494237))
    public static let separator = Color(nsColor: adaptive(0xE5DFD5, 0x3C362E))
    public static let controlBorder = Color(nsColor: adaptive(0x8C8173, 0x9A8B73))
    public static let pageEdge = Color(nsColor: pageEdgeColor)
    public static let scrollThumb = Color(nsColor: scrollThumbColor)
    public static let scrollThumbHover = Color(nsColor: scrollThumbHoverColor)
    public static let accentColor = adaptive(0x88611B, 0xE7C07B)
    public static let accent = Color(nsColor: accentColor)
    public static let accentHover = Color(nsColor: adaptive(0x6E4C10, 0xF2D49F))
    public static let accentPressed = Color(nsColor: adaptive(0x573B09, 0xD6A654))
    public static let onAccent = Color(nsColor: adaptive(0xFFFFFF, 0x2D2417))
    public static let accentSoftColor = adaptive(0xF8EDD6, 0x3B3122)
    public static let accentSoft = Color(nsColor: accentSoftColor)
    public static let accentBorder = Color(nsColor: adaptive(0x9F752D, 0xC99B4F))
    public static let hoverBgColor = adaptive(0xEDE7DE, 0x3B3429)
    public static let hoverBg = Color(nsColor: hoverBgColor)
    public static let pressedBg = Color(nsColor: adaptive(0xE1D7C7, 0x4B3C27))
    public static let selectedBg = Color(nsColor: adaptive(0xF5DEB3, 0x514022))
    public static let selectedFg = Color(nsColor: adaptive(0x5B4319, 0xF5DEB3))
    public static let inactiveSelectionBg = Color(nsColor: adaptive(0xE9E2D8, 0x38342D))
    public static let inactiveSelectionFg = Color(nsColor: adaptive(0x665C50, 0xC0B5A4))
    public static let focusRing = Color(nsColor: adaptive(0x9A6A19, 0xE7C07B))
    public static let menuSelectedBg = Color(nsColor: adaptive(0xF5DEB3, 0x514022))
    public static let menuSelectedFg = Color(nsColor: adaptive(0x4C391C, 0xF5DEB3))
    public static let textSelectionBg = Color(nsColor: adaptive(0xE8D9AF, 0x5B4828))
    public static let textSelectionFg = Color(nsColor: adaptive(0x302B25, 0xFFF4DE))
    public static let searchMatchBg = Color(nsColor: adaptive(0xF7E8A4, 0x4C4025))
    public static let searchMatchFg = Color(nsColor: adaptive(0x342710, 0xF6E5AC))
    public static let searchCurrentBg = Color(nsColor: adaptive(0xE6B764, 0x7A571F))
    public static let searchCurrentFg = Color(nsColor: adaptive(0x342710, 0xFFF8E7))
    public static let bookmark = Color(nsColor: adaptive(0x9A6A19, 0xE7C07B))
    public static let noteBgColor = adaptive(noteBackground.light, noteBackground.dark)
    public static let noteBg = Color(nsColor: noteBgColor)
    public static let noteFg = Color(nsColor: noteTextColor)
    public static let successBg = Color(nsColor: adaptive(0xE9F3ED, 0x243A2D))
    public static let successFg = Color(nsColor: adaptive(0x2F6F53, 0x96CBA9))
    public static let warningBg = Color(nsColor: adaptive(0xFFF2D4, 0x40351F))
    public static let warningFg = Color(nsColor: adaptive(0x845E16, 0xE7C477))
    public static let errorBg = Color(nsColor: adaptive(0xFCECE8, 0x472B29))
    public static let errorFg = Color(nsColor: adaptive(0xAA3D36, 0xF0A59E))
    public static let infoBg = Color(nsColor: adaptive(0xEAF1F5, 0x293841))
    public static let infoFg = Color(nsColor: adaptive(0x386783, 0xA6C8DE))

    public static let sidebarColor = adaptive(0xF3EFE8, 0x24221E)
    public static let pageEdgeColor = adaptive(0xC7BFAF, 0x5C5345)
    public static let scrollThumbColor = adaptive(0x837968, 0x8D806D)
    public static let scrollThumbHoverColor = adaptive(0x746653, 0xAD9A7A)
    public static let canvasColor = adaptive(0xE7E2D9, 0x171716)
    public static let noteTextColor = adaptive(noteForeground.light, noteForeground.dark)
    public static let titlebarColor = adaptive(0xF4F1EC, 0x24221F)

    /// GPU clears are linear; the palette and PDF texture bytes are sRGB.
    static func canvasClear(appearance: NSAppearance) -> [Double] {
        clearComponents(of: canvasColor, appearance: appearance)
    }

    /// The same conversion for a caller that clears to something other than the reader canvas
    /// (the floating preview clears figure crops to its own card colour).
    static func clearComponents(of color: NSColor, appearance: NSAppearance) -> [Double] {
        var resolved = NSColor.black
        appearance.performAsCurrentDrawingAppearance {
            resolved = color.usingColorSpace(.sRGB) ?? color
        }
        return [resolved.redComponent, resolved.greenComponent, resolved.blueComponent].map {
            let value = Double($0)
            return value <= 0.04045 ? value / 12.92 : pow((value + 0.055) / 1.055, 2.4)
        }
    }
}

/// Shared by toolbar buttons; native keyboard focus and disabled behavior are preserved.
private struct LyraToolSelectionKey: EnvironmentKey {
    static let defaultValue = false
}

extension EnvironmentValues {
    var lyraToolSelected: Bool {
        get { self[LyraToolSelectionKey.self] }
        set { self[LyraToolSelectionKey.self] = newValue }
    }
}

extension View {
    /// Selection is environment data so the style identity survives a drawer/layout change.
    func lyraToolStyle(selected: Bool = false) -> some View {
        buttonStyle(LyraReaderToolStyle()).environment(\.lyraToolSelected, selected)
    }
}

struct LyraReaderToolStyle: ButtonStyle {
    func makeBody(configuration: Configuration) -> some View {
        ToolBody(configuration: configuration)
    }

    private struct ToolBody: View {
        let configuration: Configuration
        @Environment(\.lyraToolSelected) private var selected
        @Environment(\.isEnabled) private var enabled
        @State private var hovered = false

        var body: some View {
            configuration.label
                // Icon size only: a label that carries text applies ReaderToolbarFont to the Text
                // itself, closer to the text than this style, so the label keeps its own
                // toolbar/row typography.
                .font(ReaderToolbarTypography.iconFont)
                .frame(minWidth: 30, minHeight: 32)
                .padding(.horizontal, 3)
                .foregroundStyle(!enabled ? LyraReaderTheme.textDisabled :
                    (selected ? LyraReaderTheme.selectedFg : LyraReaderTheme.iconPrimary))
                .background(configuration.isPressed ? LyraReaderTheme.pressedBg :
                    (selected ? LyraReaderTheme.selectedBg : (hovered && enabled ? LyraReaderTheme.hoverBg : .clear)),
                    in: RoundedRectangle(cornerRadius: 6))
                .contentShape(RoundedRectangle(cornerRadius: 6))
                .onHover { hovered = $0 }
                .modifier(ReaderPointingHand(enabled: enabled))
        }
    }
}

/// Contiguous sidebar segments keep their surface visible, including without a pointer.
struct LyraReaderSidebarTabStyle: ButtonStyle {
    var selected: Bool

    func makeBody(configuration: Configuration) -> some View {
        configuration.label
            .font(.system(size: 14, weight: .medium))
            .frame(minHeight: 32)
            .foregroundStyle(selected ? LyraReaderTheme.selectedFg : LyraReaderTheme.iconPrimary)
            .background(configuration.isPressed ? LyraReaderTheme.pressedBg :
                (selected ? LyraReaderTheme.selectedBg : LyraReaderTheme.hoverBg))
            .contentShape(Rectangle())
    }
}

/// Inspector actions share the reader's semantic surfaces in both appearances.
struct ReaderPanelButtonStyle: ButtonStyle {
    var prominent = false
    var selected = false
    @Environment(\.isEnabled) private var enabled
    func makeBody(configuration: Configuration) -> some View {
        configuration.label
            .font(.system(size: 12, weight: .medium))
            .frame(maxWidth: .infinity, minHeight: 32)
            .foregroundStyle(!enabled ? LyraReaderTheme.textDisabled : prominent ? LyraReaderTheme.onAccent :
                (selected ? LyraReaderTheme.selectedFg : LyraReaderTheme.textPrimary))
            .background(!enabled ? LyraReaderTheme.panelBg : prominent ?
                (configuration.isPressed ? LyraReaderTheme.accentPressed : LyraReaderTheme.accent) :
                (configuration.isPressed ? LyraReaderTheme.pressedBg :
                    (selected ? LyraReaderTheme.selectedBg : LyraReaderTheme.fieldBg)),
                in: RoundedRectangle(cornerRadius: 6))
            .overlay(RoundedRectangle(cornerRadius: 6).strokeBorder(
                selected ? LyraReaderTheme.accentBorder : LyraReaderTheme.controlBorder))
            .opacity(enabled ? (configuration.isPressed ? 0.85 : 1) : 0.45)
    }
}

struct ReaderPanelSection<Content: View>: View {
    let title: String
    @ViewBuilder var content: Content
    var body: some View {
        VStack(alignment: .leading, spacing: 10) {
            Text(title.uppercased())
                .font(.system(size: 10, weight: .semibold))
                .tracking(0.7)
                .foregroundStyle(LyraReaderTheme.textTertiary)
            content
        }.frame(maxWidth: .infinity, alignment: .leading)
    }
}

struct ReaderPanelFieldStyle: @preconcurrency TextFieldStyle {
    @MainActor
    func _body(configuration: TextField<Self._Label>) -> some View {
        configuration
            .textFieldStyle(.plain)
            .font(.system(size: 12))
            .padding(.horizontal, 9).padding(.vertical, 7)
            .background(LyraReaderTheme.fieldBg, in: RoundedRectangle(cornerRadius: 5))
            .overlay(RoundedRectangle(cornerRadius: 5).strokeBorder(LyraReaderTheme.controlBorder))
    }
}
