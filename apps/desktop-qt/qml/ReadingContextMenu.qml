import QtQuick
import QtQuick.Controls

// ContextMenu attached properties require Qt 6.9. Keep the Qt 6.7 frontend
// loadable and preserve the platform press/release policy on newer runtimes.
TapHandler {
    objectName: "readingContextMenu"
    property var menu: null
    // Qt::ContextMenuTrigger::Press is 0; the enum itself is absent in Qt 6.7.
    readonly property bool triggerOnPress: typeof Application.styleHints.contextMenuTrigger === "number"
        ? Application.styleHints.contextMenuTrigger === 0 : Qt.platform.os !== "windows"
    acceptedButtons: Qt.RightButton
    gesturePolicy: TapHandler.WithinBounds
    enabled: !!parent && !!menu
    function openMenu() {
        menu.parent = parent;
        menu.popup(point.position.x, point.position.y);
    }
    onPressedChanged: if (pressed && triggerOnPress) openMenu()
    onTapped: if (!triggerOnPress) openMenu()
}
