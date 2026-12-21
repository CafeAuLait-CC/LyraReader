import AppKit

/// One turn per wheel detent or deliberate trackpad swipe. Some precision mice
/// omit phases, in which case a pause separates two gestures.
struct PagingGesture {
    private var distance: CGFloat = 0
    private var turned = false
    private var lastEvent: TimeInterval?

    mutating func direction(delta: CGFloat, phase: NSEvent.Phase, momentum: NSEvent.Phase,
                            precise: Bool, timestamp: TimeInterval) -> Bool? {
        guard momentum.isEmpty else { return nil }
        guard precise else { return delta == 0 ? nil : delta > 0 }
        if phase.contains(.began) || phase.contains(.mayBegin)
            || (phase.isEmpty && timestamp - (lastEvent ?? 0) > 0.18) {
            distance = 0
            turned = false
        }
        lastEvent = timestamp
        guard !turned, !phase.contains(.cancelled) else { return nil }
        distance += delta
        guard abs(distance) >= 12 else { return nil }
        turned = true
        return distance > 0
    }
}
