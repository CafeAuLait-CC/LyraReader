import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Shapes

ListView {
    id: outline
    objectName: "outlineSidebar"
    required property var app
    readonly property var outlineModel: app.currentReader.outlineModel
    readonly property var readingPosition: visible && app.sidebarVisible && app.sidebarTab === "outline"
        && !app.currentReader.loading && !app.positionRestoring && app.currentReader.pageCount > 0
        ? app.outlineReadingPosition() : null
    model: outlineModel
    clip: true
    Accessible.role: Accessible.Tree
    Accessible.name: qsTr("Document outline")
    PanelWheelHandler { viewport: outline }
    ScrollBar.vertical: ScrollBar {}
    onReadingPositionChanged: syncPosition()
    onOutlineModelChanged: syncPosition()
    Component.onCompleted: syncPosition()
    function syncPosition() {
        if (!outlineModel) return;
        if (readingPosition && Number.isFinite(readingPosition.y))
            outlineModel.setPosition(readingPosition.page, readingPosition.y);
        else outlineModel.setPosition(-1, 0);
    }
    function context(id) {
        return {owner:app.currentReader, generation:app.currentReader.documentGeneration,
                model:outlineModel, revision:outlineModel.revision, id:id};
    }
    function current(ticket) {
        return visible && app.sidebarVisible && app.sidebarTab === "outline"
            && ticket && ticket.owner && ticket.owner === app.currentReader && ticket.model === outlineModel
            && ticket.generation === ticket.owner.documentGeneration && ticket.revision === outlineModel.revision;
    }
    function activate(ticket) {
        if (!current(ticket)) return;
        const item = ticket.model.entry(ticket.id);
        if (item.navigable && item.page < ticket.owner.pageCount) app.navigate(item.page, item.y);
        else if (item.hasChildren) ticket.model.toggle(ticket.id);
    }
    function toggle(ticket) {
        if (current(ticket)) ticket.model.toggle(ticket.id);
    }
    function revealCurrent() {
        reveal.ticket = context(outlineModel.currentEntry);
        reveal.restart();
    }
    Timer {
        id: reveal
        interval: 0
        property var ticket: null
        onTriggered: {
            if (!outline.visible || !outline.current(ticket)) return;
            const row = ticket.model.rowForEntry(ticket.id);
            if (row >= 0) outline.positionViewAtIndex(row, ListView.Contain);
        }
    }
    Connections {
        target: outline.outlineModel
        function onCurrentEntryChanged() { outline.revealCurrent(); }
        function onRevisionChanged() { outline.syncPosition(); outline.revealCurrent(); }
    }
    function focusEntry(id) {
        focusLater.ticket = context(id);
        focusLater.restart();
    }
    Timer {
        id: focusLater
        interval: 0
        property var ticket: null
        onTriggered: {
            if (!outline.current(ticket)) return;
            const row = ticket.model.rowForEntry(ticket.id);
            if (row < 0) return;
            outline.currentIndex = row;
            outline.positionViewAtIndex(row, ListView.Contain);
            outline.forceLayout();
            const delegate = outline.itemAtIndex(row);
            if (delegate) delegate.focusTarget();
        }
    }
    function handleKey(id, event, disclosure) {
        // Tree rows accept Return/Enter even when the platform's plain button
        // activation keys only include Space. Consume release to activate once.
        if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
            event.accepted = true;
            if (!event.isAutoRepeat) {
                if (disclosure) toggle(context(id));
                else activate(context(id));
            }
        } else event.accepted = key(id, event.key);
    }
    function releaseKey(event) {
        if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) event.accepted = true;
    }
    function key(id, key) {
        const item = outlineModel.entry(id);
        if (key === Qt.Key_Right) {
            if (item.hasChildren && !item.expanded) { toggle(context(id)); focusEntry(id); }
            else if (item.hasChildren) focusEntry(outlineModel.entryForRow(outlineModel.rowForEntry(id) + 1));
        } else if (key === Qt.Key_Left) {
            if (item.hasChildren && item.expanded) { toggle(context(id)); focusEntry(id); }
            else if (item.parent >= 0) focusEntry(item.parent);
        } else if ([Qt.Key_Up, Qt.Key_Down, Qt.Key_Home, Qt.Key_End].indexOf(key) >= 0) {
            const step = key === Qt.Key_Up || key === Qt.Key_End ? -1 : 1;
            let row = key === Qt.Key_Home ? 0 : key === Qt.Key_End ? count - 1 : outlineModel.rowForEntry(id) + step;
            for (; row >= 0 && row < count; row += step) {
                const next = outlineModel.entryForRow(row), candidate = outlineModel.entry(next);
                if (candidate.navigable || candidate.hasChildren) { focusEntry(next); break; }
            }
        } else return false;
        return true;
    }
    header: Label {
        width: outline.width
        padding: 8
        text: outline.outlineModel ? outline.outlineModel.notice : ""
        visible: text.length > 0
        height: visible ? implicitHeight : 0
        wrapMode: Text.Wrap
        textFormat: Text.PlainText
        color: outline.app.colors.textSecondary
        font.pixelSize: 12
    }
    delegate: FocusScope {
        id: row
        required property int entryId
        required property string title
        required property int depth
        required property bool hasChildren
        required property bool expanded
        required property bool currentSection
        required property bool navigable
        required property var targetPage
        objectName: "outlineRow" + entryId
        width: outline.width
        height: Math.max(36, targets.implicitHeight)
        function focusTarget() { target.forceActiveFocus(Qt.TabFocusReason); }
        Rectangle {
            x: 8
            width: parent.width - 16
            height: parent.height
            color: row.currentSection ? outline.app.colors.selectedBg : "transparent"
        }
        RowLayout {
            id: targets
            x: 8 + row.depth * 12
            width: Math.max(0, parent.width - x - 16)
            spacing: 3
            ToolButton {
                id: disclosure
                objectName: "outlineDisclosure" + row.entryId
                visible: row.hasChildren
                Layout.preferredWidth: 20
                Layout.preferredHeight: 32
                hoverEnabled: true
                activeFocusOnTab: true
                property var ticket: null
                Accessible.name: (row.expanded ? qsTr("Collapse %1") : qsTr("Expand %1")).arg(row.title)
                Accessible.description: row.expanded ? qsTr("Expanded") : qsTr("Collapsed")
                Accessible.onPressAction: clicked()
                onActiveFocusChanged: if (activeFocus) outline.currentIndex = outline.outlineModel.rowForEntry(row.entryId)
                onPressed: ticket = outline.context(row.entryId)
                onCanceled: ticket = null
                onClicked: { const action = ticket || outline.context(row.entryId); ticket = null; outline.toggle(action); }
                Keys.onPressed: event => outline.handleKey(row.entryId, event, true)
                Keys.onReleased: event => outline.releaseKey(event)
                HoverHandler { cursorShape: Qt.PointingHandCursor }
                background: Rectangle {
                    color: disclosure.down ? outline.app.colors.pressedBg : disclosure.hovered ? outline.app.colors.hoverBg : "transparent"
                    radius: 3
                    border.width: disclosure.visualFocus ? 2 : 0
                    border.color: outline.app.colors.focusRing
                }
                contentItem: Item {
                    Shape {
                        anchors.centerIn: parent
                        width: 8
                        height: 8
                        ShapePath {
                            strokeColor: row.currentSection ? outline.app.colors.selectedFg : outline.app.colors.iconPrimary
                            strokeWidth: 1.5
                            fillColor: "transparent"
                            startX: row.expanded ? 0 : 2
                            startY: row.expanded ? 2 : 0
                            PathLine { x: row.expanded ? 4 : 6; y: row.expanded ? 6 : 4 }
                            PathLine { x: row.expanded ? 8 : 2; y: row.expanded ? 2 : 8 }
                        }
                    }
                }
            }
            Item { visible: !row.hasChildren; Layout.preferredWidth: 20; Layout.preferredHeight: 32 }
            Button {
                id: target
                objectName: "outlineTarget" + row.entryId
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                implicitHeight: Math.max(36, contentItem.implicitHeight + 16)
                leftPadding: 0
                rightPadding: 0
                topPadding: 8
                bottomPadding: 8
                enabled: row.navigable || row.hasChildren
                activeFocusOnTab: true
                hoverEnabled: true
                property var ticket: null
                Accessible.role: Accessible.TreeItem
                Accessible.name: row.navigable ? qsTr("%1 · page %2").arg(row.title).arg(row.targetPage + 1) : row.title
                Accessible.description: qsTr("Level %1").arg(row.depth + 1) + (row.currentSection ? " · " + qsTr("Current section") : "")
                Accessible.selected: row.currentSection
                Accessible.onPressAction: if (enabled) clicked()
                onActiveFocusChanged: if (activeFocus) outline.currentIndex = outline.outlineModel.rowForEntry(row.entryId)
                onPressed: ticket = outline.context(row.entryId)
                onCanceled: ticket = null
                onClicked: { const action = ticket || outline.context(row.entryId); ticket = null; outline.activate(action); }
                Keys.onPressed: event => outline.handleKey(row.entryId, event, false)
                Keys.onReleased: event => outline.releaseKey(event)
                HoverHandler { cursorShape: target.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor }
                background: Rectangle {
                    color: target.down ? outline.app.colors.pressedBg : target.hovered && !row.currentSection ? outline.app.colors.hoverBg : "transparent"
                    border.width: target.visualFocus ? 2 : 0
                    border.color: outline.app.colors.focusRing
                    radius: 3
                }
                contentItem: RowLayout {
                    spacing: 8
                    Label {
                        objectName: "outlineTitle" + row.entryId
                        text: row.title
                        textFormat: Text.PlainText
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        Layout.alignment: Qt.AlignBaseline
                        wrapMode: Text.Wrap
                        font.pixelSize: 14
                        font.weight: row.currentSection ? Font.DemiBold : Font.Normal
                        color: row.currentSection ? outline.app.colors.selectedFg : outline.app.colors.textPrimary
                    }
                    Label {
                        objectName: "outlinePage" + row.entryId
                        visible: row.navigable
                        text: row.navigable ? row.targetPage + 1 : ""
                        textFormat: Text.PlainText
                        Layout.alignment: Qt.AlignBaseline
                        font.pixelSize: 12
                        font.weight: row.currentSection ? Font.DemiBold : Font.Normal
                        font.features: ({"tnum": 1})
                        color: row.currentSection ? outline.app.colors.selectedFg : outline.app.colors.textSecondary
                    }
                }
            }
        }
        Rectangle { x: 8; y: parent.height - 0.5; width: parent.width - 16; height: 0.5; color: outline.app.colors.separator }
    }
    Label {
        anchors.centerIn: parent
        width: parent.width - 30
        visible: outline.count === 0 && (!outline.outlineModel || !outline.outlineModel.notice.length)
        text: qsTr("This document has no outline.")
        wrapMode: Text.Wrap
        textFormat: Text.PlainText
        color: outline.app.colors.textSecondary
        horizontalAlignment: Text.AlignHCenter
    }
}
