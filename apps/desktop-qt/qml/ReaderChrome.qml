import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: chrome
    objectName: "readerChrome"
    required property var app
    readonly property bool menuOpen: tabMenu.visible || viewMenu.visible || zoomMenu.visible || moreMenu.visible
    readonly property bool ownsStrip: !sharedDocument || app === app.splitHost.readerPane
    readonly property bool linkOpen: linkMenu.visible
    function isTransferPanel(panel) {
        return (tabMenu.visible && panel === tabMenu.contentItem.parent)
            || (moveWindowMenu.visible && panel === moveWindowMenu.contentItem.parent);
    }
    function showTabMenu(reader, item, position) {
        if (sharedDocument) app.splitHost.activatePane(app);
        const p = item.mapToItem(tabMenu.parent, position.x, position.y);
        tabMenu.owner = reader;
        tabMenu.generation = reader.documentGeneration;
        tabMenu.moveToPane = !!app.session && app.session.tabs.length > 1;
        tabMenu.popup(p.x,p.y);
    }
    readonly property bool tabDragActive: !!tabStrip.tabDrag
    readonly property string nativeTabMime: "application/x-lyrareader-tab"
    property string nativeTabToken: ""
    component ZoomCommand: LyraMenuItem {
        id: command
        required property string shortcutHint
        rightPadding: hint.implicitWidth + 30
        Accessible.description: shortcutHint
        Label {
            id: hint
            anchors.right: parent.right
            anchors.rightMargin: 9
            anchors.verticalCenter: parent.verticalCenter
            text: command.shortcutHint
            font.pixelSize: 12
            color: !command.theme || command.highlighted ? command.foreground : command.theme.textSecondary
            Accessible.ignored: true
        }
    }
    // Right-click never changes the active tab. Resolve the target again
    // after the popup closes and respect any edit that defers tab selection.
    component TabCommand: LyraMenuItem {
        property var command: null
        property string exportKind: ""
        text: command ? command.text : ""
        shortcutLabel: command === chrome.app.tabSaveAction ? "Ctrl+S"
            : command === chrome.app.tabCopyAction ? "Ctrl+Shift+S"
            : exportKind === "annotations" ? "Ctrl+E" : ""
        enabled: tabMenu.current && (tabMenu.owner !== chrome.app.currentReader ||
            (command ? command.enabled : !chrome.app.exportActionReason(exportKind).length))
        onTriggered: {
            const owner = tabMenu.owner;
            const generation = tabMenu.generation;
            Qt.callLater(function() {
                const app = chrome.app;
                const index = owner ? app.readerIndex(owner) : -1;
                if (!app.commandActive || index < 0 || owner.documentGeneration !== generation) return;
                if (owner !== app.currentReader) app.selectReaderTab(index);
                if (owner !== app.currentReader || owner.documentGeneration !== generation) return;
                if (command) {
                    if (command.enabled) command.trigger();
                } else {
                    app.performExportAction(exportKind);
                }
            });
        }
    }
    LyraMenu {
        id: tabMenu
        objectName: "tabContextMenu"
        onAboutToShow: {
            const source = ownerWindow ? ownerWindow.activeFocusItem : null;
            focusReturnItem = source && source.tabReader === owner ? source : null;
        }
        parent: Overlay.overlay
        property var owner: null
        property var generation: null
        property bool moveToPane: false
        readonly property bool current: index >= 0 && owner && owner.documentGeneration === generation && owner.pageCount > 0
        readonly property int index: owner ? app.readerIndex(owner) : -1
        onIndexChanged: if (visible && index < 0) close()
        TabCommand {
            objectName: "tabDocumentInformation"
            command: chrome.app.tabInfoAction
            icon.source: "qrc:/icons/info.svg"
        }
        LyraMenuItem {
            objectName: "tabFileLocation"
            icon.source: "qrc:/icons/folder.svg"
            text: qsTr("Show in File Manager")
            enabled: tabMenu.index>=0 && !!tabMenu.owner && String(tabMenu.owner.fileUrl).length>0
            onTriggered: app.session.showInFileManager(tabMenu.owner.fileUrl)
        }
        LyraMenuSeparator {}
        LyraMenuItem {
            objectName: "tabSplitCommand"
            text: tabMenu.moveToPane ? qsTr("Move to New Split View") : qsTr("Split View…")
            shortcutLabel: tabMenu.moveToPane ? "" : "Ctrl+\\"
            visible: !!app.splitHost && !app.splitHost.splitOpen
            height: visible ? implicitHeight : 0
            enabled: visible && tabMenu.current && app.tabSplitAction.enabled
                && tabMenu.moveToPane === (app.session.tabs.length > 1)
            icon.source: "qrc:/icons/split-view.svg"
            onTriggered: {
                const tab = {reader:tabMenu.owner, generation:tabMenu.generation, revision:tabMenu.owner.editRevision};
                const moving = tabMenu.moveToPane;
                Qt.callLater(function() {
                    if (!app.commandActive || !tab.reader || app.readerIndex(tab.reader) < 0
                            || tab.reader.documentGeneration !== tab.generation || !app.tabSplitAction.enabled
                            || moving !== (app.session.tabs.length > 1)) return;
                    if (moving) app.splitHost.requestSplit("document", tab);
                    else if (app.currentReader === tab.reader) app.tabSplitAction.trigger();
                });
            }
        }
        LyraMenu {
            title: qsTr("More")
            icon.source: "qrc:/icons/more.svg"
            icon.width: 14; icon.height: 14
            enabled: tabMenu.current
            id: tabMore
            objectName: "tabMoreMenu"
            readonly property bool showForms: visible && (tabMenu.owner !== chrome.app.currentReader || chrome.app.formPayload().length > 0)
            TabCommand { command: chrome.app.tabSaveAction; icon.source: "qrc:/icons/arrow-down.svg" }
            TabCommand { command: chrome.app.tabCopyAction; icon.source: "qrc:/icons/copy.svg" }
            TabCommand { text: qsTr("Save as Flattened…"); exportKind: "flattened"; icon.source: "qrc:/icons/pages.svg" }
            TabCommand { command: chrome.app.tabReduceAction; icon.source: "qrc:/icons/actual-size.svg" }
            LyraMenuSeparator {}
            TabCommand { text: qsTr("Export Annotations…"); exportKind: "annotations"; icon.source: "qrc:/icons/export.svg" }
            LyraMenuSeparator { visible: tabMore.showForms; height: visible ? implicitHeight : 0 }
            TabCommand {
                text: qsTr("Save Filled Form Copy…")
                exportKind: "filledForm"
                icon.source: "qrc:/icons/form.svg"
                visible: tabMore.showForms
                height: visible ? implicitHeight : 0
            }
            TabCommand {
                text: qsTr("Write Form Values to Original…")
                exportKind: "formValues"
                icon.source: "qrc:/icons/pen.svg"
                visible: tabMore.showForms
                height: visible ? implicitHeight : 0
            }
        }
        TabCommand {
            objectName: "reviewExternalChange"
            command: chrome.app.reviewExternalAction
            icon.source: "qrc:/icons/history.svg"
            visible: tabMenu.current && tabMenu.owner.externalChangePending
            height: visible ? implicitHeight : 0
        }
        LyraMenuSeparator {}
        TabCommand { command: chrome.app.tabDetachAction; icon.source: "qrc:/icons/window.svg" }
        LyraMenu {
            id: moveWindowMenu
            objectName: "moveTabToWindowMenu"
            title: qsTr("Move Tab to Window")
            icon.source: "qrc:/icons/window.svg"
            icon.width: 14; icon.height: 14
            enabled: tabMenu.current && !app.session.tabTransferInProgress
            width: Math.min(420,Math.max(220,app.width-32))
            property var destinations: []
            onAboutToShow: destinations = app.session.tabTransferTargets()
            Instantiator {
                model: moveWindowMenu.destinations
                delegate: LyraMenuItem {
                    id: destinationItem
                    required property var modelData
                    objectName: "moveTabDestination"
                    text: modelData.title
                    readonly property string destinationDescription: text+"\n"+modelData.detail
                    Accessible.description: destinationDescription
                    contentItem: Text {text:destinationItem.text;textFormat:Text.PlainText;font:destinationItem.font;color:destinationItem.highlighted ? destinationItem.palette.highlightedText : destinationItem.palette.windowText;elide:Text.ElideMiddle;verticalAlignment:Text.AlignVCenter}
                    ToolTip.text: destinationDescription
                    ToolTip.visible: hovered
                    onTriggered: {
                        const reader = tabMenu.owner;
                        const generation = tabMenu.generation;
                        if (!tabMenu.current) return;
                        if (reader !== app.currentReader) app.selectReaderTab(tabMenu.index);
                        app.session.moveActiveTabToWindow(modelData.windowId, reader, generation);
                    }
                }
                onObjectAdded: function(index,object) {moveWindowMenu.insertItem(index,object);}
                onObjectRemoved: function(index,object) {moveWindowMenu.removeItem(object);}
            }
            LyraMenuItem {text:qsTr("No other reader windows");enabled:false;visible:moveWindowMenu.destinations.length===0;height:visible ? implicitHeight : 0}
        }
        LyraMenuSeparator {}
        LyraMenuItem {
            text: qsTr("Close Tab")
            icon.source: "qrc:/icons/close.svg"
            enabled: tabMenu.index>=0
            onTriggered: if (tabMenu.index>=0) app.requestCloseTab(tabMenu.index)
        }
        LyraMenuItem {
            objectName: "closeOtherTabsAction"
            icon.source: "qrc:/icons/pages.svg"
            text: qsTr("Close Other Tabs")
            enabled: tabMenu.index>=0 && app.session.tabs.length>1
            onTriggered: app.closeOtherTabs(tabMenu.owner)
        }
    }
    spacing: 0
    property int tabDragCancelEpoch:0
    readonly property bool sharedDocument: !!app.splitHost && app.splitHost.sharedDocumentChrome
    readonly property real presentationWidth: sharedDocument ? app.splitHost.width : app.width
    implicitHeight: app.focusReadingMode || sharedDocument ? 0 : 90
    visible: !app.focusReadingMode && !sharedDocument
    function startNativeTabDrag(reader) {
        nativeTabToken = app.session.prepareNativeTabDrag(reader);
        if (nativeTabToken.length)
            nativeDragSource.Drag.active = true;
    }
    function acceptsTabDrop(event, newWindow) {
        return !!app.session && app.session.nativeTabDragInProgress() && (event.supportedActions & Qt.MoveAction) !== 0 &&
            app.session.acceptsNativeTabDrag(event.getDataAsString(nativeTabMime), newWindow);
    }
    function tabDropped(event, before, newWindow) {
        if (acceptsTabDrop(event, newWindow) &&
            app.session.queueNativeTabDrop(event.getDataAsString(nativeTabMime), before, newWindow))
            event.accept(Qt.MoveAction);
        else
            event.accepted = false;
    }
    Item {
        id: nativeDragSource
        parent: chrome
        visible: false
        Drag.dragType: Drag.Automatic
        Drag.supportedActions: Qt.MoveAction
        Drag.mimeData: ({ [chrome.nativeTabMime]: chrome.nativeTabToken })
        Drag.onDragFinished: function(action) {
            const token = chrome.nativeTabToken;
            chrome.nativeTabToken = "";
            if (app.session)
                app.session.finishNativeTabDrag(token, action === Qt.MoveAction);
        }
    }
    Rectangle {
        parent: primaryTools
        visible: chrome.nativeTabToken.length > 0
        z: 20
        anchors.horizontalCenter: parent.horizontalCenter
        y: 2
        width: Math.min(parent.width, detachLabel.implicitWidth + 32)
        height: 42
        radius: 7
        color: detachDrop.containsDrag ? app.colors.selectedBg : app.colors.raisedBg
        border.color: app.colors.accent
        Accessible.ignored: true
        Label {
            id: detachLabel
            anchors.centerIn: parent
            color: detachDrop.containsDrag ? app.colors.selectedFg : app.colors.textPrimary
            text: qsTr("Drop to open in a new window")
        }
        DropArea {
            id: detachDrop
            objectName: "tabDetachDropArea"
            anchors.fill: parent
            keys: [chrome.nativeTabMime]
            onEntered: function(drag) { drag.accepted = chrome.acceptsTabDrop(drag, true); }
            onDropped: function(drop) { chrome.tabDropped(drop, null, true); }
        }
    }
    // Stable layout slots keep the original order when their live controls return.
    Item {id:normalTabs;Layout.fillWidth:true;Layout.preferredHeight:44}
    Item {id:normalToolbar;Layout.fillWidth:true;Layout.preferredHeight:46}
    Rectangle {
        anchors.fill:parent
        id:tabRow
        objectName: "readerTabRow"
        readonly property var readerOwner: chrome.sharedDocument ? null : app
        readonly property var colors: app.colors
        parent:chrome.sharedDocument && chrome.ownsStrip ? app.splitHost.sharedTabHost : normalTabs
        visible: chrome.ownsStrip && !app.focusReadingMode
        color: app.colors.tabbarBg
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 46
            anchors.rightMargin: 8
            spacing: 4
            ListView {
                id: tabStrip
                objectName:"tabStrip"
                footer: Item {
                    width: 36
                    height: tabStrip.height
                    LyraToolButton {
                        objectName: "openPdfTabButton"
                        x: 4
                        anchors.verticalCenter: parent.verticalCenter
                        symbol: "plus"
                        text: qsTr("New Tab")
                        onActiveFocusChanged: if (activeFocus) tabStrip.positionViewAtEnd()
                        onClicked: (chrome.sharedDocument ? app.splitHost.activePane : app).showHome(false)
                    }
                }
                property var tabDrag:null
                readonly property real tabWidth: Math.max(120, Math.min(230, (width - 30) / Math.max(1, count) - 4))
                function dropGap(x) {
                    const offset = x + contentX - originX;
                    return Math.max(0, Math.min(count, Math.floor((offset + tabWidth / 2) / (tabWidth + spacing))));
                }
                function sameOrder() {
                    return tabDrag && tabDrag.readers.length===model.length &&
                        tabDrag.readers.every((reader,index) => reader===model[index].reader);
                }
                onModelChanged: { tabDrag=null; chrome.tabDragCancelEpoch++; }
                function reorder(owner, from, gap) {
                    if (gap === from || gap === from + 1 || from < 0 || from >= model.length) return;
                    if (chrome.sharedDocument && app.splitHost.tabsLinked && from < 2 && gap <= 2) {
                        app.splitHost.swapSplitPanes();
                        return;
                    }
                    // A visual gap can be adjacent to a tab belonging to the
                    // other pane. Only pass a local insertion anchor to the owner.
                    const next = model.slice(gap).find(t => !t.pane || t.pane === owner);
                    owner.reorderReaderTab(model[from].reader, next ? next.reader : null);
                }
                function updateDrag(x,y) {
                    if(!tabDrag)return;
                    const d=tabDrag,dx=x+contentX-d.pressX,pitch=d.width+spacing;
                    d.x=x;d.y=y;d.dx=dx;d.inside=y>=0 && y<=height && x>=0 && x<=width;
                    d.gap=d.sourceIndex;
                    if(d.inside && Math.abs(dx)>=d.width/2) {
                        const steps=1+Math.floor((Math.abs(dx)-d.width/2)/pitch);
                        const target=Math.max(0,Math.min(d.readers.length-1,d.sourceIndex+(dx<0 ? -steps : steps)));
                        d.gap=target>d.sourceIndex ? target+1 : target;
                    }
                    tabDrag=Object.assign({},d);
                }
                onWidthChanged: {
                    tabDrag = null
                    Qt.callLater(revealActiveTab)
                }
                onCountChanged: Qt.callLater(revealActiveTab)
                Timer {
                    interval:16;repeat:true;running:!!tabStrip.tabDrag && tabStrip.tabDrag.inside
                    onTriggered:{const d=tabStrip.tabDrag,step=d.x<24 ? -8 : d.x>tabStrip.width-24 ? 8 : 0;
                        if(step){tabStrip.contentX=Math.max(0,Math.min(Math.max(0,tabStrip.contentWidth-tabStrip.width),tabStrip.contentX+step));tabStrip.updateDrag(d.x,d.y);}}
                }
                Connections {
                    target:app.session
                    function onTabsChanged(){tabStrip.tabDrag=null;chrome.tabDragCancelEpoch++;}
                }
                Connections {
                    target:app
                    function onCancelTabReorder(){tabStrip.tabDrag=null;chrome.tabDragCancelEpoch++;}
                    function onTabReorderFinished(owner){tabStrip.focusReader(owner);}
                }
                Connections {
                    target: chrome.ownsStrip && chrome.sharedDocument ? app.splitHost.secondaryPane : null
                    function onCancelTabReorder(){tabStrip.tabDrag=null;chrome.tabDragCancelEpoch++;}
                    function onTabReorderFinished(owner){tabStrip.focusReader(owner);}
                }
                function focusReader(owner) {
                    if (!chrome.ownsStrip) return;
                    const index = model.findIndex(t => t.reader === owner);
                    if (index < 0) return;
                    positionViewAtIndex(index, ListView.Contain);
                    Qt.callLater(function() {
                        const item = tabStrip.itemAtIndex(index);
                        if (item && item.modelData.reader === owner) item.focusTab();
                    });
                }
                Layout.fillWidth: true
                Layout.fillHeight: true
                orientation: ListView.Horizontal
                spacing: 4
                clip: true
                model: chrome.sharedDocument ? (chrome.ownsStrip ? app.splitHost.splitTabs : []) : app.session ? (app.session.tabs.length===1 && !app.session.tabs[0].loading && !String(app.session.tabs[0].url).length ? [] : app.session.tabs) : [
                    {
                        title: app.currentReader.title
                    }
                ]
                readonly property var activeTabReader: chrome.sharedDocument && chrome.ownsStrip
                    ? app.splitHost.activePane.currentReader : app.currentReader
                readonly property int activeTabIndex: chrome.sharedDocument ? (chrome.ownsStrip
                    ? app.splitHost.splitTabs.findIndex(t => t.reader === activeTabReader) : -1)
                    : app.session ? app.session.activeIndex : 0
                currentIndex: activeTabIndex
                onActiveTabIndexChanged: Qt.callLater(revealActiveTab)
                onActiveTabReaderChanged: Qt.callLater(revealActiveTab)
                function revealActiveTab() {
                    // Resizing can hide the active tab without changing its index.
                    // Resolve the current row after the new delegate widths settle.
                    if (!visible || !chrome.ownsStrip || !width || tabDrag || tabDrop.containsDrag
                            || activeTabIndex < 0 || activeTabIndex >= count) return
                    forceLayout()
                    if (chrome.sharedDocument && app.splitHost.tabsLinked)
                        positionViewAtBeginning()
                    else if (activeTabIndex === count - 1)
                        positionViewAtEnd()
                    else
                        positionViewAtIndex(activeTabIndex, ListView.Contain)
                }
                delegate: Rectangle {
                    id: tab
                    objectName:"readerTab"+index
                    function focusTab(){tabMouse.forceActiveFocus();}
                    function openContext(position) {
                        readerOwner.tabCommands.showTabMenu(modelData.reader,tab,position);
                    }
                    TapHandler { acceptedButtons: Qt.RightButton; onTapped:function(point){tab.openContext(point.position);} }
                    opacity:tabStrip.tabDrag && tabStrip.tabDrag.reader===modelData.reader ? .35 : 1
                    required property var modelData
                    required property int index
                    // A QVariantList reset may temporarily reset ListView's
                    // currentIndex while documents finish loading. The workspace
                    // remains the source of truth for the actual active reader.
                    readonly property var readerOwner: modelData.pane || chrome.app
                    readonly property int localIndex: readerOwner.session ? readerOwner.readerIndex(modelData.reader) : index
                    readonly property bool linkedLeft: chrome.sharedDocument && app.splitHost.tabsLinked && index === 0
                    readonly property bool linkedRight: chrome.sharedDocument && app.splitHost.tabsLinked && index === 1
                    readonly property bool selected: !readerOwner.session || readerOwner.currentReader === modelData.reader
                    readonly property bool emphasized: selected && (!chrome.sharedDocument || readerOwner.commandActive)
                    function choose() {
                        if (chrome.sharedDocument) {
                            chrome.app.splitHost.activatePane(readerOwner);
                            // ListView moves focus to its delegate when the command
                            // owner changes. Restore the keyboard tab target.
                            if (selected) tabMouse.forceActiveFocus();
                        }
                        readerOwner.selectReaderTab(localIndex);
                    }
                    width: tabStrip.tabWidth
                    height: 40
                    y: 4
                    // A nonzero base radius keeps the transparent upper corners out of
                    // the Qt 6.8 software renderer's opaque rectangle fast path.
                    radius: 7
                    Rectangle {
                        visible: tab.linkedLeft
                        x: tab.width
                        width: tabStrip.spacing
                        height: tab.height
                        color: tab.color
                    }
                    topRightRadius: linkedLeft ? 0 : 7
                    topLeftRadius: linkedRight ? 0 : 7
                    bottomLeftRadius: 0
                    bottomRightRadius: 0
                    color: selected ? Qt.rgba(app.colors.raisedBg.r,app.colors.raisedBg.g,app.colors.raisedBg.b,emphasized ? 1 : .55) : tabMouse.containsMouse ? app.colors.hoverBg : "transparent"
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: tab.linkedRight ? 20 : 12
                        anchors.rightMargin: tab.linkedLeft ? 20 : 4
                        spacing: 8
                        Label {
                            objectName: "linkedTabTitle" + tab.index
                            textFormat: Text.PlainText
                            text: modelData.title
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                            color: tab.emphasized ? app.colors.textPrimary : app.colors.textSecondary
                            font.pixelSize: 12
                        }
                        BusyIndicator {
                            running: !!modelData.loading
                            visible: running
                            implicitWidth: 18
                            implicitHeight: 18
                        }
                        LyraToolButton {
                            symbol: "close"
                            objectName: "linkedTabClose" + tab.index
                            text: qsTr("Close %1").arg(modelData.title)
                            implicitWidth: 24
                            implicitHeight: 24
                            padding: 5
                            visible: !!app.session
                            onClicked: tab.readerOwner.requestCloseTab(tab.localIndex)
                        }
                    }
                    MouseArea {
                        id: tabMouse
                        objectName:"tabSurface"+tab.index
                        readonly property var tabReader: tab.modelData.reader
                        Keys.onMenuPressed:tab.openContext(Qt.point(width/2,height/2))
                        enabled:!!app.session
                        preventStealing:true
                        property point pressPoint
                        property var pressReaders:[]
                        property bool hadDrag:false
                        property bool canceled:false
                        property int pressCancelEpoch:0
                        cursorShape:hadDrag ? (tabStrip.tabDrag && tabStrip.tabDrag.inside ? Qt.ClosedHandCursor : Qt.ForbiddenCursor) : Qt.ArrowCursor
                        anchors.fill: parent
                        anchors.rightMargin: app.session ? (tab.linkedLeft ? 46 : 30) : 0
                        hoverEnabled: true
                        activeFocusOnTab: true
                        onPressed:function(mouse){forceActiveFocus();pressPoint=mapToItem(tabStrip,mouse.x,mouse.y);pressPoint.x+=tabStrip.contentX;
                            pressCancelEpoch=chrome.tabDragCancelEpoch;pressReaders=tabStrip.model.map(t => t.reader);hadDrag=false;canceled=false;}
                        onPositionChanged:function(mouse){if(!pressed || canceled || pressCancelEpoch!==chrome.tabDragCancelEpoch)return;
                            const p=mapToItem(tabStrip,mouse.x,mouse.y);
                            if(!hadDrag && Math.hypot(p.x+tabStrip.contentX-pressPoint.x,p.y-pressPoint.y)<3)return;
                            if(!hadDrag){hadDrag=true;tabStrip.tabDrag={reader:modelData.reader,readers:pressReaders,sourceIndex:tab.index,width:tab.width,dx:0,gap:tab.index,inside:true,pressX:pressPoint.x,pressY:pressPoint.y,title:modelData.title};}
                            if(!tabStrip.sameOrder()){tabStrip.tabDrag=null;canceled=true;return;}
                            if(p.x < -12 || p.x > tabStrip.width + 12 || p.y < -12 || p.y > tabStrip.height + 12) {
                                const reader = tabStrip.tabDrag.reader;
                                tabStrip.tabDrag = null;
                                canceled = true;
                                hadDrag = false;
                                tab.readerOwner.tabCommands.startNativeTabDrag(reader);
                                return;
                            }
                            tabStrip.updateDrag(p.x,p.y);}
                        onReleased:function(mouse){if(canceled || pressCancelEpoch!==chrome.tabDragCancelEpoch){hadDrag=false;tabStrip.tabDrag=null;return;}
                            if(!hadDrag){tab.choose();return;}
                            const p=mapToItem(tabStrip,mouse.x,mouse.y);tabStrip.updateDrag(p.x,p.y);
                            const d=tabStrip.tabDrag,valid=tabStrip.sameOrder();tabStrip.tabDrag=null;hadDrag=false;
                            if(valid && d.inside)tabStrip.reorder(tab.readerOwner,tab.index,d.gap);}
                        onCanceled:{canceled=true;hadDrag=false;tabStrip.tabDrag=null;}
                        Keys.onEscapePressed:{canceled=true;hadDrag=false;tabStrip.tabDrag=null;}
                        Keys.onPressed:function(event){
                            if (event.key === Qt.Key_F10 && (event.modifiers & Qt.ShiftModifier)) {
                                event.accepted=true; tab.openContext(Qt.point(width/2,height/2)); return;
                            }
                            if((event.modifiers & (Qt.AltModifier|Qt.ShiftModifier))!==(Qt.AltModifier|Qt.ShiftModifier))return;
                            const gap=event.key===Qt.Key_Left ? tab.index-1 : event.key===Qt.Key_Right ? tab.index+2 : -1;
                            if(gap>=0 && gap<=tabStrip.count){event.accepted=true;tabStrip.reorder(tab.readerOwner,tab.index,gap);}}
                        Keys.onReturnPressed: if (app.session)
                            tab.choose()
                        Keys.onSpacePressed: if (app.session)
                            tab.choose()
                        Accessible.description:qsTr("Drag to reorder or move to another window. Alt+Shift+Left or Right reorders. Escape cancels.")
                        Accessible.role: Accessible.PageTab
                        Accessible.name: modelData.title
                        Accessible.selectable: true
                        Accessible.selected: tab.selected
                        Accessible.onPressAction: if (app.session)
                            tab.choose()
                    }
                    Rectangle {
                        anchors.bottom: parent.bottom
                        width: parent.width
                        height: 2
                        visible: tab.emphasized || (tabMouse.activeFocus && tab.readerOwner.commandActive)
                        color: tabMouse.activeFocus ? app.colors.focusRing : app.colors.accent
                    }
                }
            }
            LyraToolButton {
                id: linkButton
                objectName: "splitLink"
                parent: tabStrip
                z: 9
                visible: chrome.sharedDocument && chrome.ownsStrip && app.splitHost.tabsLinked
                x: tabStrip.tabWidth + tabStrip.spacing / 2 - width / 2 + tabStrip.originX - tabStrip.contentX
                y: Math.round((tabStrip.height - height) / 2)
                width: 26; height: 19; padding: 2
                theme: app.colors
                symbol: "link"
                icon.width: 14; icon.height: 14
                icon.color: app.colors.accent
                text: qsTr("Split View")
                selected: linkMenu.visible
                onClicked: linkMenu.popup(0, height + 5)
                onVisibleChanged: if (!visible && linkMenu) linkMenu.close()
                background: Rectangle {
                    radius: 6
                    color: linkButton.down ? app.colors.pressedBg : linkButton.selected ? app.colors.selectedBg
                         : linkButton.hovered ? app.colors.hoverBg : app.colors.toolbarBg
                    border.width: linkButton.visualFocus ? 2 : 1
                    border.color: linkButton.visualFocus ? app.colors.focusRing : app.colors.accentBorder
                }
            }
            LyraMenu {
                id: linkMenu
                objectName: "splitLinkMenu"
                parent: linkButton
                theme: app.colors
                LyraMenuItem {
                    objectName: "swapSplitPanes"
                    text: qsTr("Swap")
                    implicitWidth: 222
                    Label {
                        anchors.right: parent.right; anchors.rightMargin: 10; anchors.verticalCenter: parent.verticalCenter
                        text: "Ctrl+Alt+Shift+\\"; font.pixelSize: 11; color: app.colors.textSecondary
                    }
                    icon.source: "qrc:/icons/swap-panes.svg"
                    onTriggered: app.splitHost.swapSplitPanes()
                }
                LyraMenuItem {
                    objectName: "unsplitTabs"
                    text: qsTr("Unsplit")
                    Label {
                        anchors.right: parent.right; anchors.rightMargin: 10; anchors.verticalCenter: parent.verticalCenter
                        text: "Ctrl+Shift+\\"; font.pixelSize: 11; color: app.colors.textSecondary
                    }
                    icon.source: "qrc:/icons/square.svg"
                    onTriggered: { linkMenu.close(); app.splitHost.unsplit(); }
                }
            }
            DropArea {
                id: tabDrop
                objectName: "tabStripDropArea"
                parent: tabStrip
                anchors.fill: parent
                z: 12
                keys: [chrome.nativeTabMime]
                onEntered: function(drag) { drag.accepted = chrome.acceptsTabDrop(drag, false); }
                onDropped: function(drop) {
                    const gap = tabStrip.dropGap(drop.x);
                    if (!chrome.sharedDocument) {
                        const next = tabStrip.model[gap];
                        chrome.tabDropped(drop, next ? next.reader : null, false);
                        return;
                    }
                    // The linked pair comes first visually, not in either pane's tab list.
                    // Pick the pane under the pointer before resolving its local gap.
                    const offset = drop.x + tabStrip.contentX - tabStrip.originX;
                    const slot = Math.max(0, Math.floor(offset / (tabStrip.tabWidth + tabStrip.spacing)));
                    const hit = tabStrip.model[slot];
                    const owner = hit ? hit.pane : app.splitHost.activePane;
                    if (!owner || !owner.session) { drop.accepted = false; return; }
                    let before = null;
                    if (hit) {
                        const tabs = owner.session.tabs;
                        const index = tabs.findIndex(t => t.reader === hit.reader);
                        if (index < 0) { drop.accepted = false; return; }
                        const next = tabs[index + (gap > slot ? 1 : 0)];
                        if (next) before = next.reader;
                    }
                    owner.tabCommands.tabDropped(drop, before, false);
                }
                Rectangle {
                    visible: tabDrop.containsDrag
                    x: Math.max(0, Math.min(tabStrip.width - width,
                        tabStrip.dropGap(tabDrop.drag.x) * (tabStrip.tabWidth + tabStrip.spacing) -
                        tabStrip.contentX + tabStrip.originX - tabStrip.spacing / 2));
                    y: 6
                    width: 2
                    height: 36
                    color: app.colors.accent
                    Accessible.ignored: true
                }
                Timer {
                    interval: 16
                    running: tabDrop.containsDrag
                    repeat: true
                    onTriggered: {
                        const x = tabDrop.drag.x;
                        const step = x < 24 ? -8 : x > tabStrip.width - 24 ? 8 : 0;
                        if (step) {
                            const start = tabStrip.originX;
                            const end = start + Math.max(0, tabStrip.contentWidth - tabStrip.width);
                            tabStrip.contentX = Math.max(start, Math.min(end, tabStrip.contentX + step));
                        }
                    }
                }
            }
            Rectangle {
                parent:tabStrip
                visible:!!tabStrip.tabDrag
                z:10
                x:visible ? tabStrip.tabDrag.sourceIndex*(tabStrip.tabDrag.width+tabStrip.spacing)+tabStrip.tabDrag.dx-tabStrip.contentX : 0
                y:4
                width:visible ? tabStrip.tabDrag.width : 0;height:40;radius:7
                color:app.colors.selectedBg;border.color:app.colors.accent
                Accessible.ignored:true
                Label {anchors.fill:parent;anchors.margins:12;textFormat:Text.PlainText;text:tabStrip.tabDrag ? tabStrip.tabDrag.title : "";elide:Text.ElideRight;color:app.colors.selectedFg}
            }
            Rectangle {
                parent:tabStrip;z:11;visible:!!tabStrip.tabDrag && tabStrip.tabDrag.inside
                x:{const d=tabStrip.tabDrag;if(!d)return 0;const gap=d.gap;
                    return (gap===0 ? 0 : gap===d.readers.length ? gap*(d.width+tabStrip.spacing)-tabStrip.spacing : gap*(d.width+tabStrip.spacing)-tabStrip.spacing/2)-tabStrip.contentX-1;}
                width:2;height:36;y:6;color:app.colors.accent
                Accessible.ignored:true
            }

        }
        Rectangle {
            anchors.bottom: parent.bottom
            width: parent.width
            height: 1
            color: app.colors.separator
        }
    }
    ToolBar {
        anchors.fill:parent
        id: primaryTools
        objectName: "primaryTools"
        readonly property var readerOwner: app
        readonly property var colors: app.colors
        parent:chrome.sharedDocument ? app.splitHost.sharedToolbarHost : normalToolbar
        visible: !app.focusReadingMode && (!chrome.sharedDocument || app.commandActive)
        padding: 0
        Layout.fillWidth: true
        Layout.preferredHeight: 46
        background: Rectangle {
            color: app.colors.toolbarBg
        }
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 12
            anchors.rightMargin: 12
            spacing: chrome.presentationWidth < 1000 ? 3 : 7
            RowLayout {
                id: navigationTools
                objectName: "primaryNavigationTools"
                spacing: chrome.presentationWidth < 1000 ? 3 : 7
                LyraToolButton {
                    objectName: "sidebarToggle"
                    symbol: "sidebar"
                    text: qsTr("Toggle sidebar (Ctrl+B)")
                    selected: app.sidebarVisible && !app.overviewVisible
                    onClicked: app.toggleSidebar()
                }
                LyraToolButton {
                    objectName:"navigationBack"
                    symbol: "back"
                    text: qsTr("Back to reading position (Alt+Left)")
                    visible: app.canGoBack
                    onClicked: app.goBack()
                }
                LyraToolButton {
                    objectName:"navigationForward"
                    symbol:"forward"
                    text:qsTr("Forward to reading position (Alt+Right)")
                    visible:app.canGoForward
                    onClicked:app.goForward()
                }
                LyraToolButton {
                    symbol: "overview"
                    text: qsTr("Page overview")
                    selected: app.overviewVisible
                    enabled: app.currentReader.pageCount > 0
                    onClicked: app.showOverview()
                }
                LyraToolButton {
                    id: viewMenuButton
                    objectName: "viewMenuButton"
                    symbol: "view"
                    text: qsTr("View settings")
                    Layout.preferredWidth: 46
                    rightPadding: 20
                    Canvas {
                        width: 9; height: 6
                        anchors.right: parent.right
                        anchors.rightMargin: 7
                        anchors.verticalCenter: parent.verticalCenter
                        property color ink: viewMenuButton.icon.color
                        onInkChanged: requestPaint()
                        onPaint: {
                            const ctx = getContext("2d");
                            ctx.reset();
                            ctx.strokeStyle = ink;
                            ctx.lineWidth = 1.4;
                            ctx.lineJoin = "round";
                            ctx.beginPath(); ctx.moveTo(1, 1); ctx.lineTo(4.5, 4.5); ctx.lineTo(8, 1); ctx.stroke();
                        }
                    }
                    selected: viewMenu.visible
                    Accessible.description: viewMenu.visible ? qsTr("Expanded") : qsTr("Collapsed")
                    onClicked: viewMenu.openBelow(viewMenuButton)
                }
                ReaderViewOptions {
                    id: viewMenu
                    objectName: "viewSettingsMenu"
                    app: chrome.app
                    parent: viewMenuButton
                }
                Rectangle {
                    Layout.leftMargin: 4
                    Layout.rightMargin: 4
                    implicitWidth: 1; implicitHeight: 22
                    color: app.colors.separator
                }
                LyraToolButton {
                    symbol: "minus"
                    text: qsTr("Zoom Out (Ctrl+−)")
                    enabled: app.currentReader.pageCount > 0 && !app.overviewVisible
                    onClicked: app.zoomBy(1 / 1.2)
                }
                LyraToolButton {
                    id: zoomMenuButton
                    objectName: "zoomMenuButton"
                    text: (app.currentReader.pageCount ? Math.round(app.textViewVisible ? app.textViewZoom * 100 : app.zoomPercent) : 100) + (app.textViewVisible ? "%" : "% ▾")
                    display: AbstractButton.TextOnly
                    selected: zoomMenu.visible
                    Accessible.description: zoomMenu.visible ? qsTr("Expanded") : qsTr("Collapsed")
                    Layout.preferredWidth: 72
                    Layout.minimumWidth: 72
                    onClicked: zoomMenu.openBelow(zoomMenuButton)
                    enabled: app.currentReader.pageCount > 0 && !app.textViewVisible && !app.overviewVisible
                }
                LyraMenu {
                    id: zoomMenu
                    objectName: "zoomPresetMenu"
                    parent: zoomMenuButton
                    focus: true
                    ZoomCommand {
                        shortcutHint: "Ctrl+9"
                        text: qsTr("Fit Width")
                        icon.source: "qrc:/icons/fit-width.svg"
                        onTriggered: app.fitWidth()
                    }
                    ZoomCommand {
                        shortcutHint: "Ctrl+Shift+9"
                        text: qsTr("Fit Page")
                        icon.source: "qrc:/icons/fit-page.svg"
                        onTriggered: app.fitPage()
                    }
                    ZoomCommand {
                        shortcutHint: "Ctrl+0"
                        text: qsTr("Actual Size")
                        icon.source: "qrc:/icons/actual-size.svg"
                        onTriggered: app.actualSize()
                    }
                    LyraMenuSeparator {}
                    Instantiator {
                        model: [50, 75, 100, 125, 150, 200]
                        delegate: LyraMenuItem {
                            required property int modelData
                            objectName: "zoomTo" + modelData
                            text: modelData + "%"
                            icon.source: "qrc:/icons/search.svg"
                            checked: Math.round(chrome.app.zoomPercent) === modelData
                            onTriggered: chrome.app.zoomToPercent(modelData)
                        }
                        onObjectAdded: function(index, item) { zoomMenu.insertItem(4 + index, item); }
                        onObjectRemoved: function(index, item) { zoomMenu.removeItem(item); }
                    }
                }
                LyraToolButton {
                    symbol: "plus"
                    text: qsTr("Zoom In (Ctrl++)")
                    enabled: app.currentReader.pageCount > 0 && !app.overviewVisible
                    onClicked: app.zoomBy(1.2)
                }
            }
            Item {
                Layout.preferredWidth: 5
                Layout.preferredHeight: 22
                Rectangle {
                    id: zoomDivider
                    objectName: "primaryZoomDivider"
                    anchors.right: parent.right
                    width: 1
                    height: parent.height
                    color: app.colors.separator
                }
            }
            Item {
                id: categorySpace
                objectName: "primaryCategorySpace"
                visible: !app.compactPane || chrome.sharedDocument
                Layout.fillWidth: true
                Layout.minimumWidth: 5 * 34 + 5 * categoryTools.spacing + 9
                implicitHeight: 32
                Row {
                    id: categoryTools
                    objectName: "primaryCategoryTools"
                    spacing: chrome.presentationWidth < 1000 ? 3 : 7
                    readonly property bool compact: labelledWidth > categorySpace.width
                    readonly property real labelledWidth: annotateButton.labelledWidth + editButton.labelledWidth + fillButton.labelledWidth + exportButton.labelledWidth + lyraButton.labelledWidth + 5 * spacing + 9
                    // Equal outer-row spacing cancels at the two boundaries. The
                    // search control's local x includes the native command menu.
                    // Read it directly so menu/notice changes update the binding.
                    x: Math.max(0, Math.min(categorySpace.width - width,
                        (categorySpace.width + (searchField.visible ? searchField.x : searchButton.x) - width) / 2))
                    anchors.verticalCenter: parent.verticalCenter
                    LyraToolButton {
                        id: annotateButton
                        objectName: "annotateButton"
                        mainLabel: true
                        fitLabel: true
                        symbol: "annotations"
                        text: qsTr("Annotate")
                        selected: !app.overviewVisible && app.secondaryRow === "annotate"
                        display: categoryTools.compact ? AbstractButton.IconOnly : AbstractButton.TextBesideIcon
                        enabled: app.canModifyPdf
                        onClicked: app.toggleSecondaryRow("annotate")
                    }
                    LyraToolButton {
                        id: editButton
                        objectName: "editPdfButton"
                        mainLabel: true
                        fitLabel: true
                        symbol: "edit-type"
                        text: qsTr("Edit")
                        selected: !app.overviewVisible && app.secondaryRow === "edit"
                        display: categoryTools.compact ? AbstractButton.IconOnly : AbstractButton.TextBesideIcon
                        enabled: app.canModifyPdf
                        onClicked: app.toggleSecondaryRow("edit")
                    }
                    LyraToolButton {
                        id: fillButton
                        objectName: "fillSignButton"
                        mainLabel: true
                        fitLabel: true
                        symbol: "form-list"
                        text: qsTr("Fill && Sign")
                        Accessible.name:qsTr("Fill & Sign")
                        ToolTip.text:qsTr("Fill & Sign")
                        selected: !app.overviewVisible && app.secondaryRow === "fill"
                        display: categoryTools.compact ? AbstractButton.IconOnly : AbstractButton.TextBesideIcon
                        enabled: app.canModifyPdf
                        onClicked: app.toggleSecondaryRow("fill")
                    }
                    LyraToolButton {
                        id: exportButton
                        objectName: "exportButton"
                        mainLabel: true
                        fitLabel: true
                        symbol: "document-download"
                        text: qsTr("Export")
                        selected: !app.overviewVisible && app.secondaryRow === "export"
                        display: categoryTools.compact ? AbstractButton.IconOnly : AbstractButton.TextBesideIcon
                        enabled: app.currentReader.pageCount > 0
                        onClicked: app.toggleSecondaryRow("export")
                    }
                    Item {
                        width: 9; height: 32
                        Rectangle { anchors.centerIn: parent; width: 1; height: 22; color: app.colors.separator }
                    }
                    LyraToolButton {
                        id: lyraButton
                        icon.width: 20
                        icon.height: 20
                        objectName: "lyraButton"
                        mainLabel: true
                        fitLabel: true
                        symbol: "lyra-quill"
                        text: qsTr("Lyra")
                        selected: !app.overviewVisible && app.secondaryRow === "lyra"
                        display: categoryTools.compact ? AbstractButton.IconOnly : AbstractButton.TextBesideIcon
                        enabled: app.currentReader.pageCount > 0
                        onClicked: app.toggleSecondaryRow("lyra")
                    }
                }
            }
            RowLayout {
                objectName: "primaryTrailingTools"
                spacing: chrome.presentationWidth < 1000 ? 3 : 7
                LyraToolButton {
                    id: moreCommandsButton
                    objectName: "moreCommands"
                    symbol: "more"
                    text: qsTr("More commands")
                    selected: moreMenu.visible
                    Accessible.description: moreMenu.visible ? qsTr("Expanded") : qsTr("Collapsed")
                    // The trailing menu grows to the left so it stays anchored to
                    // its button even in the compact reader.
                    onClicked: moreMenu.openBelow(moreCommandsButton)
                }
                LyraMenu {
                    id: moreMenu
                    objectName: "moreCommandsMenu"
                    parent: moreCommandsButton
                    focus: true
                    LyraMenuItem {
                        text: qsTr("Fill && Sign")
                        icon.source: "qrc:/icons/form.svg"
                        Accessible.name: qsTr("Fill & Sign")
                        enabled: app.canModifyPdf
                        onTriggered: app.toggleForms()
                    }
                    LyraMenuItem {
                        text: qsTr("AI Assistant")
                        icon.source: "qrc:/icons/lyra-quill.svg"
                        enabled: app.currentReader.pageCount > 0
                        onTriggered: app.showSidebar("ai")
                    }
                    LyraMenuItem {
                        text: qsTr("Page operations")
                        icon.source: "qrc:/icons/overview.svg"
                        enabled: app.currentReader.pageCount > 0
                        onTriggered: app.showOverview()
                    }
                    LyraMenuSeparator {}
                    LyraMenuItem {
                        text: qsTr("Open PDF…")
                        icon.source: "qrc:/icons/folder.svg"
                        onTriggered: app.openDialog()
                    }
                    LyraMenuItem {
                        text: qsTr("Add Bookmark")
                        icon.source: "qrc:/icons/bookmark.svg"
                        enabled: app.currentReader.pageCount > 0
                        onTriggered: app.addBookmark()
                    }
                    LyraMenuItem {
                        text: qsTr("Append Pages from PDFs…")
                        icon.source: "qrc:/icons/pages.svg"
                        enabled: app.canModifyPdf && !app.currentReader.hasEditDrafts
                        onTriggered: app.showMergeDialog()
                    }
                    LyraMenuItem {
                        text: qsTr("Split PDF…")
                        icon.source: "qrc:/icons/pages.svg"
                        enabled: app.canModifyPdf && !app.currentReader.hasEditDrafts
                        onTriggered: app.showSplitDialog()
                    }
                    LyraMenuItem {
                        text: qsTr("Document Information…")
                        icon.source: "qrc:/icons/info.svg"
                        enabled: app.currentReader.pageCount > 0
                        onTriggered: app.showDocumentInformation()
                    }
                    LyraMenuItem {
                        objectName: "revealLatestBackup"
                        text: qsTr("Reveal Latest Backup in File Manager")
                        icon.source: "qrc:/icons/folder.svg"
                        enabled: app.currentReader.pageCount > 0 && String(app.currentReader.latestBackupUrl).length > 0
                        onTriggered: app.session.showInFileManager(app.currentReader.latestBackupUrl)
                    }
                    LyraMenuItem {
                        text: qsTr("Print…")
                        icon.source: "qrc:/icons/print.svg"
                        enabled: app.currentReader.pageCount > 0
                        onTriggered: app.printDocument()
                    }
                    LyraMenuSeparator {}
                    LyraMenuItem {
                        action: app.performanceCommand
                        shortcutLabel: "Ctrl+Alt+P"
                        icon.source: "qrc:/icons/speedometer.svg"
                    }
                    LyraMenuItem {
                        text: qsTr("Last Message")
                        icon.source: "qrc:/icons/info.svg"
                        enabled: app.currentReader.pageCount > 0 && !!app.lastMessage
                        onTriggered: app.replayLastMessage()
                    }
                    LyraMenuItem {
                        text: qsTr("Settings…")
                        icon.source: "qrc:/icons/settings.svg"
                        onTriggered: app.showSettings()
                    }
                }
                Label {
                    textFormat: Text.PlainText
                    visible: (app.originalReadOnly || app.xfaReadOnly) && chrome.presentationWidth >= 1000
                    text: app.xfaReadOnly ? qsTr("XFA · read only") : qsTr("Signed · edits to copy")
                    color: app.colors.textSecondary
                    font.pixelSize: 11
                    ToolTip.visible: signedHover.hovered
                    ToolTip.text: app.readOnlyReason
                    HoverHandler {
                        id: signedHover
                    }
                }
                LyraToolButton {
                    id: searchButton
                    objectName:"searchButton"
                    visible:chrome.presentationWidth<850
                    symbol:"search";text:qsTr("Search document (Ctrl+F)")
                    onClicked:app.focusSearch()
                }
                TextField {
                    visible:chrome.presentationWidth>=850
                    id: searchField
                    objectName: "searchField"
                    Layout.preferredWidth: chrome.presentationWidth < 1050 ? 140 : 190
                    Layout.minimumWidth: 100
                    implicitHeight: 32
                    leftPadding: 29
                    rightPadding: clearSearch.visible ? 29 : 5
                    placeholderText: qsTr("Search")
                    color: app.colors.textPrimary
                    placeholderTextColor: app.colors.textSecondary
                    background: Rectangle {
                        color: app.colors.fieldBg
                        radius: 6
                        border.width: searchField.activeFocus ? 2 : 1
                        border.color: searchField.activeFocus ? app.colors.focusRing : app.colors.controlBorder
                    }
                    LyraToolButton {
                        anchors.left: parent.left
                        anchors.leftMargin: 5
                        anchors.verticalCenter: parent.verticalCenter
                        width: 22; height: 24; padding: 3
                        symbol: "search"
                        icon.color: app.colors.iconSecondary
                        enabled: false
                        Accessible.ignored: true
                    }
                    LyraToolButton {
                        id: clearSearch
                        objectName: "clearSearch"
                        visible: searchField.text.length > 0
                        anchors.right: parent.right
                        anchors.rightMargin: 5
                        anchors.verticalCenter: parent.verticalCenter
                        width: 20; height: 24; padding: 3
                        symbol: "close"
                        text: qsTr("Clear search")
                        onClicked: app.closeSearch()
                    }
                    text: app.searchQuery
                    onTextEdited: {
                        app.searchQuery = text;
                        app.searchDebounce.restart();
                    }
                    onAccepted: app.runSearch()
                    Accessible.name: qsTr("Search document (Ctrl+F)")
                    Component.onCompleted: app.chromeSearchField = searchField
                }
            }
        }
    }
}
