import QtQuick
import LyraReader 1.0

WheelHandler {
    id: handler
    property bool scrollEnabled: true
    property bool zoomEnabled: true
    property bool horizontalOnly: false
    property bool paged: false
    signal turnRequested(bool forward)
    property real distance: 0
    property bool turned: false
    readonly property Timer pause: Timer { interval: 180; onTriggered: handler.resetGesture() }
    function resetGesture() { distance=0; turned=false; }
    onPagedChanged: { pause.stop(); resetGesture(); }
    function pageStep(dy, precise, phase) {
        if (phase === Qt.ScrollMomentum) return;
        if (!precise) {
            if (dy) turnRequested(dy > 0);
            return;
        }
        if (phase === Qt.ScrollBegin) resetGesture();
        if (phase === Qt.NoScrollPhase) pause.restart();
        else pause.stop();
        if (turned) return;
        distance += dy;
        if (Math.abs(distance) >= 12) {
            turned = true;
            turnRequested(distance > 0);
        }
    }
    orientation: horizontalOnly ? Qt.Horizontal : Qt.Vertical
    // The shared scroll offset delta: add it to contentX/contentY. The wheel policy owns the
    // sign, the precise-device identity and the 25 points per line; this component only maps
    // Qt's event shape and keeps its modifier/axis rules.
    signal scrollRequested(real dx, real dy)
    signal zoomRequested(real factor, real x, real y)
    target: null
    acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
    onWheel: function(event) {
        const precise = event.pixelDelta.x !== 0 || event.pixelDelta.y !== 0;
        if (event.modifiers & Qt.ControlModifier) {
            if (!handler.zoomEnabled) {
                event.accepted = false;
                return;
            }
            // Pointer zoom is a view gesture, not the wheel scroll policy: Qt's raw angle or
            // pixel distance scales the exponential factor directly.
            const delta = precise ? event.pixelDelta.y : event.angleDelta.y;
            handler.zoomRequested(Math.pow(1.0015, delta), event.x, event.y);
        } else if (handler.scrollEnabled) {
            const lines = Qt.styleHints.wheelScrollLines;
            let dx = WheelPolicy.scrollDelta(event.pixelDelta.x, event.angleDelta.x, precise, lines);
            let dy = WheelPolicy.scrollDelta(event.pixelDelta.y, event.angleDelta.y, precise, lines);
            if ((event.modifiers & Qt.ShiftModifier) && dx === 0) {
                dx = dy;
                dy = 0;
            }
            if (handler.horizontalOnly) {
                if (dx === 0) { event.accepted = false; return; }
                dy = 0;
            }
            if (handler.paged && dy !== 0) handler.pageStep(dy, precise, event.phase);
            else handler.scrollRequested(dx, dy);
        } else {
            event.accepted = false;
            return;
        }
        event.accepted = true;
    }
}
