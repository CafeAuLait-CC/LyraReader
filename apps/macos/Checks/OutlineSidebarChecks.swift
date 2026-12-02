import AppKit
@testable import LyraReaderKit
import SwiftUI

extension ReaderChecks {
    @MainActor static func outlineSidebarChecks(root: URL) async throws {
        let state = AppState(engine: try RustEngine())
        state.setViewportSize(CGSize(width: 700, height: 260))
        require(state.open(url: root.appendingPathComponent("tests/fixtures/outline-positions.pdf")),
                "the outline interaction fixture opens")
        try await eventually("the outline interaction destinations load", { state.outline.count == 6 })
        state.sidebarTab = .outline
        let window = NSWindow(contentRect: CGRect(x: 100, y: 100, width: 280, height: 700),
                              styleMask: [.titled, .resizable], backing: .buffered, defer: false)
        let host = NSHostingView(rootView: SidebarView(state: state))
        window.contentView = host
        window.makeKeyAndOrderFront(nil)
        NSApplication.shared.activate(ignoringOtherApps: true)
        defer { window.orderOut(nil); window.contentView = nil }
        func markers(_ view: NSView) -> [OutlineControlMarker] {
            (view as? OutlineControlMarker).map { [$0] } ?? view.subviews.flatMap(markers)
        }
        func controls() -> [OutlineControlMarker] {
            host.layoutSubtreeIfNeeded()
            return markers(host)
        }
        func ids() -> Set<String> { Set(controls().map(\.id)) }
        func selected() -> String? { controls().first { $0.selected }?.id }
        func click(_ id: String) async throws {
            guard let target = controls().first(where: { $0.id == id }) else { fail("FAIL: missing \(id)") }
            target.scrollToVisible(target.bounds)
            try await Task.sleep(for: .milliseconds(40))
            let rect = target.convert(target.bounds, to: nil)
            for type in [NSEvent.EventType.leftMouseDown, .leftMouseUp] {
                window.sendEvent(NSEvent.mouseEvent(with: type, location: CGPoint(x: rect.midX, y: rect.midY),
                    modifierFlags: [], timestamp: ProcessInfo.processInfo.systemUptime,
                    windowNumber: window.windowNumber, context: nil, eventNumber: 1, clickCount: 1,
                    pressure: type == .leftMouseUp ? 0 : 1)!)
            }
        }
        try await eventually("hosted outline initially shows only its three root headings", {
            ids() == ["row.0", "row.1", "row.5", "disclosure.1"]
        })
        try captureReadingInteraction(host, name: "outline-collapsed-light")
        try await click("disclosure.1")
        try await eventually("clicking the disclosure shows immediate child chapters only", {
            ids().contains("row.2") && ids().contains("row.4") && !ids().contains("row.3")
        })
        try await click("disclosure.2")
        try await eventually("a second disclosure reveals its own child", { ids().contains("row.3") })
        try await click("row.2")
        try await eventually("clicking a subsection updates its live highlight", { selected() == "row.2" })
        state.scroll(byScreenPoints: 160 * state.zoomFactor)
        try await eventually("PDF scrolling updates the hosted outline within the same page", { selected() == "row.3" })
        try captureReadingInteraction(host, name: "outline-expanded-light")
        try await click("disclosure.1")
        try await eventually("collapsing the current branch highlights its visible parent", {
            !ids().contains("row.2") && !ids().contains("row.3") && selected() == "row.1"
        })
        state.scroll(byScreenPoints: -20 * state.zoomFactor)
        try await Task.sleep(for: .milliseconds(80))
        require(!ids().contains("row.2"), "scrolling never reopens a branch collapsed by the reader")
        window.appearance = NSAppearance(named: .darkAqua)
        try await click("disclosure.1")
        try await Task.sleep(for: .milliseconds(100))
        try captureReadingInteraction(host, name: "outline-expanded-dark")
        print("Outline disclosure and hosted reading-highlight checks passed")
    }
}
