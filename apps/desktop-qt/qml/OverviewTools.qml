pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: tools
    required property var app
    readonly property bool menuOpen: more.visible
    readonly property int count: app.selectedPages.length
    readonly property bool editable: app.canModifyPdf && !app.pendingDocumentSave && !app.pageEditBusy && !app.currentReader.pendingCommands
    readonly property bool targeted: editable && count > 0
    onVisibleChanged: if (!visible) more.close()
    Connections {
        target: tools.app
        function onCurrentReaderChanged() { more.close(); }
        function onSelectedPagesChanged() { if (more.visible) more.close(); }
        function onCommandActiveChanged() { if (!tools.app.commandActive) more.close(); }
    }
    component Tool: LyraToolButton { theme: tools.app.colors }
    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 10
        anchors.rightMargin: 10
        spacing: tools.width < 420 ? 2 : 6
        Tool {
            objectName: "overviewDone"
            display: AbstractButton.TextOnly
            text: qsTr("Done")
            fitLabel: true
            onClicked: tools.app.overviewVisible = false
        }
        Rectangle {
            Layout.leftMargin: 5
            Layout.rightMargin: 5
            implicitWidth: 1
            implicitHeight: 18
            color: tools.app.colors.separator
        }
        Label {
            text: tools.width < 350 ? String(tools.count) : qsTr("%1 selected").arg(tools.count)
            Accessible.name: qsTr("%1 selected").arg(tools.count)
            color: tools.app.colors.textSecondary
            font.pixelSize: 12
            Layout.fillWidth: true
            elide: Text.ElideRight
        }
        Tool {
            objectName: "overviewRotateLeft"
            symbol: "rotate"
            text: qsTr("Rotate Left")
            enabled: tools.targeted
            onClicked: tools.app.pageOperation({Rotate:{pages:tools.app.selectedPages, quarter_turns:-1}})
        }
        Tool {
            objectName: "overviewRotateRight"
            symbol: "rotate-right"
            text: qsTr("Rotate Right")
            enabled: tools.targeted
            onClicked: tools.app.pageOperation({Rotate:{pages:tools.app.selectedPages, quarter_turns:1}})
        }
        Tool {
            symbol: "document-download"
            text: qsTr("Extract")
            Accessible.name: qsTr("Extract Selected Pages")
            fitLabel: true
            display: tools.width < 470 ? AbstractButton.IconOnly : AbstractButton.TextBesideIcon
            enabled: tools.targeted
            onClicked: tools.app.chooseExport("extract")
        }
        Tool {
            symbol: "delete"
            text: qsTr("Delete Selected Pages")
            enabled: tools.targeted && tools.count < tools.app.currentReader.pageCount
            onClicked: tools.app.confirmPageDeletion()
        }
        Tool {
            id: moreButton
            objectName: "overviewMore"
            symbol: "more"
            text: qsTr("More page operations")
            selected: more.visible
            onClicked: more.openBelow(moreButton)
        }
    }
    LyraMenu {
        id: more
        objectName: "overviewOperations"
        theme: tools.app.colors
        parent: moreButton
        LyraMenuItem {
            objectName: "overviewResetRotation"
            text: qsTr("Reset Rotation")
            icon.source: "qrc:/icons/undo.svg"
            enabled: tools.targeted
            onTriggered: tools.app.pageOperation({ResetRotation:{pages:tools.app.selectedPages}})
        }
        LyraMenuSeparator {}
        LyraMenuItem {
            text: qsTr("Insert Blank Page Before")
            icon.source: "qrc:/icons/plus.svg"
            enabled: tools.targeted
            onTriggered: tools.app.pageOperation({InsertBlank:{index:Math.min.apply(null, tools.app.selectedPages)}})
        }
        LyraMenuItem {
            text: qsTr("Insert Blank Page After")
            icon.source: "qrc:/icons/plus.svg"
            enabled: tools.targeted
            onTriggered: tools.app.pageOperation({InsertBlank:{index:Math.max.apply(null, tools.app.selectedPages) + 1}})
        }
        LyraMenuItem {
            text: qsTr("Append Pages from PDFs…")
            icon.source: "qrc:/icons/pages.svg"
            enabled: tools.editable && !tools.app.currentReader.hasEditDrafts
            onTriggered: tools.app.showMergeDialog()
        }
        LyraMenuItem {
            text: qsTr("Split Pages…")
            icon.source: "qrc:/icons/pages.svg"
            enabled: tools.editable && !tools.app.currentReader.hasEditDrafts
            onTriggered: tools.app.showSplitDialog()
        }
        LyraMenuSeparator {}
        LyraMenuItem {
            text: qsTr("Undo Page Change")
            icon.source: "qrc:/icons/undo.svg"
            enabled: tools.editable && !tools.app.markState.can_undo && !!tools.app.markState.can_page_undo
            onTriggered: tools.app.undo()
        }
        LyraMenuItem {
            text: qsTr("Redo Page Change")
            icon.source: "qrc:/icons/redo.svg"
            enabled: tools.editable && !tools.app.markState.can_redo && !!tools.app.markState.can_page_redo
            onTriggered: tools.app.redo()
        }
        LyraMenuItem {
            text: qsTr("Discard Page Changes…")
            icon.source: "qrc:/icons/delete.svg"
            enabled: tools.editable && tools.app.pageEditsPending
            onTriggered: tools.app.confirmDiscardPages()
        }
        LyraMenuSeparator {}
        LyraMenuItem {
            text: qsTr("Move Pages Earlier")
            icon.source: "qrc:/icons/back.svg"
            enabled: tools.targeted && Math.min.apply(null, tools.app.selectedPages) > 0
            onTriggered: tools.app.movePages(Math.min.apply(null, tools.app.selectedPages) - 1)
        }
        LyraMenuItem {
            text: qsTr("Move Pages Later")
            icon.source: "qrc:/icons/next.svg"
            enabled: tools.targeted && Math.max.apply(null, tools.app.selectedPages) + 1 < tools.app.currentReader.pageCount
            onTriggered: tools.app.movePages(Math.max.apply(null, tools.app.selectedPages) + 2)
        }
        LyraMenuSeparator {}
        LyraMenuItem {
            text: qsTr("Apply to Original…")
            icon.source: "qrc:/icons/export.svg"
            enabled: tools.editable && !tools.app.originalReadOnly && tools.app.pageEditsPending
            onTriggered: tools.app.confirmReplace("pages")
        }
    }
}
