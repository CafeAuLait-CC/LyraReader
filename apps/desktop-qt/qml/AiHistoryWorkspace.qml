import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id:workspace
    required property var app
    property bool active:false
    property bool chat:false
    property bool canStartChat:false
    property bool currentTask:true
    property string documentTitle:""
    property bool chatPinned:true
    property bool summaryPinned:false
    property bool overlayVisible:false
    readonly property bool canPin:active && !!app.assistantDetached && width>=570
    readonly property bool expanded:active && (canPin ? (chat?chatPinned:summaryPinned) : overlayVisible)
    readonly property real columnWidth:canPin?190:Math.min(256,width*.8)
    readonly property alias detail:detailHost
    readonly property alias list:historyList
    signal presentationChanged()
    signal newChatRequested()
    signal currentTaskRequested()
    clip:true
    function setExpanded(value) {
        if(!active)return;
        if(canPin){if(chat)chatPinned=value;else summaryPinned=value;}
        else overlayVisible=value;
    }
    function toggle(){setExpanded(!expanded);}
    function picked(){overlayVisible=false;}
    function dismiss(){if(!overlayVisible)return false;overlayVisible=false;return true;}
    onCanPinChanged:overlayVisible=false
    onChatChanged:overlayVisible=false
    onExpandedChanged:presentationChanged()
    RowLayout {
        id:bar;objectName:"aiHistoryWorkspaceBar"
        anchors.left:parent.left;anchors.right:parent.right;anchors.top:parent.top
        height:workspace.active?42:0;visible:workspace.active;spacing:8
        LyraToolButton {
            objectName:workspace.chat?"openAiChatHistory":"openAiTaskHistory";theme:workspace.app.colors
            symbol:"sidebar";text:workspace.chat?qsTr("Conversation sidebar"):qsTr("Summary sidebar")
            selected:workspace.expanded
            onClicked:workspace.toggle()
        }
        Label {Layout.fillWidth:true;Layout.minimumWidth:0;text:workspace.documentTitle;textFormat:Text.PlainText;elide:Text.ElideMiddle;color:workspace.app.colors.textSecondary;font.pixelSize:12}
        LyraToolButton {objectName:"clearAiConversation";theme:workspace.app.colors;symbol:"new-conversation";text:qsTr("New conversation");visible:workspace.chat;enabled:workspace.canStartChat;onClicked:workspace.newChatRequested()}
    }
    Item {
        id:detailHost;objectName:"aiHistoryWorkspaceDetail"
        anchors.top:bar.bottom;anchors.bottom:parent.bottom;anchors.left:parent.left;anchors.right:parent.right
        anchors.leftMargin:workspace.canPin && workspace.expanded?workspace.columnWidth:0
        enabled:!(workspace.expanded && !workspace.canPin)
    }
    Rectangle {
        objectName:"aiHistoryScrim"
        anchors.left:parent.left;anchors.right:parent.right;anchors.top:bar.bottom;anchors.bottom:parent.bottom
        visible:workspace.expanded && !workspace.canPin;color:workspace.app.colors.historyScrim
        Accessible.ignored:true
        MouseArea {anchors.fill:parent;onClicked:workspace.picked()}
    }
    FocusScope {
        id:drawer;objectName:"aiHistoryDrawer"
        anchors.top:bar.bottom;anchors.bottom:parent.bottom
        x:workspace.expanded?0:-width;width:workspace.columnWidth
        visible:workspace.expanded || movement.running
        enabled:workspace.expanded
        Behavior on x {enabled:!workspace.app.reduceMotion;NumberAnimation{id:movement;duration:160;easing.type:Easing.InOutQuad}}
        Rectangle {anchors.fill:parent;color:workspace.app.colors.sidebarBg}
        ColumnLayout {
            anchors.fill:parent;anchors.margins:8;spacing:4
            Label {Layout.fillWidth:true;text:workspace.chat?qsTr("Conversations"):qsTr("Summaries");font.pixelSize:11;font.weight:Font.DemiBold;color:workspace.app.colors.textSecondary}
            LyraToolButton {
                objectName:"aiHistoryCurrentTask";theme:workspace.app.colors
                visible:!workspace.chat;Layout.fillWidth:true;display:AbstractButton.TextBesideIcon
                symbol:"document";text:qsTr("Current task");selected:workspace.currentTask
                onClicked:{workspace.currentTaskRequested();workspace.picked();}
            }
            Item {id:historyList;Layout.fillWidth:true;Layout.fillHeight:true}
        }
        Rectangle {anchors.top:parent.top;anchors.bottom:parent.bottom;anchors.right:parent.right;width:1;color:workspace.app.colors.separator}
    }
}
