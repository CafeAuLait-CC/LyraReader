import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window
import QtQuick.Dialogs
import LyraReader 1.0

ApplicationWindow {
    id: host
    objectName: "readerWindow"
    visible: true
    width: 1200; height: 820
    minimumWidth: splitMode==="document" ? 662 : splitMode==="lyra" ? 702 : 640
    minimumHeight: 440
    readonly property var session: typeof workspace !== "undefined" ? workspace : null
    readonly property alias readerPane: primary
    readonly property var secondaryPane: secondaryLoader.item
    readonly property var activePane: activeSecondary && secondaryPane ? secondaryPane : primary
    readonly property var activeSession: activePane.session
    readonly property var colors: activePane.colors
    property alias requestedPage: primary.requestedPage
    property alias requestedY: primary.requestedY
    property alias closeApproved: primary.closeApproved
    property var secondarySession: null
    property bool activeSecondary: false
    property string splitMode: ""
    property bool splitSwapped: false
    property real primaryWidth: width
    property real splitOriginalWidth: 0
    property real splitRequestedWidth: 0
    property bool splitWithinWindow: false
    property bool assistantRestoreVisible: false
    property var splitIntent: null
    property var splitPickerOwner: null
    property string pendingCloseKind: ""
    readonly property bool splitOpen: splitMode.length>0
    readonly property real secondaryWidth: Math.max(0,width-primaryWidth-22)
    readonly property bool passwordBlocking: primary.passwordPromptVisible || (!!secondaryPane && secondaryPane.passwordPromptVisible)
    title: activePane.title
    color: colors.windowBg
    palette: activePane.palette
    readonly property bool hasFocusPane: primary.focusReadingMode || (!!secondaryPane && secondaryPane.focusReadingMode)
    menuBar: hasFocusPane ? null : activePane.mainMenuBar
    function prepareChromeLayout() {
        primary.documentCanvas.prepareFocusLayout(true);
        if(secondaryPane)secondaryPane.documentCanvas.prepareFocusLayout(true);
    }

    function activatePane(pane) {
        if(pane!==primary && pane!==secondaryPane)return;
        const second=pane===secondaryPane;
        if(second===activeSecondary)return;
        // Reparenting the active menu bar may transiently change content height.
        // Treat that as chrome relocation, preserving both panes' zoom and anchor.
        const canvases=[primary.documentCanvas];
        if(secondaryPane)canvases.push(secondaryPane.documentCanvas);
        for(const canvas of canvases)canvas.prepareFocusLayout(true);
        activeSecondary=second;
        // Settle even when this platform keeps the menu height unchanged, so the
        // relocation guard cannot mask a later real window resize.
        for(const canvas of canvases)canvas.viewportChanged();
    }
    function inputOwner(item) {
        while(item) {
            if(item===primary)return primary;
            if(item===secondaryPane)return secondaryPane;
            item=item.parent;
        }
        return null;
    }
    onWidthChanged: {
        if(splitOpen && !splitIntent)primaryWidth=Math.max(320,Math.min(primaryWidth,width-22-(splitMode==="document"?320:360)));
    }
    onActiveFocusItemChanged: {
        const owner=inputOwner(activeFocusItem);
        if(owner)activatePane(owner);
    }
    function splitAllowed() {
        if(!session || !primary.currentReader.pageCount || splitOpen || splitIntent || passwordBlocking)return false;
        const reason=activePane.splitUiBlockReason();
        if(reason.length){activePane.operationStatus=reason;return false;}
        return true;
    }
    function chooseSplitDocument() {
        if(!splitAllowed())return;
        splitPickerOwner={reader:primary.currentReader,generation:primary.currentReader.documentGeneration};
        const url=String(primary.currentReader.fileUrl);
        splitDocumentPicker.currentFolder=url.slice(0,url.lastIndexOf("/")+1);
        splitDocumentPicker.open();
    }
    function beginSplitDocument(url) {
        if(!splitAllowed())return false;
        const intent={mode:"document",phase:"opening",reader:primary.currentReader,
                      generation:primary.currentReader.documentGeneration,originalWidth:width,
                      plan:session.splitWindowPlan("document"),provisional:true};
        splitIntent=intent;
        const child=session.createPaneWorkspace();
        if(!child){splitIntent=null;primary.operationStatus=qsTr("The second reader could not be opened. Your document stays here.");return false;}
        secondarySession=child;
        child.openFile(url);splitOpeningCheck.restart();return true;
    }
    function cancelSplitOpen(message) {
        splitConfigure.stop();splitOpeningCheck.stop();
        const intent=splitIntent;
        if(intent && intent.provisional && secondarySession) {
            if(!session.releasePaneWorkspace(secondarySession)) {
                intent.phase="cancelling";
                primary.operationStatus=qsTr("The uncommitted second pane still has pending work. Close this window to review it safely.");
                return;
            }
            if(secondaryPane)secondaryPane.retireSurface();
            secondarySession=null;
        }
        if(intent && intent.plan.ok && Math.abs(width-intent.plan.totalWidth)<2)width=intent.originalWidth;
        splitIntent=null;
        if(message)primary.operationStatus=message;
    }
    function checkPendingSplitDocument() {
        const intent=splitIntent;
        if(!intent || !intent.provisional || splitOpen || !secondarySession)return;
        if(intent.phase==="cancelling"){cancelSplitOpen("");return;}
        if(intent.phase!=="opening")return;
        if(intent.reader!==primary.currentReader || intent.generation!==primary.currentReader.documentGeneration) {
            cancelSplitOpen(qsTr("The original document changed while the second PDF was opening. Try again."));return;
        }
        const reader=secondarySession.activeReader;
        if(!reader || reader.loading || reader.pendingCommands || reader.passwordRequired)return;
        if(reader.pageCount<=0){cancelSplitOpen(reader.error || qsTr("Opening the second PDF was cancelled."));return;}
        intent.phase="geometry";
        if(!intent.plan.ok)splitFitDialog.open();
        else {width=intent.plan.totalWidth;splitConfigure.restart();}
    }
    Timer {id:splitOpeningCheck;interval:0;onTriggered:host.checkPendingSplitDocument()}
    Connections {target:host.secondarySession;function onActiveReaderChanged(){splitOpeningCheck.restart();}}
    Connections {
        target:host.secondarySession ? host.secondarySession.activeReader : null
        function onDocumentChanged(){splitOpeningCheck.restart();}
        function onLoadingChanged(){splitOpeningCheck.restart();}
        function onCommandsChanged(){splitOpeningCheck.restart();}
    }
    FileDialog {
        id:splitDocumentPicker
        objectName:"splitDocumentPicker"
        title:qsTr("Open a PDF for the second pane")
        fileMode:FileDialog.OpenFile
        nameFilters:[qsTr("PDF documents (*.pdf)")]
        onVisibleChanged: splitFileNavigation.track(visible ? splitDocumentPicker : null,host)
        onAccepted: {
            const owner=host.splitPickerOwner;host.splitPickerOwner=null;
            if(!owner || owner.reader!==primary.currentReader || owner.generation!==primary.currentReader.documentGeneration) {
                primary.operationStatus=qsTr("The original document changed while choosing a file. Nothing was split.");return;
            }
            host.beginSplitDocument(selectedFile);
        }
        onRejected:host.splitPickerOwner=null
    }
    FileDialogNavigation {id:splitFileNavigation}
    function openSplit(mode) {
        if((mode!=="document" && mode!=="lyra") || !splitAllowed())return false;
        const plan=session.splitWindowPlan(mode);
        const intent={mode:mode,reader:primary.currentReader,generation:primary.currentReader.documentGeneration,
                      originalWidth:width,plan:plan};
        splitIntent=intent;
        if(!plan.ok){splitFitDialog.open();return false;}
        width=plan.totalWidth;
        // A Wayland compositor may reject a top-level resize. Inspect its actual
        // configure result once; never force floating or repeatedly resize it.
        splitConfigure.restart();return true;
    }
    function finishSplitOpen(within) {
        const intent=splitIntent;
        if(!intent || intent.reader!==primary.currentReader || intent.generation!==primary.currentReader.documentGeneration) {
            cancelSplitOpen(qsTr("The document changed before the split was ready. Try again."));return false;
        }
        const minimum=intent.mode==="document" ? 320 : 360;
        const first=within ? (intent.mode==="document" ? (width-22)/2 : width-22-Math.min(480,Math.max(minimum,(width-22)*.4))) : intent.originalWidth;
        if(first<320 || width-first-22<minimum){cancelSplitOpen(qsTr("This window is too narrow for two usable panes. Resize it and try again."));return false;}
        if(intent.mode==="lyra") {
            primary.prepareSplitLayout();
            if(within)primary.fitting=false;
            assistantRestoreVisible=primary.aiPanelVisible;
            primary.assistantRelocating=true;
            try {
                primary.showAiPanelMode(true,primary.aiPanelMode);
                splitOriginalWidth=intent.originalWidth;splitRequestedWidth=width;splitWithinWindow=within;
                primaryWidth=first;splitMode="lyra";splitSwapped=false;activeSecondary=false;
                primary.assistantSurface.parent=lyraBody;
                primary.assistantDetached=true;
            } finally {primary.assistantRelocating=false;}
            splitIntent=null;return true;
        }
        const sibling=secondarySession || session.createPaneWorkspace();
        if(!sibling){splitIntent=null;primary.operationStatus=qsTr("The second reader could not be opened. Your document stays here.");return false;}
        primary.prepareSplitLayout();
        if(within)primary.fitting=false;
        splitOriginalWidth=intent.originalWidth;splitRequestedWidth=width;splitWithinWindow=within;
        primaryWidth=first;splitMode=intent.mode;splitSwapped=false;activeSecondary=false;
        secondarySession=sibling;splitIntent=null;return true;
    }
    Timer {
        id: splitConfigure
        interval: 300
        onTriggered: {
            const intent=host.splitIntent;if(!intent)return;
            if(host.width>=intent.originalWidth+22+(intent.mode==="document" ? 320 : 360))host.finishSplitOpen(false);
            else splitFitDialog.open();
        }
    }
    Dialog {
        id: splitFitDialog
        objectName: "splitCurrentWindowDialog"
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: Math.min(480,host.width-32)
        title: qsTr("Split within this window?")
        standardButtons: Dialog.Ok | Dialog.Cancel
        // Keep intrinsic chrome stable while the hidden popup is reparented or resized.
        implicitHeight: topPadding + bottomPadding + splitDescription.implicitHeight
            + (header ? header.implicitHeight + spacing : 0)
            + (footer ? footer.implicitHeight + spacing : 0)
        Label {
            id: splitDescription
            objectName: "splitFitDescription"
            width: splitFitDialog.availableWidth
            textFormat: Text.PlainText
            text: qsTr("The screen or window manager cannot add space beside this document. Splitting here will narrow its pane and keep the current zoom. You can also cancel and resize the window first.")
            wrapMode: Text.WordWrap;color:host.colors.textPrimary
        }
        onAccepted: host.finishSplitOpen(true)
        onRejected: host.cancelSplitOpen("")
    }
    function swapSplitPanes() {if(splitMode==="document")splitSwapped=!splitSwapped;}
    function closeLyraSplit(drawerVisible) {
        if(splitMode!=="lyra")return;
        primary.prepareSplitLayout();primary.assistantRelocating=true;
        try {
            primary.assistantDetached=false;
            primary.aiPanelVisible=true;
            primary.assistantSurface.parent=primary.assistantHome;
            if(drawerVisible===undefined)drawerVisible=assistantRestoreVisible || primary.assistantNeedsVisibleUi;
            primary.aiPanelVisible=!!drawerVisible;
            activeSecondary=false;splitMode="";splitSwapped=false;
            if(!splitWithinWindow && Math.abs(width-splitRequestedWidth)<2)width=splitOriginalWidth;
        } finally {primary.assistantRelocating=false;}
        primary.focusReadingView();
    }
    function closeSplit() {
        if(splitMode==="lyra"){closeLyraSplit();return;}
        if(splitMode!=="document" || !secondaryPane)return;
        pendingCloseKind="split";
        attemptSecondaryClose();
    }
    function attemptSecondaryClose() {
        if(!secondaryPane)return;
        const event={accepted:true};secondaryPane.prepareClose(event);
        if(!event.accepted)return;
        const closing=secondarySession;
        if(!session.releasePaneWorkspace(closing)) {
            secondaryPane.operationStatus=qsTr("The second pane still has pending changes. Finish or cancel them before closing.");return;
        }
        secondaryPane.retireSurface();
        primary.prepareSplitLayout();secondarySession=null;activeSecondary=false;splitMode="";splitSwapped=false;pendingCloseKind="";
        // Do not undo a manual user resize or a compositor layout decision.
        if(!splitWithinWindow && Math.abs(width-splitRequestedWidth)<2)width=splitOriginalWidth;
        primary.focusReadingView();
    }
    function requestPaneClose(pane) {
        if(pane===secondaryPane && splitMode==="document" && pendingCloseKind!=="window") {
            pendingCloseKind="split";attemptSecondaryClose();
        } else host.close();
    }
    onClosing: function(event) {
        if(primary.closeApproved && (!secondaryPane || secondaryPane.closeApproved))return;
        pendingCloseKind="window";
        if(secondaryPane){secondaryPane.prepareClose(event);if(!event.accepted)return;}
        primary.prepareClose(event);
    }
    ReaderPane {
        id: primary
        clip:true
        nativeWindow: host;session: host.session;splitHost: host
        width: host.splitIntent ? host.splitIntent.originalWidth : host.splitOpen ? host.primaryWidth : host.width
        height: parent.height
        x:host.splitSwapped ? host.secondaryWidth+22 : 0
        commandActive: host.activePane===primary
        windowInputBlocked: host.passwordBlocking
        TapHandler {acceptedButtons:Qt.AllButtons;onPressedChanged:if(pressed)host.activatePane(primary)}
    }
    Rectangle {
        id: seam
        objectName: "readerSplitDivider"
        visible:host.splitOpen
        x:host.splitSwapped ? host.secondaryWidth : host.primaryWidth
        width:22;height:parent.height;color:host.colors.sidebarBg
        Rectangle{width:1;height:parent.height;color:host.colors.separator}
        Rectangle{x:parent.width-1;width:1;height:parent.height;color:host.colors.separator}
        Column {
            y:8;width:parent.width;spacing:4
            LyraToolButton {
                objectName:"swapSplitPanes"
                theme:host.colors;symbol:"swap-panes";text:qsTr("Swap split panes")
                width:22;height:24;padding:3;icon.width:14;icon.height:14
                visible:host.splitMode==="document" || (!!host.splitIntent && host.splitIntent.phase==="opening")
                Accessible.name:qsTr("Swap split panes")
                ToolTip.text:qsTr("Swap the two reading panes");ToolTip.visible:hovered
                onClicked:host.swapSplitPanes()
            }
            LyraToolButton {
                objectName:"closeReaderSplit"
                theme:host.colors;symbol:"close";text:qsTr("Close split")
                width:22;height:24;padding:3;icon.width:14;icon.height:14
                Accessible.name:qsTr("Close split")
                ToolTip.text:qsTr("Close the split and return to one document");ToolTip.visible:hovered
                onClicked:host.closeSplit()
            }
        }
    }
    Pane {
        id: lyraHost
        objectName:"lyraSplitHost"
        visible:host.splitMode==="lyra"
        x:host.primaryWidth+22;width:host.secondaryWidth;height:parent.height
        padding:0
        background:Rectangle {color:primary.colors.panelBg}
        RowLayout {
            id: lyraWorkspaces
            objectName:"lyraSplitWorkspaces"
            anchors.top:parent.top;anchors.left:parent.left;anchors.right:parent.right
            height:40;spacing:2
            Repeater {
                model:[{value:"summary",icon:"summary",label:qsTr("Summary")},
                       {value:"translation",icon:"translation",label:qsTr("Translate")},
                       {value:"chat",icon:"chat",label:qsTr("Chat")},
                       {value:"notes",icon:"note",label:qsTr("Reading notes")}]
                LyraToolButton {
                    required property var modelData
                    objectName:"lyraSplitWorkspace"+modelData.value
                    theme:primary.colors
                    symbol:modelData.icon;text:modelData.label
                    display:lyraHost.width>=560 ? AbstractButton.TextBesideIcon : AbstractButton.IconOnly
                    Layout.fillWidth:true;Layout.minimumWidth:32
                    selected:modelData.value==="notes" ? primary.aiPanelMode==="notes"
                        : primary.aiPanelMode==="assistant" && primary.currentReader.aiState.input.view===modelData.value
                    onClicked: if(modelData.value==="notes")primary.openReadingNotes();else primary.openAiWorkspace(modelData.value)
                }
            }
        }
        Item {
            id: lyraBody
            objectName:"lyraSplitBody"
            anchors.top:lyraWorkspaces.bottom;anchors.bottom:parent.bottom;anchors.left:parent.left;anchors.right:parent.right
        }
    }
    Loader {
        id: secondaryLoader
        objectName: "secondaryReaderLoader"
        active:!!host.secondarySession
        visible:host.splitMode==="document" || (!!host.splitIntent && host.splitIntent.phase==="opening")
        width:host.splitMode==="document" ? host.secondaryWidth : 0;height:parent.height
        x:host.splitSwapped ? 0 : host.primaryWidth+22
        onLoaded: if(item)item.session=host.secondarySession
        sourceComponent: ReaderPane {
            id: second
            clip:true
            objectName:"secondaryReaderPane"
            nativeWindow:host;session:host.secondarySession;splitHost:host
            commandActive:host.activePane===second
            windowInputBlocked:host.passwordBlocking
            compactPane:true
            sidebarVisible:false
            TapHandler {acceptedButtons:Qt.AllButtons;onPressedChanged:if(pressed)host.activatePane(second)}
        }
    }
}
