import QtQuick
import QtQuick.Controls

Item {
    id: link
    required property var app
    required property int page
    required property string helpText
    readonly property bool current: app.currentPage === page
    signal activated()
    implicitWidth: Math.max(currentLabel.implicitWidth, button.implicitWidth)
    implicitHeight: 22
    Label {
        id: currentLabel
        anchors.centerIn: parent
        visible: link.current
        text: qsTr("page %1").arg(link.page + 1)
        textFormat: Text.PlainText
        font.pixelSize: 11
        color: link.app.colors.textSecondary
        Accessible.name: text
        Accessible.description: qsTr("Current page")
        Accessible.selected: true
    }
    Button {
        id: button
        objectName: link.objectName + "Button"
        anchors.fill: parent
        visible: !link.current
        text: qsTr("page %1").arg(link.page + 1)
        flat: true
        font.pixelSize: 11; font.weight: Font.Medium
        implicitHeight: 22
        implicitWidth: implicitContentWidth
        padding: 0
        palette.buttonText: link.app.colors.accent
        ReadingPointingHand {}
        ToolTip.visible: hovered
        ToolTip.text: link.helpText
        ToolTip.delay: 500
        onClicked: link.activated()
    }
}
