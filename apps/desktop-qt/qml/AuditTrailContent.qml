import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id:trail
    required property var host
    required property var colors
    required property var controller
    required property var session
    readonly property var rows:controller.state.records || []
    readonly property bool busy:controller.busy
    readonly property string error:controller.error
    signal clearRequested()
    function actionName(key) {
        const names={summarise:qsTr("Summary"),selection_question:qsTr("Selection question"),translation:qsTr("Translation"),document_chat:qsTr("Document chat"),region_question:qsTr("Region question"),summary_layer:qsTr("Layered summary"),connection_test:qsTr("Connection test")};
        return names[key] || qsTr("Unknown action");
    }
    function outcomeName(key){return key==="sent" ? qsTr("Completed") : key==="failed" ? qsTr("Failed") : key==="cancelled" ? qsTr("Stopped") : key==="refused" ? qsTr("Refused before sending") : qsTr("Pending or interrupted");}
    function durationText(value){return value>9007199254740991 ? qsTr("About %1 ms").arg(value) : qsTr("%1 ms").arg(value);}
    function codeName(key) {
        const names={no_endpoint:qsTr("No endpoint"),no_api_key:qsTr("No API key"),signed_out:qsTr("Signed out"),connection_changed:qsTr("Connection changed"),keychain_unavailable:qsTr("Credential store unavailable"),vision_unsupported:qsTr("Image input unsupported"),empty_context:qsTr("Empty context"),nothing_relevant:qsTr("Nothing relevant"),invalid_settings:qsTr("Invalid settings"),not_configured:qsTr("Not configured"),http_error:qsTr("HTTP error"),unauthorized:qsTr("Authorization"),rate_limited:qsTr("Rate limited"),offline:qsTr("Offline"),local_server:qsTr("Local server"),unreachable:qsTr("Unreachable"),timeout:qsTr("Timeout"),protocol:qsTr("Protocol"),protocol_error:qsTr("Protocol"),unsupported_capability:qsTr("Unsupported capability"),provider_error:qsTr("Provider error"),settings:qsTr("Settings"),other:qsTr("Other")};
        return key ? names[key] || qsTr("Unknown result") : "";
    }

        spacing:8
        Label {Layout.fillWidth:true;wrapMode:Text.Wrap;text:qsTr("Stored only on this device. Each entry records an audited HTTP attempt, including retries: time, action, endpoint host, model, local/remote endpoint category, result and duration.");color:trail.colors.textSecondary}
        Label {Layout.fillWidth:true;wrapMode:Text.Wrap;text:qsTr("No document text, questions, answers, filenames, paths, image bytes or credentials are stored here. Viewing or clearing this trail sends nothing.");color:trail.colors.textSecondary}
        Label {objectName:"auditError";text:trail.error;visible:text.length>0;Layout.fillWidth:true;wrapMode:Text.Wrap;color:trail.colors.warningFg;textFormat:Text.PlainText}
        RowLayout {
            Layout.fillWidth:true
            Button {objectName:"refreshAuditTrail";text:qsTr("Refresh");enabled:!trail.busy;onClicked:controller.reload()}
            Button {objectName:"copyAuditTrail";text:qsTr("Copy metadata");enabled:!trail.busy && !trail.error && trail.rows.length>0 && !!trail.session;onClicked:trail.session.copyText(controller.metadata())}
            Button {objectName:"clearAuditTrail";text:qsTr("Clear…");enabled:!trail.busy && !trail.error && trail.rows.length>0;onClicked:trail.clearRequested()}
        }
        BusyIndicator {running:trail.busy;visible:running;Layout.alignment:Qt.AlignHCenter}
        Label {text:qsTr("Loaded snapshot: %1 entries").arg(trail.rows.length);Layout.fillWidth:true;wrapMode:Text.Wrap;color:trail.colors.textSecondary}
        Label {objectName:"auditEmpty";visible:!trail.busy && !trail.error && !trail.rows.length;text:qsTr("No requests recorded yet.");Layout.fillWidth:true;wrapMode:Text.Wrap}
        ListView {
            objectName:"auditRecords"
            Layout.fillWidth:true;Layout.fillHeight:true;clip:true;spacing:5;model:trail.visible ? trail.rows : []
            ScrollBar.vertical:ScrollBar{}
            delegate:Item {
                required property var modelData
                width:ListView.view.width;height:entry.implicitHeight+10
                ColumnLayout {
                    id:entry;anchors.left:parent.left;anchors.right:parent.right;anchors.margins:4;spacing:3
                    Label {text:modelData.time_label+" · "+trail.actionName(modelData.action);Layout.fillWidth:true;wrapMode:Text.Wrap;font.bold:true}
                    Label {text:trail.outcomeName(modelData.outcome)+" · "+(modelData.local ? qsTr("Local endpoint") : qsTr("Remote endpoint"))+" · "+trail.durationText(modelData.duration_ms);Layout.fillWidth:true;wrapMode:Text.Wrap;color:modelData.outcome==="failed" ? trail.colors.warningFg : trail.colors.textSecondary}
                    Label {visible:!!modelData.code;text:trail.codeName(modelData.code)+(modelData.http_status ? " · "+modelData.http_status : "");Layout.fillWidth:true;wrapMode:Text.Wrap;color:trail.colors.textSecondary}
                    Label {text:qsTr("Request %1").arg(modelData.id);Layout.fillWidth:true;wrapMode:Text.Wrap;font.pixelSize:10;color:trail.colors.textSecondary}
                    Rectangle {Layout.fillWidth:true;height:1;color:trail.colors.separator}
                }
            }
        }
        Label {text:qsTr("Newest %1 entries or %2 KiB are kept; older entries are removed.").arg(controller.state.max_records || 500).arg((controller.state.max_bytes || 262144)/1024);Layout.fillWidth:true;wrapMode:Text.Wrap;color:trail.colors.textSecondary;font.pixelSize:11}
        ToolButton {id:inventory;objectName:"auditInventoryToggle";text:qsTr("What AI requests send");checkable:true}
        ScrollView {
            visible:inventory.checked;Layout.fillWidth:true;Layout.preferredHeight:120;contentWidth:availableWidth;clip:true
            Label {width:parent.width;wrapMode:Text.Wrap;color:trail.colors.textSecondary;text:qsTr("The explicit request preview shows the context, instructions, model and generation settings sent to the selected endpoint. Depending on the action, context includes selected/page text, retrieved passages or eligible prior conversation. Region images are included only when enabled for the selected model. The PDF file and embedded attachments are not uploaded. Local audit metadata is never added to a request.")}
        }
    
}
