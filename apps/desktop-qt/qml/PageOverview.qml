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
        GridView {
            id: grid
            objectName: "pageOverview"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            // Match the overview grid, independent of the compact sidebar.
            readonly property int columns: Math.max(1, Math.floor((width - 28) / 224))
            cellWidth: Math.floor((width - 28) / columns)
            cellHeight: 300
            topMargin: 16
            bottomMargin: 16
            leftMargin: 14
            model: app.currentReader.pages
            keyNavigationEnabled: true
            function syncPage() {
                if (visible && count > 0) {
                    currentIndex = Math.max(0, Math.min(app.currentPage, count - 1));
                    positionViewAtIndex(currentIndex, GridView.Center);
                }
            }
            onVisibleChanged: syncPage()
            onCountChanged: Qt.callLater(syncPage)
            Connections {
                target: app
                function onCurrentPageChanged() {
                    grid.syncPage();
                }
            }
            ScrollBar.vertical: ScrollBar {}
            delegate: Item {
                id: cell
                required property var modelData
                required property int index
                objectName: "overviewPage" + index
                width: grid.cellWidth
                height: grid.cellHeight
                focus: GridView.isCurrentItem
                activeFocusOnTab: GridView.isCurrentItem
                function choosePage(modifiers) {
                    grid.currentIndex = index;
                    app.activateThumbnail(index, modifiers);
                }
                Accessible.role: Accessible.ListItem
                Keys.onMenuPressed: app.pageMenu.present(cell, index, Qt.point(width / 2, height / 2))
                Keys.onPressed: function(event) {
                    if (event.key === Qt.Key_F10 && (event.modifiers & Qt.ShiftModifier)) {
                        app.pageMenu.present(cell, index, Qt.point(width / 2, height / 2));
                        event.accepted = true;
                    }
                }
                TapHandler {
                    acceptedButtons: Qt.RightButton
                    onTapped: function(point) { app.pageMenu.present(cell, cell.index, point.position); }
                }
                Accessible.name: qsTr("Overview page %1").arg(index + 1)
                Accessible.description: qsTr("Space selects this page; Enter opens it. Control or Shift extends the selection.")
                Accessible.selectable: true
                Accessible.selected: app.selectedPages.indexOf(index) >= 0
                Accessible.onPressAction: choosePage(Qt.NoModifier)
                Keys.onSpacePressed: function (event) {
                    choosePage(event.modifiers);
                }
                Keys.onReturnPressed: {
                    app.navigate(index);
                    app.overviewVisible = false;
                }
                Rectangle {
                    objectName: "overviewHighlight" + cell.index
                    anchors.centerIn: parent
                    width: paper.width + 8
                    height: stack.implicitHeight + 8
                    radius: 6
                    readonly property bool chosen: app.selectedPages.indexOf(cell.index) >= 0
                    color: chosen ? app.colors.selectedBg : hover.hovered ? app.colors.hoverBg : "transparent"
                    border.width: chosen || overview.dropIndex === cell.index || cell.activeFocus ? 2 : 0
                    border.color: cell.activeFocus && !chosen ? app.colors.focusRing : app.colors.accentBorder
                    Column {
                        id: stack
                        anchors.centerIn: parent
                        spacing: 4
                        Rectangle {
                            id: paper
                            readonly property real thumbnailScale: Math.min(180 / cell.modelData.width, 250 / cell.modelData.height)
                            width: cell.modelData.width * thumbnailScale
                            height: cell.modelData.height * thumbnailScale
                            color: app.currentReader.paperBackground(app.paperAppearance)
                            border.color: app.colors.pageEdge
                            PdfPage {
                                resourceActive: cell.y + cell.height > grid.contentY && cell.y < grid.contentY + grid.height
                                anchors.fill: parent
                                anchors.margins: 1
                                paperAppearance: app.paperAppearance
                                controller: app.currentReader
                                pageIndex: cell.index
                                rasterScale: Math.min(width / cell.modelData.width, height / cell.modelData.height)
                                embeddedAnnotations: true
                            }
                            AnnotationsLayer {
                                anchors.fill: parent
                                app: overview.app
                                page: cell.index
                                zoom: Math.min(parent.width / cell.modelData.width, parent.height / cell.modelData.height)
                                ownOnly: true
                            }
                        }
                        Label {
                            textFormat: Text.PlainText
                            width: paper.width
                            horizontalAlignment: Text.AlignHCenter
                            text: String(cell.index + 1)
                            color: app.currentPage === cell.index ? app.colors.textPrimary : app.colors.textSecondary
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
                            app.navigate(cell.index);
                            app.overviewVisible = false;
                        }
                    }
                    DragHandler {
                        id: drag
                        enabled: app.canModifyPdf
                        target: null
                        onActiveChanged: {
                            if (active) {
                                overview.draggingPage = cell.index;
                                if (app.selectedPages.indexOf(cell.index) < 0)
                                    app.selectPage(cell.index,Qt.NoModifier);
                            } else if (overview.draggingPage >= 0) {
                                if (overview.dropIndex >= 0)
                                    app.movePages(overview.dropIndex);
                                overview.draggingPage = -1;
                                overview.dropIndex = -1;
                            }
                        }
                        onCentroidChanged: if (active) {
                            const p = grid.mapFromItem(null, centroid.scenePosition.x, centroid.scenePosition.y);
                            const index = grid.indexAt(p.x + grid.contentX, p.y + grid.contentY);
                            overview.dropIndex = index < 0 ? app.currentReader.pageCount : index;
                        }
                    }
                }
            }
        }
    }
}
