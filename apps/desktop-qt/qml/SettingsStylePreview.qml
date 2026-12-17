import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Button {
    id:choice
    required property var colors
    required property bool parchment
    required property bool selected
    implicitWidth:180;implicitHeight:148
    padding:8
    text:parchment ? qsTr("Parchment") : qsTr("Window")
    focusPolicy:Qt.StrongFocus
    Accessible.name:text
    Accessible.description:qsTr("Region conversation style preview")
    Accessible.checkable:true
    Accessible.checked:selected
    contentItem:ColumnLayout {
        spacing:8
        RegionPaperSurface {
            colors:choice.colors;parchment:choice.parchment
            Layout.fillWidth:true;Layout.fillHeight:true
            Accessible.ignored:true
            Column {
                anchors.fill:parent;anchors.margins:10;spacing:6
                Label {text:qsTr("Region conversation");font.pixelSize:10;font.weight:Font.DemiBold;color:choice.colors.textPrimary}
                Rectangle {width:parent.width;height:1;color:choice.colors.separator}
                Label {text:qsTr("A question about this passage");width:parent.width;elide:Text.ElideRight;font.pixelSize:9;color:choice.colors.textSecondary}
                Rectangle {width:parent.width*.85;height:3;radius:1;color:choice.colors.textSecondary;opacity:.25}
                Rectangle {width:parent.width*.65;height:3;radius:1;color:choice.colors.textSecondary;opacity:.25}
            }
        }
        Label {text:choice.text;Layout.alignment:Qt.AlignHCenter;font.pixelSize:12;color:choice.selected?choice.colors.selectedFg:choice.colors.textPrimary}
    }
    background:Rectangle {
        radius:8;color:choice.selected?choice.colors.selectedBg:choice.down?choice.colors.pressedBg:choice.hovered?choice.colors.hoverBg:"transparent"
        border.width:choice.visualFocus?2:choice.selected?1:0
        border.color:choice.visualFocus?choice.colors.focusRing:choice.colors.accentBorder
    }
}
