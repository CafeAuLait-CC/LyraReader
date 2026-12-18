import QtQuick
import QtQuick.Controls

Dialog {
    id:confirmation
    required property var host
    required property var colors
    required property var controller
    objectName:"clearAuditConfirmation"
    property string fingerprint:""
    property int count:0
    parent:Overlay.overlay;x:(confirmation.host.width-width)/2;y:(confirmation.host.height-height)/2
    width:Math.min(390,confirmation.host.width-40);title:qsTr("Clear the local audit trail?");modal:true;focus:true;closePolicy:Popup.CloseOnEscape
    implicitHeight:Math.min(260,confirmation.host.height-48)
    standardButtons:Dialog.Cancel|Dialog.Ok
    onAboutToShow:{fingerprint=confirmation.controller.state.fingerprint || "";count=(confirmation.controller.state.records || []).length;}
    onAccepted:confirmation.controller.clear(fingerprint)
    onClosed:{fingerprint="";count=0;}
    contentItem:ScrollView {
        contentWidth:availableWidth;clip:true
        Text {
            objectName:"clearAuditDescription"
            width:parent.width;font:confirmation.font;color:confirmation.colors.textPrimary;textFormat:Text.PlainText;wrapMode:Text.Wrap
            text:qsTr("Permanently remove these %1 local metadata entries? This cannot be undone. Nothing is sent anywhere. If the trail changes, refresh and review it again.").arg(confirmation.count)
            Accessible.role:Accessible.StaticText
            Accessible.name:text
        }
    }
}
