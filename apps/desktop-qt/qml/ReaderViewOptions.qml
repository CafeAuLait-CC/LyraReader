pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic as Basic
import QtQuick.Layouts
import "ReaderLogic.js" as Logic

Basic.Popup {
    id: options
    required property var app
    readonly property var theme: app.colors
    readonly property bool loaded: app.currentReader.pageCount > 0
    readonly property var commands: [single, facing, overview, scrolling, original, warm, night, white, focusMode, readText, fullScreen]
    readonly property int count: commands.length
    readonly property int currentIndex: commands.findIndex(button => button.activeFocus)
    readonly property bool compact: app.nativeWindow.height < 490
    width: 350
    padding: compact ? 10 : 14
    margins: 5
    focus: true
    popupType: Popup.Item
    closePolicy: Popup.CloseOnPressOutsideParent | Popup.CloseOnEscape
    function openBelow(anchor) {
        if (visible) { close(); return; }
        x = anchor.width - width;
        y = anchor.height + 5;
        open();
    }
    function selectNext(step) {
        const start = currentIndex;
        for (let i = 1; i <= count; ++i) {
            const item = commands[(start + i * step + count) % count];
            if (item.enabled) { item.forceActiveFocus(Qt.TabFocusReason); break; }
        }
    }
    onOpened: commands.find(button => button.enabled).forceActiveFocus(Qt.PopupFocusReason)
    Connections {
        target: options.app.nativeWindow
        function onXChanged() { options.close(); }
        function onYChanged() { options.close(); }
        function onWidthChanged() { options.close(); }
        function onHeightChanged() { options.close(); }
        function onActiveChanged() { if (!options.app.nativeWindow.active) options.close(); }
    }
    background: Rectangle { color: options.theme.menuBg; radius: 9; border.color: options.theme.border }
    component Heading: Label {
        color: options.theme.textSecondary
        font.pixelSize: 12
        font.weight: Font.DemiBold
    }
    component Tile: LyraToolButton {
        theme: options.theme
        Layout.fillWidth: true
        Layout.preferredWidth: 1
        Layout.preferredHeight: 56
        icon.width: 16
        icon.height: 16
        padding: 4
        spacing: 4
        background: Rectangle {
            radius: 7
            color: parent.down ? options.theme.pressedBg : parent.selected ? options.theme.accentSoft
                 : parent.hovered && parent.enabled ? options.theme.hoverBg : "transparent"
            border.width: parent.visualFocus ? 2 : 1
            border.color: parent.visualFocus ? options.theme.focusRing
                : parent.selected ? options.theme.accentBorder : options.theme.border
        }
        font.pixelSize: 12
        display: AbstractButton.TextUnderIcon
        Accessible.name: text
    }
    component PaperTile: Tile {
        id: tile
        required property string preset
        objectName: "paperPreset_" + preset
        selected: options.app.paperAppearance === preset
        onClicked: options.app.applyReadingPreset(preset)
        contentItem: Column {
            topPadding: 4
            spacing: 4
            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter
                width: 36; height: 21; radius: 4
                border.color: options.theme.controlBorder
                color: tile.preset === "original" || tile.preset === "nightWhite" ? options.theme.documentPaper
                    : Logic.displayColor(options.theme.documentPaper, tile.preset)
                Label {
                    anchors.centerIn: parent
                    text: "Aa"
                    font.family: "serif"; font.pixelSize: 15
                    color: tile.preset === "night" ? options.theme.documentPaper : options.theme.documentInk
                }
            }
            Label {
                anchors.horizontalCenter: parent.horizontalCenter
                text: tile.text; font: tile.font
                color: tile.selected ? options.theme.selectedFg : options.theme.textPrimary
            }
        }
    }
    component Command: LyraMenuItem {
        id: rowButton
        property string hint: ""
        property string symbol: ""
        property bool selected: false
        theme: options.theme
        Layout.fillWidth: true
        Layout.preferredHeight: 30
        rightPadding: 98
        font.pixelSize: 13
        icon.source: "qrc:/icons/" + symbol + ".svg"
        highlighted: hovered || activeFocus
        Accessible.checked: selected
        Label {
            anchors.right: parent.right
            anchors.rightMargin: 8
            anchors.verticalCenter: parent.verticalCenter
            text: rowButton.hint
            font.pixelSize: 12
            color: rowButton.highlighted ? rowButton.foreground : rowButton.enabled ? options.theme.textSecondary : options.theme.textDisabled
        }
    }
    contentItem: ColumnLayout {
        spacing: options.compact ? 5 : 10
        Keys.onPressed: function(event) {
            if (event.key === Qt.Key_Escape) {
                options.close();
                options.parent.forceActiveFocus(Qt.BacktabFocusReason);
            } else if (event.key === Qt.Key_Down || event.key === Qt.Key_Right || event.key === Qt.Key_Tab) {
                options.selectNext(1);
            } else if (event.key === Qt.Key_Up || event.key === Qt.Key_Left || event.key === Qt.Key_Backtab) {
                options.selectNext(-1);
            } else if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && options.currentIndex >= 0) {
                options.commands[options.currentIndex].click();
            } else return;
            event.accepted = true;
        }
        Heading { text: qsTr("Page layout") }
        RowLayout {
            spacing: 6
            enabled: options.loaded
            Tile {
                id: single; objectName: "viewSingle"
                symbol: "document"; text: qsTr("Single")
                selected: !options.app.overviewVisible && options.app.layoutMode === "Continuous"
                onClicked: options.app.choosePageLayout("Continuous")
            }
            Tile {
                id: facing; objectName: "viewFacing"
                symbol: "view"; text: qsTr("Facing")
                selected: !options.app.overviewVisible && options.app.layoutMode === "Facing"
                onClicked: options.app.choosePageLayout("Facing")
            }
            Tile {
                id: overview; objectName: "viewOverview"
                symbol: "overview"; text: qsTr("Overview")
                selected: options.app.overviewVisible
                onClicked: { options.close(); options.app.showOverview(); }
            }
        }
        Command {
            id: scrolling; objectName: "viewContinuousScrolling"
            enabled: options.loaded
            symbol: "pages"; text: qsTr("Continuous Scrolling")
            hint: selected ? "✓" : ""
            selected: options.app.continuousScrolling
            Accessible.checkable: true
            onClicked: options.app.setContinuousScrolling(!options.app.continuousScrolling)
        }
        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: options.theme.separator }
        Heading { text: qsTr("Paper appearance") }
        RowLayout {
            spacing: 6
            PaperTile { id: original; preset: "original"; text: qsTr("Original") }
            PaperTile { id: warm; preset: "warm"; text: qsTr("Warm") }
            PaperTile { id: night; preset: "night"; text: qsTr("Night") }
            PaperTile { id: white; preset: "nightWhite"; text: qsTr("Night White") }
        }
        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: options.theme.separator }
        Command {
            id: focusMode
            enabled: options.loaded
            symbol: "focus-enter"; text: qsTr("Focus Mode"); hint: "Ctrl+Shift+F"
            onClicked: { options.close(); options.app.toggleFocusReadingMode(); }
        }
        Command {
            id: readText
            enabled: options.loaded && !options.app.overviewVisible
            symbol: "outline"; text: qsTr("Read Page Text"); hint: "Ctrl+Shift+R"
            Accessible.name: qsTr("Read Page Text (Ctrl+Shift+R)")
            Accessible.checkable: true
            selected: options.app.textViewVisible
            onClicked: { options.close(); options.app.setTextViewEnabled(!selected); }
        }
        Command {
            id: fullScreen
            symbol: "fit-page"; hint: "F11"
            text: options.app.nativeWindow.visibility === Window.FullScreen ? qsTr("Exit Full Screen") : qsTr("Full Screen")
            onClicked: { options.close(); options.app.toggleFullScreen(); }
        }
    }
}
