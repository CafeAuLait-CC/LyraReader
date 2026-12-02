import AppKit
import SwiftUI

/// Track the button itself so the cursor overlay cannot consume its click.
struct ReaderPointingHand: ViewModifier {
    var enabled = true
    @Environment(\.isEnabled) private var isEnabled
    @State private var holdsCursor = false
    func body(content: Content) -> some View {
        content.onContinuousHover { phase in
            switch phase {
            case .active:
                guard enabled && isEnabled else { return }
                if !holdsCursor { NSCursor.pointingHand.push(); holdsCursor = true }
                NSCursor.pointingHand.set()
            case .ended: releaseCursor()
            }
        }.onChange(of: enabled) { _, value in if !value { releaseCursor() } }
            .onChange(of: isEnabled) { _, value in if !value { releaseCursor() } }
            .onDisappear(perform: releaseCursor)
    }
    private func releaseCursor() {
        if holdsCursor { NSCursor.pop(); holdsCursor = false }
    }
}
/// Native PDF overlay buttons register only their own active click surface.
class ReaderPointingButton: NSButton {
    override func resetCursorRects() {
        super.resetCursorRects()
        if isEnabled { addCursorRect(bounds, cursor: .pointingHand) }
    }
}
