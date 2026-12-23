import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Pane {
    id: view
    required property var app
    readonly property var owner: app.currentReader
    readonly property int page: app.currentPage
    readonly property var extracted: owner.textPages[page.toString()]
    property int textSize: 16
    property alias focusTarget: pageText
    function zoomBy(factor) {
        textSize = Math.max(12, Math.min(40, Math.round(textSize * factor)));
    }
    readonly property bool compact: width < 360
    padding: compact ? 10 : 18
    background: Rectangle {
        color: app.colors.raisedBg
        radius: 10
        border.color: app.colors.border
    }
    Keys.onShortcutOverride: function(event) {
        if (event.key === Qt.Key_Escape && !event.modifiers) event.accepted = true;
    }
    Keys.onEscapePressed: function(event) {
        app.setTextViewEnabled(false);
        event.accepted = true;
    }
    function refresh(focus) {
        if (!visible || page < 0 || page >= owner.pageCount)
            return;
        owner.requestText(page);
        if (focus)
            Qt.callLater(function () {
                if (view.visible)
                    pageText.forceActiveFocus();
            });
    }
    onVisibleChanged: refresh(visible)
    onPageChanged: refresh(false)
    onOwnerChanged: refresh(false)
    Shortcut {
        sequence: "Alt+PageDown"
        enabled: view.visible && view.app.commandActive && view.page + 1 < view.owner.pageCount
        onActivated: app.navigate(view.page + 1)
    }
    Shortcut {
        sequence: "Alt+PageUp"
        enabled: view.visible && view.app.commandActive && view.page > 0
        onActivated: app.navigate(view.page - 1)
    }
    Connections {
        target: view.owner
        function onDocumentChanged() {
            view.refresh(false);
        }
    }
    ColumnLayout {
        anchors.fill: parent
        spacing: 10
        RowLayout {
            Layout.fillWidth: true
            spacing: 2
            Label {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                text: qsTr("Page %1").arg(view.page + 1)
                elide: Text.ElideRight
                color: app.colors.textPrimary
                font.pixelSize: 15
                font.weight: Font.DemiBold
            }
            LyraToolButton {
                symbol: "back"
                text: qsTr("Previous page")
                enabled: view.page > 0
                onClicked: app.navigate(view.page - 1)
            }
            LyraToolButton {
                symbol: "next"
                text: qsTr("Next page")
                enabled: view.page + 1 < view.owner.pageCount
                onClicked: app.navigate(view.page + 1)
            }
            LyraToolButton {
                visible: !view.compact
                symbol: "minus"
                text: qsTr("Decrease text size")
                enabled: view.textSize > 12
                onClicked: view.textSize -= 2
            }
            LyraToolButton {
                visible: !view.compact
                symbol: "plus"
                text: qsTr("Increase text size")
                enabled: view.textSize < 40
                onClicked: view.textSize += 2
            }
            LyraToolButton {
                objectName: "pageTextDone"
                display: AbstractButton.TextOnly
                text: qsTr("Done")
                Accessible.name: qsTr("Return to page view (Ctrl+Shift+R)")
                onClicked: app.setTextViewEnabled(false)
            }
        }
        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: app.colors.separator }
        BusyIndicator {
            Layout.alignment: Qt.AlignHCenter
            visible: !view.extracted && !view.owner.error.length
            running: visible
        }
        Label {
            textFormat: Text.PlainText
            visible: !!view.extracted && !view.extracted.text.length
            text: qsTr("No readable text on this page.")
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: app.colors.textSecondary
        }
        ScrollView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: availableWidth
            TextArea {
                id: pageText
                objectName: "accessiblePageText"
                text: view.extracted ? view.extracted.text : ""
                textFormat: TextEdit.PlainText
                readOnly: true
                selectByKeyboard: true
                selectByMouse: true
                wrapMode: TextEdit.Wrap
                color: app.colors.textPrimary
                font.pixelSize: view.textSize
                padding: 6
                background: Rectangle {
                    color: app.colors.raisedBg
                    border.width: pageText.activeFocus ? 2 : 0
                    border.color: pageText.activeFocus ? app.colors.focusRing : app.colors.border
                    radius: 4
                }
                Accessible.name: qsTr("Page %1 text").arg(view.page + 1)
                Accessible.description: qsTr("Read-only page text. Select with the keyboard and copy with Control+C. Page view preserves the original layout.")
                Accessible.editable: false
                Accessible.readOnly: true
                Keys.onPressed: function (event) {
                    if (event.key === Qt.Key_R && event.modifiers === (Qt.ControlModifier | Qt.ShiftModifier)
                            && app.readerKeyboardEnabled) {
                        app.setTextViewEnabled(false); event.accepted = true; return;
                    }
                    if (!(event.modifiers & Qt.AltModifier))
                        return;
                    if (event.key === Qt.Key_PageDown && view.page + 1 < view.owner.pageCount) {
                        app.navigate(view.page + 1);
                        event.accepted = true;
                    } else if (event.key === Qt.Key_PageUp && view.page > 0) {
                        app.navigate(view.page - 1);
                        event.accepted = true;
                    }
                }
            }
        }
    }
}
