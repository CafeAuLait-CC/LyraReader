import QtQuick

// Passive observation leaves the control's click, drag and keyboard handling intact.
HoverHandler {
    enabled: parent && parent.enabled
    cursorShape: Qt.PointingHandCursor
}
