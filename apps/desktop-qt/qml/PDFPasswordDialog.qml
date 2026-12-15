import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Dialog {
    id: prompt
    objectName: "pdfPasswordDialog"
    required property var app
    property var owner: null
    property double generation: -1
    property bool submitting: false
    property string inlineError: ""
    readonly property bool busy: owner ? owner.loading : false
    title: qsTr("Password required")
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(440, Math.max(240, app.width - 48))
    modal: true
    standardButtons: Dialog.Cancel
    closePolicy: Popup.CloseOnEscape

    function dismiss() {
        field.clear();inlineError="";owner=null;generation=-1;close();
    }
    function showForCurrent() {
        const reader=app.currentReader;
        if(!reader || !reader.passwordRequired || reader.loading)return;
        if(owner!==reader || generation!==reader.documentGeneration)field.clear();
        owner=reader;generation=reader.documentGeneration;
        inlineError=reader.wrongPassword ? qsTr("That password didn’t open the document. Try again.") : "";
        if(!visible)open();
        field.forceActiveFocus();
    }
    function submitPassword() {
        if(!owner || owner!==app.currentReader || owner.documentGeneration!==generation){dismiss();return;}
        if(busy)return;
        if(!field.text.length){inlineError=qsTr("Enter the password to open this document.");return;}
        const reader=owner,epoch=generation,password=field.text;
        field.clear();inlineError="";submitting=true;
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
    onOpened: {
        const cancel=standardButton(Dialog.Cancel);
        if(cancel)cancel.objectName="pdfPasswordCancel";
        field.forceActiveFocus();
    }
    onRejected: cancelOpen()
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
        function onVisibleChanged(){if(!prompt.app.visible)prompt.dismiss();}
    }
    contentItem: ColumnLayout {
        spacing: 12
        Label {
            Layout.fillWidth: true
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            text: prompt.owner ? qsTr("Enter the password for “%1”.").arg(prompt.owner.title) : ""
        }
        TextField {
            id: field
            objectName: "pdfPasswordField"
            Layout.fillWidth: true
            enabled: !prompt.busy
            echoMode: TextInput.Password
            inputMethodHints: Qt.ImhHiddenText | Qt.ImhSensitiveData | Qt.ImhNoPredictiveText
            placeholderText: qsTr("Password")
            Accessible.name: qsTr("Document password")
            onAccepted: prompt.submitPassword()
        }
        Label {
            objectName: "pdfPasswordInlineError"
            Layout.fillWidth: true
            visible: prompt.inlineError.length > 0
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
            text: prompt.inlineError
            color: prompt.app.colors.errorFg
        }
        Label {
            Layout.fillWidth: true
            visible: prompt.busy
            text: qsTr("Opening document…")
        }
    }
    footer: DialogButtonBox {
        Button {
            objectName: "pdfPasswordOpen"
            text: qsTr("Open")
            enabled: !prompt.busy
            DialogButtonBox.buttonRole: DialogButtonBox.ActionRole
            onClicked: prompt.submitPassword()
        }
    }
}
