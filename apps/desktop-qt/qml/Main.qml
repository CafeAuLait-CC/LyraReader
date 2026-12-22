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
    minimumWidth: splitOpen ? splitMinimumWidth : 640
    minimumHeight: splitOpen ? 600 : 440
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
    readonly property real splitDividerWidth: 1
    readonly property real splitMinimumPrimary: splitMode==="lyra" ? 720 : 360
    readonly property real splitMinimumWidth: Math.max(900,splitMinimumPrimary+splitDividerWidth+360)
    readonly property real secondaryWidth: Math.max(0,width-primaryWidth-splitDividerWidth)
    property real splitFraction: .5
    property real splitInitialFraction: .5
    property bool splitRestoreSidebar: false
    property bool splitLayoutChanging: false
    property int splitLayoutEpoch: 0
    property var splitColumnZooms: ({})
    readonly property bool sharedDocumentChrome: splitMode==="document" && !!secondaryPane
    readonly property alias sharedToolbarHost: sharedToolHost
    readonly property alias sharedTabHost: sharedTabs
    // The displayed order is also the order committed by Unsplit.
    readonly property var splitTabs: {
        if (!sharedDocumentChrome || !secondarySession) return [];
        const panes = splitSwapped ? [secondaryPane, primary] : [primary, secondaryPane];
        const front = [], background = [];
        for (const pane of panes) {
            if (!pane || !pane.session) return [];
            const active = pane.session.activeIndex;
            pane.session.tabs.forEach(function(tab, index) {
                (index === active ? front : background).push({
                    pane: pane, reader: tab.reader, title: tab.title, loading: tab.loading
                });
            });
        }
        return front.concat(background);
    }
    readonly property bool tabsLinked: sharedDocumentChrome && !!secondarySession
        && session.activeIndex >= 0 && secondarySession.activeIndex >= 0
    function cycleSplitTabs() {
        // The two visible tabs move to the front after each activation.
        // Traverse stable pane-local indices so every background tab is reachable.
        let pane = activePane;
        let index = pane.session.activeIndex + 1;
        if (index >= pane.session.tabs.length) {
            pane = pane === primary ? secondaryPane : primary;
            index = 0;
        }
        activatePane(pane);
        pane.selectReaderTab(index);
    }
    function boundPrimaryWidth(value) {
        const usable=Math.max(1,width-splitDividerWidth);
        if(usable<splitMinimumPrimary+360)return usable/2;
        return Math.max(splitMinimumPrimary,Math.min(usable-360,Math.round(value)));
    }
    function resizeSplitPrimary(value) {
        if(!splitOpen || width<splitMinimumWidth || !Number.isFinite(value))return;
        primaryWidth=boundPrimaryWidth(value);splitFraction=primaryWidth/(width-splitDividerWidth);
        splitColumnFit.restart();
    }
    function resetSplitRatio() {resizeSplitPrimary((width-splitDividerWidth)*splitInitialFraction);}
    function fitSplitColumns(restoring) {
        if(!splitOpen)return;
        for(const item of [{key:"primary",pane:primary},{key:"secondary",pane:secondaryPane}]) {
            const pane=item.pane;
            if(!pane || pane.focusReadingMode || !pane.currentReader.pageCount || pane.currentReader.loading || pane.positionRestoring)continue;
            const reader=pane.currentReader;
            let column=splitColumnZooms[item.key];
            if(!column || column.reader!==reader || column.generation!==reader.documentGeneration) {
                if(restoring)continue;
                column={reader:reader,generation:reader.documentGeneration,original:pane.zoomPercent,applied:pane.zoomPercent};
            }
            // A reader's explicit zoom takes ownership back from automatic fitting.
            if(Math.abs(column.applied-pane.zoomPercent)>.000001)continue;
            if(pane.fitSplitColumn(column.original,!!restoring)) {
                column.applied=pane.zoomPercent;splitColumnZooms[item.key]=column;
            }
        }
        if(restoring)splitColumnZooms=({});
    }
    function beginSplitLayout() {
        prepareChromeLayout();splitLayoutChanging=true;return ++splitLayoutEpoch;
    }
    function finishSplitLayout(epoch) {
        Qt.callLater(function() {
            if(epoch!==host.splitLayoutEpoch)return;
            host.splitLayoutChanging=false;
            primary.documentCanvas.viewportChanged();
            if(secondaryPane)secondaryPane.documentCanvas.viewportChanged();
            if(host.splitOpen)splitColumnFit.restart();
        });
    }
    Timer {id:splitColumnFit;interval:120;onTriggered:host.fitSplitColumns(false)}
    Connections {target:primary;function onCurrentReaderChanged(){splitColumnFit.restart();} function onPositionRestoringChanged(){splitColumnFit.restart();}}
    Connections {target:primary.currentReader;function onDocumentChanged(){splitColumnFit.restart();}}
    Connections {target:host.secondaryPane;function onCurrentReaderChanged(){splitColumnFit.restart();} function onPositionRestoringChanged(){splitColumnFit.restart();}}
    Connections {target:host.secondaryPane ? host.secondaryPane.currentReader : null;function onDocumentChanged(){splitColumnFit.restart();}}

    readonly property bool passwordBlocking: primary.passwordPromptVisible || (!!secondaryPane && secondaryPane.passwordPromptVisible)
    title: activePane.title
    color: colors.windowBg
    palette: activePane.palette
    readonly property bool hasFocusPane: primary.focusReadingMode || (!!secondaryPane && secondaryPane.focusReadingMode)
    // A single window command button stays outside both panes' tab hit regions.
    readonly property alias lyraMenuAnchor: lyraButton
    LyraToolButton {
        id: lyraButton
        objectName: "lyraMenuButton"
        parent: host.sharedDocumentChrome ? sharedHeader : host.contentItem
        x: 6; y: 6; z: 2
        width: 36; height: 32
        padding: 6
        visible: !host.hasFocusPane
        enabled: !host.passwordBlocking
        theme: host.colors
        symbol: "glasses"
        icon.width: 24
        icon.height: 12
        icon.color: host.colors.accent
        text: qsTr("Lyra menu")
        selected: host.activePane.appMenuOpen
        Accessible.description: selected ? qsTr("Expanded") : qsTr("Collapsed")
        onClicked: host.activePane.toggleApplicationMenu()
    }
    function prepareChromeLayout(trackWindowSize) {
        primary.documentCanvas.prepareFocusLayout(!trackWindowSize);
        if(secondaryPane)secondaryPane.documentCanvas.prepareFocusLayout(!trackWindowSize);
    }

    function activatePane(pane) {
        if(pane!==primary && pane!==secondaryPane)return;
        const second=pane===secondaryPane;
        if(second===activeSecondary)return;
        activeSecondary=second;
    }
    function inputOwner(item) {
        while(item) {
            if(typeof item.readerOwner!=="undefined" && (item.readerOwner===primary || item.readerOwner===secondaryPane))return item.readerOwner;
            if(item===primary)return primary;
            if(item===secondaryPane)return secondaryPane;
            item=item.parent;
        }
        return null;
    }
    onWidthChanged: {
        if(splitOpen && !splitIntent){primaryWidth=boundPrimaryWidth((width-splitDividerWidth)*splitFraction);splitColumnFit.restart();}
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
    function openSplit(mode) { return requestSplit(mode, null); }
    function requestSplit(mode, transfer) {
        if((mode!=="document" && mode!=="lyra") || !splitAllowed())return false;
        const plan=session.splitWindowPlan(mode);
        const intent={mode:mode,transfer:transfer,reader:primary.currentReader,generation:primary.currentReader.documentGeneration,
                      originalWidth:width,plan:plan};
        splitIntent=intent;
        if(!plan.ok){splitFitDialog.open();return false;}
        width=plan.totalWidth;
        // A Wayland compositor may reject a top-level resize. Inspect its actual
        // configure result once; never force floating or repeatedly resize it.
        splitConfigure.restart();return true;
    }
    function splitTransferChanged(tab) {
        return splitOpen || passwordBlocking || !tab.reader || primary.readerIndex(tab.reader) < 0
            || session.tabs.length < 2 || tab.reader.documentGeneration !== tab.generation
            || tab.reader.editRevision !== tab.revision;
    }
    function finishSplitOpen(within) {
        const intent=splitIntent;
        if(!intent || intent.reader!==primary.currentReader || intent.generation!==primary.currentReader.documentGeneration) {
            cancelSplitOpen(qsTr("The document changed before the split was ready. Try again."));return false;
        }
        const minimumPrimary=intent.mode==="lyra"?720:360;
        const minimumWindow=Math.max(900,minimumPrimary+splitDividerWidth+360);
        const usable=width-splitDividerWidth;
        const plannedFraction=intent.plan.ok ? intent.plan.primaryWidth/(intent.plan.totalWidth-splitDividerWidth) : intent.mode==="document"?.5:.65;
        const first=Math.max(minimumPrimary,Math.min(usable-360,Math.round(usable*plannedFraction)));
        if(width<minimumWindow){cancelSplitOpen(qsTr("This window is too narrow for two usable panes. Resize it and try again."));return false;}
        if (intent.transfer) {
            // Hold off on changing ownership until the user accepts the final geometry.
            const tab = intent.transfer;
            if (intent.mode !== "document" || splitTransferChanged(tab)) {
                cancelSplitOpen(qsTr("The tab or window changed. Nothing was moved."));
                return false;
            }
            const emptyPane = session.createPaneWorkspace();
            if (!emptyPane) {
                cancelSplitOpen(qsTr("The second reader could not be opened. Your document stays here."));
                return false;
            }
            intent.provisional = true;
            intent.phase = "moving";
            secondarySession = emptyPane;
            const failure = session.moveTabToNewPane(emptyPane, tab.reader, tab.generation, tab.revision);
            if (failure) { cancelSplitOpen(failure); return false; }
            intent.provisional = false;
        }
        const layout=beginSplitLayout();
        splitRestoreSidebar=primary.sidebarVisible;primary.sidebarVisible=false;
        splitColumnZooms=({});splitFraction=first/usable;splitInitialFraction=splitFraction;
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
            splitIntent=null;finishSplitLayout(layout);return true;
        }
        const sibling=secondarySession || session.createPaneWorkspace();
        if(!sibling){primary.sidebarVisible=splitRestoreSidebar;splitIntent=null;finishSplitLayout(layout);primary.operationStatus=qsTr("The second reader could not be opened. Your document stays here.");return false;}
        primary.prepareSplitLayout();
        if(within)primary.fitting=false;
        splitOriginalWidth=intent.originalWidth;splitRequestedWidth=width;splitWithinWindow=within;
        primaryWidth=first;splitMode=intent.mode;splitSwapped=false;activeSecondary=false;
        secondarySession=sibling;splitIntent=null;finishSplitLayout(layout);return true;
    }
    Timer {
        id: splitConfigure
        interval: 300
        onTriggered: {
            const intent=host.splitIntent;if(!intent)return;
            if(intent.plan.ok && Math.abs(host.width-intent.plan.totalWidth)<2)host.finishSplitOpen(false);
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
            text: qsTr("The screen or window manager cannot add space beside this document. Splitting here will fit oversized pages to their columns until you choose another zoom. You can also cancel and resize the window first.")
            wrapMode: Text.WordWrap;color:host.colors.textPrimary
        }
        onAccepted: {
            const intent = host.splitIntent;
            if (intent && intent.transfer) {
                // Transfer guards reject a visible modal dialog, including this one.
                Qt.callLater(function() { if (host.splitIntent === intent) host.finishSplitOpen(true); });
            } else host.finishSplitOpen(true);
        }
        onRejected: host.cancelSplitOpen("")
    }
    function swapSplitPanes() {if(splitMode==="document")splitSwapped=!splitSwapped;}
    function closeLyraSplit(drawerVisible) {
        if(splitMode!=="lyra")return;
        const layout=beginSplitLayout();fitSplitColumns(true);primary.prepareSplitLayout();primary.assistantRelocating=true;
        try {
            primary.assistantDetached=false;
            primary.aiPanelVisible=true;
            primary.assistantSurface.parent=primary.assistantHome;
            if(drawerVisible===undefined)drawerVisible=assistantRestoreVisible || primary.assistantNeedsVisibleUi;
            primary.aiPanelVisible=!!drawerVisible;
            activeSecondary=false;splitMode="";splitSwapped=false;
            if(!splitWithinWindow && Math.abs(width-splitRequestedWidth)<2)width=splitOriginalWidth;
        } finally {primary.assistantRelocating=false;}
        if(splitRestoreSidebar)primary.sidebarVisible=true;splitRestoreSidebar=false;finishSplitLayout(layout);
        primary.focusReadingView();
    }
    function unsplit() {
        if (splitMode === "lyra") { closeLyraSplit(); return; }
        if (!sharedDocumentChrome || !secondarySession || passwordBlocking) return;
        const reason = primary.splitUiBlockReason() || secondaryPane.splitUiBlockReason();
        if (reason) { activePane.operationStatus = reason; return; }
        const current = activePane.session.activeIndex >= 0 ? activePane :
                        primary.session.activeIndex >= 0 ? primary : secondaryPane;
        const focus = current.session.activeIndex >= 0 ? current.currentReader : session.activeReader;
        const order = splitTabs.map(t => t.reader);
        if (order.some(reader => reader.loading || reader.pendingCommands)) {
            activePane.operationStatus = qsTr("Finish the current operation before unsplitting. Both panes are still open.");
            return;
        }
        const layout = beginSplitLayout();
        fitSplitColumns(true);
        primary.saveReadingPosition();
        secondaryPane.saveReadingPosition();
        const failure = session.reunitePane(secondarySession, order, focus);
        if (failure) {
            finishSplitLayout(layout);
            activePane.operationStatus = failure;
            return;
        }
        finishDocumentSplit(layout);
    }
    // Closing a pane explicitly still reviews its dirty documents. Unsplit
    // never uses that close/discard flow.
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
        const layout=beginSplitLayout();fitSplitColumns(true);
        finishDocumentSplit(layout);
    }
    function finishDocumentSplit(layout) {
        secondaryPane.retireSurface();
        primary.prepareSplitLayout();secondarySession=null;activeSecondary=false;splitMode="";splitSwapped=false;pendingCloseKind="";
        // Do not undo a manual user resize or a compositor layout decision.
        if(!splitWithinWindow && Math.abs(width-splitRequestedWidth)<2)width=splitOriginalWidth;
        if(splitRestoreSidebar)primary.sidebarVisible=true;splitRestoreSidebar=false;finishSplitLayout(layout);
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
    header: Item {
        id: sharedHeader
        objectName:"sharedDocumentHeader"
        visible:host.sharedDocumentChrome && !host.hasFocusPane
        implicitHeight:visible?90:0
        height:implicitHeight
        Item {id:sharedTabs;width:parent.width;height:44}
        Item {id:sharedToolHost;y:44;width:parent.width;height:46}
    }
    ReaderPane {
        id: primary
        clip:true
        nativeWindow: host;session: host.session;splitHost: host
        width: host.splitIntent ? host.splitIntent.originalWidth : host.splitOpen ? host.primaryWidth : host.width
        height: parent.height
        x:host.splitSwapped ? host.secondaryWidth+host.splitDividerWidth : 0
        commandActive: host.activePane===primary
        windowInputBlocked: host.passwordBlocking
        TapHandler {acceptedButtons:Qt.AllButtons;onPressedChanged:if(pressed)host.activatePane(primary)}
    }
    Rectangle {
        id: seam
        objectName: "readerSplitDivider"
        visible:host.splitOpen
        x:host.splitSwapped ? host.secondaryWidth : host.primaryWidth
        width:host.splitDividerWidth;height:parent.height;color:host.colors.separator
    }
    MouseArea {
        id: splitResize
        objectName: "readerSplitResizeHandle"
        visible: host.splitOpen
        x:seam.x-5;width:11;height:parent.height
        z:80
        cursorShape:Qt.SplitHCursor
        property real pointerOffset:0
        Accessible.role:Accessible.Pane
        Accessible.name:qsTr("Resize split")
        Accessible.description:qsTr("Drag to resize the panes. Double-click or press Home to reset. Arrow keys adjust the divider.")
        activeFocusOnTab:true
        onPressed: function(event){pointerOffset=event.x-5;forceActiveFocus(Qt.MouseFocusReason);}
        onPositionChanged: function(event) {if(pressed){const left=mapToItem(host.contentItem,event.x,event.y).x-pointerOffset;host.resizeSplitPrimary(host.splitSwapped ? host.width-left-host.splitDividerWidth : left);}}
        onDoubleClicked:host.resetSplitRatio()
        Keys.onShortcutOverride: function(event) {if([Qt.Key_Left,Qt.Key_Right,Qt.Key_Home].indexOf(event.key)>=0)event.accepted=true;}
        Keys.onLeftPressed:host.resizeSplitPrimary(host.primaryWidth+(host.splitSwapped?16:-16))
        Keys.onRightPressed:host.resizeSplitPrimary(host.primaryWidth+(host.splitSwapped?-16:16))
        Keys.onPressed: function(event) {if(event.key===Qt.Key_Home){host.resetSplitRatio();event.accepted=true;}else event.accepted=false;}
    }
    LyraToolButton {
        parent:lyraControlHost
        anchors.right:parent.right;anchors.verticalCenter:parent.verticalCenter
        objectName:"closeReaderSplit"
        theme:host.colors;symbol:"close";text:qsTr("Close split")
        width:30;height:30;padding:7
        visible:host.splitMode==="lyra"
        onClicked:host.closeLyraSplit()
    }

    Pane {
        id: lyraHost
        objectName:"lyraSplitHost"
        visible:host.splitMode==="lyra"
        x:host.primaryWidth+host.splitDividerWidth;width:host.secondaryWidth;height:parent.height
        padding:0
        background:Rectangle {color:primary.colors.panelBg}
        RowLayout {
            id: lyraWorkspaces
            objectName:"lyraSplitWorkspaces"
            anchors.top:parent.top;anchors.left:parent.left;anchors.right:lyraControlHost.left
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
                        : primary.aiPanelMode==="assistant" && ((primary.currentReader.aiState.input || {}).view || "summary")===modelData.value
                    onClicked: if(modelData.value==="notes")primary.openReadingNotes();else primary.openAiWorkspace(modelData.value)
                }
            }
        }
        Item {id:lyraControlHost;anchors.right:parent.right;anchors.top:parent.top;width:32;height:40}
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
        x:host.splitSwapped ? 0 : host.primaryWidth+host.splitDividerWidth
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
