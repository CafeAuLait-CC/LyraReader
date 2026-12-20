import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: block
    required property var app
    required property string sourceText
    required property string markup
    property string textName: ""
    property bool rendered: false
    property var renderer: null
    readonly property var textControl: area
    Layout.minimumWidth: 0
    function reveal(owner, generation, source) {
        if (!area.activeFocus || !visible || !owner || app.currentReader !== owner
                || owner.documentGeneration !== generation || source !== sourceText) return;
        view.revealCursor(area);
    }
    AiHorizontalReadingView {
        id: view
        app: block.app; renderer: block.renderer; viewName: block.textName + "Math"
        Layout.fillWidth: true
        // A no-wrap line ends at the text width. Keep the caret and the
        // revealCursor trailing inset inside the clip at the last atom.
        measuredWidth: block.rendered ? area.implicitWidth + area.cursorRectangle.width + 2 : view.width
        measuredHeight: area.implicitHeight
        surfaceVisible: false
        showIndicator: block.rendered
        TextArea {
            id: area
            objectName: block.textName
            text: block.markup; textFormat: TextEdit.RichText
            width: block.rendered ? Math.max(view.width, implicitWidth) : view.width
            readOnly: true; Accessible.editable: false; selectByMouse: true; selectByKeyboard: true
            wrapMode: block.rendered ? TextEdit.NoWrap : TextEdit.Wrap; padding: 0; background: null
            font.pixelSize: 17; color: block.app.colors.textPrimary
            Accessible.name: qsTr("Mathematics: %1").arg(block.sourceText)
            ReadingContextMenu { menu: sourceMenu }
            Keys.onShortcutOverride: function(event) {
                if(event.key===Qt.Key_Menu || (event.key===Qt.Key_F10 && (event.modifiers & Qt.ShiftModifier)))event.accepted=true;
            }
            Keys.onPressed: function(event) {
                if(event.key===Qt.Key_Menu || (event.key===Qt.Key_F10 && (event.modifiers & Qt.ShiftModifier))) {
                    sourceMenu.popup(0,Math.max(0,Math.min(area.height,area.cursorRectangle.y+area.cursorRectangle.height)));
                    event.accepted=true;
                } else {
                    if (block.renderer) block.renderer.cursorKey(area, event, {
                        kind: "math", source: block.sourceText, rendered: block.rendered
                    });
                    if ([Qt.Key_Left, Qt.Key_Right, Qt.Key_Up, Qt.Key_Down, Qt.Key_Home,
                         Qt.Key_End, Qt.Key_PageUp, Qt.Key_PageDown].indexOf(event.key) >= 0) {
                        const owner = app.currentReader;
                        Qt.callLater(block.reveal, owner, owner ? owner.documentGeneration : 0, block.sourceText);
                    }
                }
            }
            ReadingTextToolTip {app: block.app; area: parent}
            LyraMenu {
                id: sourceMenu
                parent: area
                objectName: block.textName + "MathMenu"
                property string sourceSnapshot: ""
                onAboutToShow: sourceSnapshot = block.sourceText
                LyraMenuItem {
                    objectName: block.textName + "CopyMathSource"
                    text: qsTr("Copy LaTeX source")
                    onTriggered: if(block.app.session)block.app.session.copyText(sourceMenu.sourceSnapshot)
                }
            }
        }
    }
}
