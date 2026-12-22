import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import LyraReader 1.0

Item {
    id: overview
    required property var app
    property int draggingPage: -1
    property int dropIndex: -1
    property alias focusTarget: grid
    Rectangle { anchors.fill: parent; color: app.colors.canvasBg }
    MouseArea {
        anchors.fill: parent
        onClicked: { app.selectedPages = []; app.pageSelectionAnchor = null; }
    }
    ColumnLayout {
        anchors.fill: parent
        anchors.topMargin: 46
        spacing: 0
        Label {
            visible: text.length > 0
            Layout.fillWidth: true
            Layout.margins: 8
            wrapMode: Text.Wrap
            text: app.xfaReadOnly ? app.readOnlyReason
                : app.originalReadOnly ? qsTr("Signed PDF: export changes to a new copy. The signed original cannot be replaced.")
                : app.pageEditsPending ? qsTr("Page changes are staged. The original PDF stays unchanged until Apply.") : ""
            color: app.colors.textSecondary
            font.pixelSize: 11
        }
        ListView {
            id: grid
            objectName: "pageOverview"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            topMargin: 28
            bottomMargin: 28
            spacing: 24
            readonly property int gap: 28
            readonly property int columns: Math.max(1, Math.floor((width - gap) / (196 + gap)))
            readonly property real inset: Math.min(gap, Math.max(0, (width - 196) / 2))
            readonly property real cellWidth: Math.max(1, (width - 2 * inset - (columns - 1) * gap) / columns)
            readonly property var pages: visible ? app.currentReader.pages : []
            property int keyboardPage: -1
            model: Math.ceil(pages.length / columns)
            keyNavigationEnabled: false
            highlightMoveDuration: 0
            highlightResizeDuration: 0
            function targetPage(page, center) {
                if (!pages.length) return;
                keyboardPage = Math.max(0, Math.min(page, pages.length - 1));
                currentIndex = Math.floor(keyboardPage / columns);
                // A short page can sit halfway down an exceptionally tall row.
                // Keeping only the row's top edge visible would hide the focused cell.
                const tall = currentItem && currentItem.height > height;
                positionViewAtIndex(currentIndex, center || tall ? ListView.Center : ListView.Contain);
            }
            function syncPage() { targetPage(app.currentPage, true); }
            function resetDrag() {
                overview.draggingPage = -1;
                overview.dropIndex = -1;
            }
            // Coalesce row changes after layout. Destroy the pending work with its pane.
            Timer {
                id: layoutTimer
                interval: 0
                onTriggered: grid.targetPage(grid.keyboardPage < 0 ? app.currentPage : grid.keyboardPage, true)
            }
            onColumnsChanged: {
                resetDrag();
                if (pages.length) layoutTimer.restart();
            }
            onPagesChanged: {
                resetDrag();
                keyboardPage = -1;
                if (pages.length) layoutTimer.restart();
                else layoutTimer.stop();
            }
            Connections {
                target: app
                function onCurrentPageChanged() {
                    if (app.currentPage !== grid.keyboardPage) grid.syncPage();
                }
            }

            // Use laid-out rows, including the partially clipped first and last rows.
            // ListView estimates the heights of rows it has not instantiated yet.
            function insertionGap(point) {
                if (!visible || !contains(point)) return -1;
                const y = point.y + contentY;
                let nearest = null;
                let distance = Infinity;
                for (const row of contentItem.children) {
                    if (row.firstPage === undefined || row.y + row.height <= contentY || row.y >= contentY + height)
                        continue;
                    const dy = Math.max(0, row.y - y, y - row.y - row.height);
                    if (!nearest || dy < distance || (dy === distance && row.y < nearest.y)) {
                        nearest = row;
                        distance = dy;
                    }
                }
                if (!nearest) return -1;
                const first = nearest.firstPage;
                const end = first + nearest.pageCount;
                if (y < nearest.y) return first;
                if (y > nearest.y + nearest.height) return end;
                if (nearest.pageCount === 1)
                    return y < nearest.y + nearest.height / 2 ? first : end;
                for (let i = 0; i < nearest.pageCount; ++i) {
                    if (point.x < inset + i * (cellWidth + gap) + cellWidth / 2) return first + i;
                }
                return end;
            }
            ScrollBar.vertical: ScrollBar {}
            delegate: FocusScope {
                id: row
                required property int index
                readonly property int firstPage: index * grid.columns
                readonly property int pageCount: Math.max(0, Math.min(grid.columns, grid.pages.length - firstPage))
                width: grid.width
                height: strip.implicitHeight
                Row {
                    id: strip
                    x: grid.inset
                    spacing: grid.gap
                    Repeater {
                        model: row.pageCount
                        delegate: OverviewCell {
                            required property int index
                            page: row.firstPage + index
                            rowY: row.y
                            anchors.verticalCenter: parent.verticalCenter
                        }
                    }
                }
            }
        }
    }

    component OverviewCell: Item {
        id: cell
        required property int page
        required property real rowY
        readonly property var modelData: grid.pages[page]
        objectName: "overviewPage" + page
        width: grid.cellWidth
        height: highlight.height
        focus: page === grid.keyboardPage
        activeFocusOnTab: page === grid.keyboardPage
        function choosePage(modifiers) {
            grid.keyboardPage = page;
            grid.currentIndex = Math.floor(page / grid.columns);
            app.activateThumbnail(page, modifiers);
        }
        Accessible.role: Accessible.ListItem
        Keys.onMenuPressed: app.pageMenu.present(cell, page, Qt.point(width / 2, height / 2))
        Keys.onPressed: function(event) {
            if (event.key === Qt.Key_F10 && (event.modifiers & Qt.ShiftModifier)) {
                app.pageMenu.present(cell, page, Qt.point(width / 2, height / 2));
            } else if (event.key === Qt.Key_Left || event.key === Qt.Key_Right) {
                grid.targetPage(page + (event.key === Qt.Key_Left ? -1 : 1), false);
            } else if (event.key === Qt.Key_Up || event.key === Qt.Key_Down) {
                grid.targetPage(page + (event.key === Qt.Key_Up ? -grid.columns : grid.columns), false);
            } else {
                return;
            }
            event.accepted = true;
        }
        TapHandler {
            acceptedButtons: Qt.RightButton
            onTapped: function(point) { app.pageMenu.present(cell, cell.page, point.position); }
        }
        Accessible.name: qsTr("Overview page %1").arg(cell.page + 1)
        Accessible.description: qsTr("Space selects this page; Enter opens it. Control or Shift extends the selection.")
        Accessible.selectable: true
        Accessible.selected: app.selectedPages.indexOf(cell.page) >= 0
        Accessible.onPressAction: choosePage(Qt.NoModifier)
        Keys.onSpacePressed: function (event) {
            choosePage(event.modifiers);
        }
        Keys.onReturnPressed: {
            app.navigate(cell.page);
            app.overviewVisible = false;
        }
        Rectangle {
            id: highlight
            objectName: "overviewHighlight" + cell.page
            anchors.centerIn: parent
            width: paper.width + 8
            height: stack.implicitHeight + 8
            radius: 6
            readonly property bool chosen: app.selectedPages.indexOf(cell.page) >= 0
            color: chosen ? app.colors.selectedBg : hover.hovered ? app.colors.hoverBg : "transparent"
            border.width: chosen || cell.activeFocus ? 2 : 0
            border.color: cell.activeFocus && !chosen ? app.colors.focusRing : app.colors.accentBorder
            Column {
                id: stack
                anchors.centerIn: parent
                spacing: 4
                Rectangle {
                    id: paper
                    readonly property real thumbnailScale: cell.modelData ? width / cell.modelData.width : 0
                    width: Math.min(180, Math.max(1, cell.width - 8))
                    height: cell.modelData ? cell.modelData.height * thumbnailScale : 0
                    color: app.currentReader.paperBackground(app.paperAppearance)
                    border.color: app.colors.pageEdge
                    PdfPage {
                        resourceActive: cell.rowY + cell.y + cell.height > grid.contentY
                                        && cell.rowY + cell.y < grid.contentY + grid.height
                        anchors.fill: parent
                        anchors.margins: 1
                        paperAppearance: app.paperAppearance
                        controller: app.currentReader
                        pageIndex: cell.page
                        rasterScale: cell.modelData ? Math.min(width / cell.modelData.width, height / cell.modelData.height) : 0
                        embeddedAnnotations: true
                    }
                    AnnotationsLayer {
                        anchors.fill: parent
                        app: overview.app
                        page: cell.page
                        zoom: paper.thumbnailScale
                        ownOnly: true
                    }
                }
                Label {
                    textFormat: Text.PlainText
                    width: paper.width
                    horizontalAlignment: Text.AlignHCenter
                    text: String(cell.page + 1)
                    color: app.currentPage === cell.page ? app.colors.textPrimary : app.colors.textSecondary
                    font.pixelSize: 11
                }
            }
            HoverHandler {
                id: hover
            }
            MouseArea {
                anchors.fill: parent
                cursorShape: Qt.PointingHandCursor
                onClicked: function (mouse) {
                    cell.forceActiveFocus();
                    cell.choosePage(mouse.modifiers);
                }
                onDoubleClicked: {
                    app.navigate(cell.page);
                    app.overviewVisible = false;
                }
            }
            DragHandler {
                id: drag
                enabled: app.canModifyPdf
                target: null
                function gapAt(scenePoint) {
                    return grid.insertionGap(grid.mapFromItem(null, scenePoint.x, scenePoint.y));
                }
                onActiveChanged: if (active) {
                    overview.draggingPage = cell.page;
                    if (app.selectedPages.indexOf(cell.page) < 0)
                        app.selectPage(cell.page, Qt.NoModifier);
                    overview.dropIndex = gapAt(centroid.scenePosition);
                }
                onCentroidChanged: if (active && overview.draggingPage === cell.page)
                    overview.dropIndex = gapAt(centroid.scenePosition)
                onGrabChanged: function(transition, point) {
                    if (overview.draggingPage !== cell.page) return;
                    if (transition === PointerDevice.CancelGrabExclusive) {
                        grid.resetDrag();
                    } else if (transition === PointerDevice.UngrabExclusive) {
                        const gap = gapAt(point.scenePosition);
                        grid.resetDrag();
                        if (gap >= 0) app.movePages(gap);
                    }
                }
            }
            Rectangle {
                visible: overview.dropIndex === cell.page || afterLast
                readonly property bool afterLast: overview.dropIndex === grid.pages.length && cell.page === grid.pages.length - 1
                x: afterLast ? parent.width + 2 : -5
                width: 3
                height: parent.height
                color: app.colors.accentBorder
            }
        }
    }
}
