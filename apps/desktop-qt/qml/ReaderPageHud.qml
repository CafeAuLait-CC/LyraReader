import QtQuick
import QtQuick.Controls

// This overlay belongs to the canvas, never the window or its layout budget.
Item {
    id: hud
    required property var app
    readonly property var colors: app.colors
    readonly property var reader: app.currentReader
    readonly property string message: app.previewStatus || app.operationStatus
    readonly property bool reading: ["preparing", "starting", "reading", "failed"].includes(reader.documentReading.phase)
    readonly property bool hasPage: reader.pageCount > 0 && !app.focusReadingMode
    property bool showingMessage: false

    function editPage() {
        if (!hasPage || !app.commandActive) return;
        field.forceActiveFocus(Qt.ShortcutFocusReason);
        field.selectAll();
    }
    function showMessage() {
        showingMessage = !!message;
        if (showingMessage) hideMessage.restart();
        else hideMessage.stop();
    }
    onMessageChanged: showMessage()
    onReaderChanged: {
        showingMessage = false;
        if (field.activeFocus) app.focusReadingView();
    }

    Rectangle {
        id: pill
        objectName: "pagePill"
        readonly property string label: (hud.app.currentPage + 1) + " / " + hud.reader.pageCount
        visible: hud.hasPage
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 16
        anchors.horizontalCenter: parent.horizontalCenter
        width: Math.min(parent.width, (field.activeFocus ? Math.max(56, count.implicitWidth) : count.implicitWidth) + 24)
        height: count.implicitHeight + 12
        radius: height / 2
        color: hud.colors.raisedBg
        border.width: field.activeFocus ? 2 : 0
        border.color: hud.colors.focusRing
        Text {
            id: count
            anchors.centerIn: parent
            text: pill.label
            font.pixelSize: 12
            font.features: { "tnum": 1 }
            color: hud.colors.textPrimary
            visible: !field.activeFocus
            Accessible.ignored: true
        }
        TextField {
            id: field
            objectName: "pageNumber"
            anchors.fill: parent
            padding: 0
            background: null
            font: count.font
            opacity: activeFocus ? 1 : 0
            horizontalAlignment: TextInput.AlignHCenter
            verticalAlignment: TextInput.AlignVCenter
            color: hud.colors.textPrimary
            selectionColor: hud.colors.selectedBg
            selectedTextColor: hud.colors.selectedFg
            Accessible.name: qsTr("Go to page")
            Accessible.description: pill.label
            ToolTip.visible: hovered && !activeFocus
            ToolTip.text: qsTr("Go to page (Ctrl+L)")
            ToolTip.delay: 500
            inputMethodHints: Qt.ImhDigitsOnly
            validator: IntValidator { bottom: 1; top: Math.max(1, hud.reader.pageCount); locale: "C" }
            Binding {
                target: field
                property: "text"
                value: String(hud.app.currentPage + 1)
                when: !field.activeFocus
                restoreMode: Binding.RestoreNone
            }
            onActiveFocusChanged: if (activeFocus) selectAll()
            TapHandler { onTapped: hud.editPage() }
            Keys.onShortcutOverride: event => { if (event.key === Qt.Key_Escape) event.accepted = true; }
            Keys.onEscapePressed: hud.app.focusReadingView()
            onAccepted: {
                const page = Number(text);
                if (!Number.isInteger(page) || page < 1 || page > hud.reader.pageCount) return;
                hud.app.navigate(page - 1);
                hud.app.focusReadingView();
            }
        }
    }

    Timer {
        id: hideMessage
        interval: 8000
        onTriggered: {
            if (noticeHover.hovered || hud.app.regionSelecting) restart();
            else hud.showingMessage = false;
        }
    }
    Column {
        anchors.bottom: pill.top
        anchors.bottomMargin: 6
        anchors.horizontalCenter: parent.horizontalCenter
        spacing: 6
        visible: hud.hasPage
        Rectangle {
            id: notice
            visible: hud.showingMessage
            color: hud.colors.raisedBg
            radius: 8
            anchors.horizontalCenter: parent.horizontalCenter
            width: Math.max(0, Math.min(hud.width - 16, status.implicitWidth + 44, 560))
            height: status.implicitHeight + 12
            HoverHandler { id: noticeHover }
            Label {
                id: status
                objectName: "operationStatusLabel"
                textFormat: Text.PlainText
                text: hud.message
                x: 10; y: 6
                width: Math.max(0, parent.width - 42)
                wrapMode: Text.Wrap
                maximumLineCount: 3
                elide: Text.ElideRight
                color: hud.colors.textSecondary
                font.pixelSize: 12
                Accessible.role: Accessible.AlertMessage
                ToolTip.visible: truncated && noticeHover.hovered
                ToolTip.text: text.replace(/&/g, "&amp;").replace(/</g, "&lt;")
            }
            LyraToolButton {
                symbol: "close"
                width: 26; height: 26
                padding: 6
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("Dismiss message")
                onClicked: hud.showingMessage = false
            }
        }
        Button {
            objectName: "documentReadingStatusButton"
            anchors.horizontalCenter: parent.horizontalCenter
            text: hud.reader.documentReading.phase === "reading" ? qsTr("Reading document…") : qsTr("Document reading")
            visible: hud.reading
            onClicked: hud.app.openDocumentReading()
        }
    }
}
