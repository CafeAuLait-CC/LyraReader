import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Popup {
    id: prompt
    objectName: "pdfPasswordScreen"
    required property var app
    readonly property var ownerWindow: typeof app.nativeWindow === "undefined" ? app : app.nativeWindow
    property var owner: null
    property double generation: -1
    property bool submitting: false
    property string inlineError: ""
    property int editorEpoch: 0
    readonly property bool busy: owner ? owner.loading : false
    // An item in the owning window, including its tab/tool/menu chrome; no new surface.
    parent: ownerWindow.contentItem.parent
    x: 0; y: 0; width: parent.width; height: parent.height
    padding: 0; margins: 0
    popupType: Popup.Item
    modal: true; focus: true; dim: false
    closePolicy: Popup.CloseOnEscape
    enter: null; exit: null

    function dismiss() {
        field.clear();inlineError="";owner=null;generation=-1;close();
    }
    function showForCurrent() {
        const reader=app.currentReader;
        if(!reader || !reader.passwordRequired || reader.loading)return;
        if(owner!==reader || generation!==reader.documentGeneration)field.clear();
        owner=reader;generation=reader.documentGeneration;
        inlineError=reader.wrongPassword ? qsTr("Invalid password") : "";
        if(!visible)open();
        field.forceActiveFocus();
        if(reader.wrongPassword) {
            const epoch=generation,edited=editorEpoch;
            // Loading/readOnly bindings settle after their notification callbacks.
            // Do not select over a newer edit, replacement or cancelled prompt.
            Qt.callLater(function(){
                if(prompt.visible && prompt.owner===reader && prompt.generation===epoch
                    && prompt.editorEpoch===edited && !prompt.busy) {
                    field.forceActiveFocus();field.selectAll();
                }
            });
        }
    }
    function submitPassword() {
        if(!owner || owner!==app.currentReader || owner.documentGeneration!==generation){dismiss();return;}
        if(busy)return;
        if(!field.text.length){inlineError=qsTr("Enter the password to open this document.");return;}
        const reader=owner,epoch=generation,password=field.text;
        inlineError="";submitting=true;
        const accepted=reader.retryPassword(password,epoch);
        if(owner===reader)generation=reader.documentGeneration;
        submitting=false;
        if(!accepted)dismiss();
    }
    function cancelOpen() {
        const reader=owner,epoch=generation;
        dismiss();
        if(reader)reader.cancelPasswordOpen(epoch);
    }
    Component.onCompleted: Qt.callLater(showForCurrent)
    onOpened: field.forceActiveFocus()
    onClosed: if(owner)cancelOpen()
    Connections {
        target: prompt.owner
        function onDocumentReset(){if(!prompt.submitting)prompt.dismiss();}
        function onLoadingChanged(){
            if(!prompt.owner || prompt.submitting || prompt.owner.loading)return;
            if(prompt.owner.documentGeneration!==prompt.generation){prompt.dismiss();return;}
            if(prompt.owner.passwordRequired)prompt.showForCurrent();else prompt.dismiss();
        }
    }
    Connections {
        target: prompt.app
        function onVisibleChanged(){if(!prompt.app.visible)prompt.cancelOpen();}
    }
    background: Rectangle {
        objectName: "pdfPasswordSurface"
        color: prompt.app.colors.emptyBg
    }
    contentItem: Item {
        Column {
            id: layout
            objectName: "pdfPasswordLayout"
            anchors.centerIn: parent
            width: Math.min(352, Math.max(0, parent.width-48))
            spacing: 0
            ToolButton {
                anchors.horizontalCenter: parent.horizontalCenter
                width: 28; height: 28; padding: 0
                icon.source: "qrc:/icons/password-lock.svg"
                icon.color: prompt.app.colors.accent
                icon.width: 28; icon.height: 28
                background: null
                focusPolicy: Qt.NoFocus; hoverEnabled: false
                Accessible.ignored: true
                onClicked: field.forceActiveFocus()
            }
            Item {width: 1; height: 16}
            Label {
                width: parent.width
                text: qsTr("Password required")
                textFormat: Text.PlainText
                horizontalAlignment: Text.AlignHCenter
                font.pixelSize: 22; font.weight: Font.DemiBold
                color: prompt.app.colors.textPrimary
            }
            Item {width: 1; height: 7}
            Label {
                width: parent.width
                textFormat: Text.PlainText
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap; maximumLineCount: 2; elide: Text.ElideMiddle
                font.pixelSize: 14; color: prompt.app.colors.textSecondary
                text: prompt.owner ? qsTr("Enter the password for “%1”.").arg(prompt.owner.title) : ""
            }
            Item {width: 1; height: 24}
            TextField {
                id: field
                objectName: "pdfPasswordField"
                width: parent.width; height: 42
                leftPadding: 13; rightPadding: 13
                font.pixelSize: 15
                color: prompt.app.colors.textPrimary
                placeholderTextColor: prompt.app.colors.textPlaceholder
                readOnly: prompt.busy
                echoMode: TextInput.Password
                inputMethodHints: Qt.ImhHiddenText | Qt.ImhSensitiveData | Qt.ImhNoPredictiveText
                placeholderText: qsTr("Password")
                Accessible.name: qsTr("Password")
                onAccepted: prompt.submitPassword()
                onTextEdited: {++prompt.editorEpoch;prompt.inlineError="";}
                background: Rectangle {
                    radius: 9; color: prompt.app.colors.fieldBg
                    border.color: field.activeFocus ? prompt.app.colors.focusRing : prompt.app.colors.controlBorder
                    border.width: field.activeFocus ? 2 : 1
                }
            }
            Label {
                objectName: "pdfPasswordInlineError"
                width: parent.width; height: 30
                horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter
                wrapMode: Text.Wrap; maximumLineCount: 2; font.pixelSize: 12
                textFormat: Text.PlainText
                text: prompt.busy ? qsTr("Unlocking…") : prompt.inlineError
                color: prompt.busy ? prompt.app.colors.textSecondary : prompt.app.colors.errorFg
            }
            ReadingPrimaryButton {
                objectName: "pdfPasswordUnlock"
                app: prompt.app
                anchors.horizontalCenter: parent.horizontalCenter
                width: 124; height: 34
                text: qsTr("Unlock")
                enabled: !prompt.busy
                onClicked: prompt.submitPassword()
            }
        }
    }
}
