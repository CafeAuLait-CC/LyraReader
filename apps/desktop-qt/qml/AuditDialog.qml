import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import LyraReader 1.0

Dialog {
    id:audit
    objectName:"auditDialog"
    required property var host
    required property var colors
    property var session:null
    readonly property var rows:auditStore.state.records || []
    readonly property bool busy:auditStore.busy
    readonly property string error:auditStore.error
    parent:Overlay.overlay
    x:(host.width-width)/2;y:(host.height-height)/2
    width:Math.min(600,host.width-24);height:Math.min(660,host.height-32)
    title:qsTr("Local audit trail");modal:true;focus:true;standardButtons:Dialog.Close
    background:Rectangle {color:audit.colors.panelBg;border.color:audit.colors.separator;radius:8}
    AuditController {id:auditStore;objectName:"auditController"}
    onAboutToShow:auditStore.reload()
    onClosed:confirmation.close()
    function cancelTop(){if(confirmation.visible)confirmation.reject();else audit.reject();}
    readonly property alias store:auditStore
    readonly property bool blocking:visible || confirmation.visible
    function reload(){auditStore.reload();}
    function confirmClear(){confirmation.open();}
    function cancelAll(){confirmation.close();close();}
    contentItem:AuditTrailContent {
        host:audit.host;colors:audit.colors;controller:auditStore;session:audit.session
        onClearRequested:audit.confirmClear()
    }

    AuditClearConfirmation {
        id:confirmation;host:audit.host;colors:audit.colors;controller:auditStore
    }
}
