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
    property string radicalLayout: ""
    property var radicals: []
    property int radicalTiers: 0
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
            text: block.radicalLayout || block.markup; textFormat: TextEdit.RichText
            width: block.rendered ? Math.max(view.width, implicitWidth) : view.width
            readOnly: true; Accessible.editable: false; selectByMouse: true; selectByKeyboard: true
            wrapMode: block.rendered ? TextEdit.NoWrap : TextEdit.Wrap; padding: 0; background: null
            font.pixelSize: 17; color: block.app.colors.textPrimary
            topPadding: Math.max(0, block.radicalTiers - 1) * 5
            // Keep every atom selectable. Draw only the hook and rule, anchored
            // to the same no-wrap text layout as the caret and the raised degree.
            Repeater {
                model: block.radicals
                delegate: Item {
                    id: radical
                    required property var modelData
                    readonly property rect startRect: caret(modelData.start)
                    readonly property rect bodyRect: caret(modelData.start + 2)
                    readonly property rect endRect: caret(modelData.end)
                    function caret(index) {
                        if (!area.width || !area.contentHeight || !area.text || index < 0 || index >= area.length) return Qt.rect(0, 0, 0, 0);
                        return area.positionToRectangle(index);
                    }
                    x: startRect.x
                    y: startRect.y - 2 - 5 * (modelData.tier - 1)
                    width: Math.max(0, endRect.x - x + 1)
                    height: Math.max(0, startRect.y + startRect.height - y - 3)
                    readonly property real hookWidth: bodyRect.x - x
                    visible: width > hookWidth && hookWidth > 0
                    Rectangle {
                        objectName: "mathRadicalBar"
                        x: radical.hookWidth - 1.5
                        width: Math.max(0, radical.width - x)
                        height: 1
                        color: area.color
                    }
                    Canvas {
                        // Oversample just the small angled hook, never the formula width.
                        transformOrigin: Item.TopLeft
                        scale: 0.5
                        width: Math.min(96, Math.max(0, Math.ceil(radical.hookWidth * 2)))
                        height: Math.min(192, Math.ceil((radical.height + 1) * 2))
                        property color ink: area.color
                        onInkChanged: requestPaint()
                        onWidthChanged: requestPaint()
                        onHeightChanged: requestPaint()
                        onPaint: {
                            const ctx = getContext("2d");
                            ctx.clearRect(0, 0, width, height);
                            ctx.strokeStyle = ink;
                            ctx.lineWidth = 2.2;
                            ctx.beginPath();
                            ctx.moveTo(2, height - 14);
                            ctx.lineTo(width * 0.26, height - 18);
                            ctx.lineTo(width * 0.49, height - 4);
                            ctx.lineTo(width - 2, 1);
                            ctx.stroke();
                        }
                    }
                }
            }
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
                        kind: "math", source: block.sourceText, rendered: block.rendered,
                        readableMarkup: block.radicalLayout ? block.markup : ""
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
