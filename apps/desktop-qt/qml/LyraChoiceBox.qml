import QtQuick
import QtQuick.Controls.Basic as Basic

Basic.ComboBox {
    id: control
    required property var app
    required property string symbol
    property int menuWidth: 240
    onEnabledChanged: if (!enabled) popup.close()
    implicitWidth: 80; implicitHeight: 28
    font.pixelSize: 13; font.weight: Font.Medium
    palette.buttonText: enabled ? app.colors.textPrimary : app.colors.textDisabled
    background: Rectangle {
        radius: 6; color: control.app.colors.fieldBg
        border.width: control.visualFocus ? 2 : 1
        border.color: control.visualFocus ? control.app.colors.focusRing : control.app.colors.controlBorder
    }
    popup.width: Math.max(control.width, Math.min(control.menuWidth, control.app.width - 32))
    popup.x: control.mirrored ? 0 : control.width - popup.width
    popup.margins: 8
    popup.padding: 4
    popup.background: Rectangle { radius: 6; color: control.app.colors.menuBg; border.color: control.app.colors.separator }
    delegate: LyraMenuItem {
        required property int index
        objectName: control.objectName + "Choice" + index
        theme: control.app.colors
        width: control.popup.availableWidth
        text: control.textAt(index).replace(/&/g, "&&")
        icon.source: "qrc:/icons/" + control.symbol + ".svg"
        highlighted: control.highlightedIndex === index
        checked: control.currentIndex === index
        checkColumn: true
        Accessible.checkable: true
    }
}
