import QtQuick
import QtQuick.Controls

Item {
    id: overlay
    objectName: "focusModeOverlay"
    required property var app
    visible: app.focusReadingMode
    z: 200
    function focusExit() {exitButton.forceActiveFocus(Qt.TabFocusReason);}
    property bool hintShown: true
    readonly property alias hintAnimation: hintFade
    onVisibleChanged: hintShown=true
    Rectangle {
        anchors.fill: parent
        anchors.margins: 6
        visible: overlay.app.showFocusModeBorder
        radius: 10
        color: "transparent"
        border.width: .5
        border.color: overlay.app.colors.border
        Accessible.ignored: true
    }
    MouseArea {
        objectName: "focusWindowMoveArea"
        width: parent.width; height: 24
        acceptedButtons: Qt.LeftButton
        onPressed: overlay.app.startSystemMove()
    }
    FocusScope {
        width: 44; height: 44
        // The opaque scope stays in tab order while its hover-only button is transparent.
        activeFocusOnTab: true
        HoverHandler {id: cornerHover}
        LyraToolButton {
            id: exitButton
            objectName: "focusModeExit"
            x: 8; y: 8; width: 26; height: 26
            theme: overlay.app.colors
            opacity: cornerHover.hovered || activeFocus ? 1 : 0
            symbol: "focus-exit"
            text: qsTr("Turn off Focus Mode")
            display: AbstractButton.IconOnly
            focus: true
            focusPolicy: Qt.NoFocus
            Accessible.name: qsTr("Turn off Focus Mode")
            Accessible.description: qsTr("Turn off Focus Mode (Esc)")
            ToolTip.text: qsTr("Turn off Focus Mode (Esc)")
            onClicked: overlay.app.setFocusReadingMode(false)
            Keys.onTabPressed: function(event) {overlay.app.focusReadingView();event.accepted=true;}
            Keys.onBacktabPressed: function(event) {overlay.app.focusReadingView();event.accepted=true;}
        }
    }
    Rectangle {
        objectName: "focusModeExitHint"
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom; anchors.bottomMargin: 24
        width: Math.min(parent.width-24,hint.implicitWidth+28)
        height: hint.implicitHeight+16; radius: height/2
        color: overlay.app.colors.raisedBg
        border.color: overlay.app.colors.border
        opacity: overlay.hintShown ? 1 : 0
        visible: opacity>0
        Accessible.ignored: true
        Label {
            id: hint
            anchors.centerIn: parent
            text: qsTr("Press Esc to exit Focus Mode")
            textFormat: Text.PlainText
            color: overlay.app.colors.textPrimary
            font.pixelSize: 12; font.weight: Font.Medium
        }
        Behavior on opacity {
            enabled: !overlay.hintShown && !overlay.app.reduceMotion
            NumberAnimation {
                id: hintFade
                duration: 200
                easing.type: Easing.BezierSpline
                easing.bezierCurve: [0, 0, .58, 1, 1, 1]
            }
        }
    }
    Timer {interval: 3000; running: overlay.visible; onTriggered: overlay.hintShown=false}
}
