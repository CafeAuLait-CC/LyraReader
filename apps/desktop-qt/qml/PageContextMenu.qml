import QtQuick
import QtQuick.Controls

LyraMenu {
    id: commands
    objectName: "pageContextMenu"
    required property var app
    parent: Overlay.overlay
    theme: app.colors
    property var owner: null
    property var generation
    property var revision
    property int page: -1
    readonly property bool current: !!owner && owner === app.currentReader && !owner.loading
        && owner.documentGeneration === generation && owner.data.document_revision === revision
        && page >= 0 && page < owner.pageCount
    readonly property bool editable: current && app.canModifyPdf && !app.pageEditBusy && !app.pendingDocumentSave
    onCurrentChanged: if (!current && visible) close()
    Connections {
        target: commands.app
        function onCommandActiveChanged() { if (!commands.app.commandActive) commands.close(); }
        function onEffectiveOverviewVisibleChanged() { commands.close(); }
    }

    function present(item, index, point) {
        if (!item || !app.currentReader || !parent || app.pageEditBusy || !app.commandActive) return;
        owner = app.currentReader;
        generation = owner.documentGeneration;
        revision = owner.data.document_revision;
        page = index;
        if (!current) return;
        focusReturnItem = item;
        item.forceActiveFocus(Qt.PopupFocusReason);
        const at = item.mapToItem(parent, point.x, point.y);
        popup(at.x, at.y);
    }

    function targetPage(modifiers) {
        return current && app.selectPage(page, modifiers);
    }
    function edit(operation) {
        if (editable && targetPage(Qt.NoModifier)) app.pageOperation(operation);
    }

    LyraMenuItem {
        objectName: "openPageHere"
        text: qsTr("Open in Current Window")
        icon.source: "qrc:/icons/document.svg"
        enabled: commands.current
        onTriggered: {
            if (!commands.targetPage(Qt.NoModifier)) return;
            commands.app.navigate(commands.page);
            commands.app.overviewVisible = false;
        }
    }
    LyraMenuItem {
        objectName: "openPageSeparate"
        text: qsTr("Open in New Window")
        icon.source: "qrc:/icons/window.svg"
        // A file URL cannot address a page added or reordered in a working revision.
        enabled: commands.current && !!commands.app.session && !commands.app.pageEditsPending
                 && !!String(commands.owner.fileUrl).length
        onTriggered: if (enabled) commands.app.session.openInNewWindow(commands.owner.fileUrl, commands.page)
    }
    LyraMenuSeparator {}
    LyraMenuItem {
        objectName: "selectContextPage"
        text: qsTr("Select Page")
        icon.source: "qrc:/icons/select.svg"
        onTriggered: commands.targetPage(Qt.NoModifier)
    }
    LyraMenuItem {
        objectName: "selectContextRange"
        text: qsTr("Select Range to Here")
        icon.source: "qrc:/icons/selection.svg"
        onTriggered: commands.targetPage(Qt.ShiftModifier)
    }
    LyraMenuSeparator {}
    LyraMenuItem {
        objectName: "rotateContextPage"
        text: qsTr("Rotate 90° Clockwise")
        icon.source: "qrc:/icons/rotate-right.svg"
        enabled: commands.editable
        onTriggered: commands.edit({Rotate:{pages:[commands.page],quarter_turns:1}})
    }
    LyraMenuItem {
        text: qsTr("Rotate 90° Anticlockwise")
        icon.source: "qrc:/icons/rotate.svg"
        enabled: commands.editable
        onTriggered: commands.edit({Rotate:{pages:[commands.page],quarter_turns:3}})
    }
    LyraMenuItem {
        objectName: "resetContextRotation"
        text: qsTr("Reset Rotation to Original")
        icon.source: "qrc:/icons/undo.svg"
        enabled: commands.editable
        onTriggered: commands.edit({ResetRotation:{pages:[commands.page]}})
    }
    LyraMenuItem {
        text: qsTr("Insert Blank Page Before")
        icon.source: "qrc:/icons/plus.svg"
        enabled: commands.editable
        onTriggered: commands.edit({InsertBlank:{index:commands.page}})
    }
    LyraMenuItem {
        text: qsTr("Insert Blank Page After")
        icon.source: "qrc:/icons/plus.svg"
        enabled: commands.editable
        onTriggered: commands.edit({InsertBlank:{index:commands.page + 1}})
    }
    LyraMenuItem {
        objectName: "deleteContextPage"
        text: qsTr("Delete Page…")
        icon.source: "qrc:/icons/delete.svg"
        enabled: commands.editable && commands.owner.pageCount > 1
        onTriggered: if (enabled && commands.targetPage(Qt.NoModifier)) commands.app.confirmPageDeletion()
    }
    LyraMenuItem {
        text: qsTr("Extract This Page…")
        icon.source: "qrc:/icons/export.svg"
        enabled: commands.editable
        onTriggered: if (enabled && commands.targetPage(Qt.NoModifier)) commands.app.chooseExport("extract")
    }
}
