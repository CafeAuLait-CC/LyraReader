import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic as Basic
import LyraReader 1.0

Item {
    id: canvas
    objectName:"documentCanvas"
    required property var app
    // The native object gesture owns the pointer until release or cancellation.
    property Item contentPointerOwner: null
    property alias view: pageList
    property alias annotationNotePaper: annotationPaper
    property alias dragPreview:contentDrag
    readonly property var dragFrame:contentDrag.page>=0 ? pageFrame(contentDrag.page,placementEpoch) : null
    ContentDragPreview {
        id:contentDrag;objectName:"contentDragPreview"
        parent:canvas.dragFrame && canvas.dragFrame.dragHost ? canvas.dragFrame.dragHost : canvas
        anchors.fill:parent;visible:active && !!canvas.dragFrame
        controller:app.currentReader;paperMap:canvas.dragFrame ? canvas.dragFrame.paperMap : null
        zoom:app.zoom;paperAppearance:app.paperAppearance
        Component.onCompleted:attachOwner(canvas)
        onStateChanged:if(error.length)app.operationStatus=qsTr("Object preview unavailable. You can still move the object.")
    }
    onWidthChanged:if(contentDrag.active)contentDrag.cancel()
    onHeightChanged:if(contentDrag.active)contentDrag.cancel()
    Connections {target:canvas.app;function onSecondaryRowChanged(){if(canvas.app.secondaryRow!=="edit")contentDrag.cancel();}}
    Connections {target:pageList;function onMovementStarted(){contentDrag.cancel();}function onContentYChanged(){if(contentDrag.active && !contentDrag.holding)contentDrag.cancel();}function onContentXChanged(){if(contentDrag.active && !contentDrag.holding)contentDrag.cancel();}}
    // Rust owns row grouping, unequal facing heights and the last-row gap. The shell only
    // attaches the corresponding existing page objects for its visual Repeater.
    readonly property var rows: app.currentReader.layoutRows.map(function(row) {
        return {top:row.top,bottom:row.bottom,height:row.height,
            pages:app.currentReader.pages.slice(row.first,row.first+row.count)};
    })
    // Edge and fit spacing are presentation-only and owned by this retained Reader. Canonical
    // Rust page/row coordinates, cached reading locations and PDF geometry stay unchanged.
    readonly property var fitState:app.currentReader.fitPresentation
    readonly property bool fitActive:!app.focusReadingMode && fitState.zoom!==undefined && Math.abs(fitState.zoom-app.zoom)<1e-9
    readonly property real fitInset:fitActive ? fitState.inset : 0
    readonly property real fitExtraGap:fitActive ? fitState.gap-fitState.preferredGap : 0
    readonly property real documentInset:app.focusReadingMode ? 0 : Math.max(fitInset,app.currentReader.zoomPresetInset/app.zoom)
    function rowLeading(index){return index===0 || !app.continuousScrolling ? documentInset*app.zoom : 0;}
    function setContinuousScrolling(enabled) {
        const page = app.currentPage;
        const anchor = viewportAnchor(0);
        pageList.cancelFlick();
        ++interactionEpoch;
        stopPaperZoomSettlement();
        pendingPaperZoom = null;
        positioning = true;
        app.continuousScrolling = enabled;
        pageList.forceLayout();
        if (anchor && pageRows[anchor.page] === pageRows[page]) restoreViewportAnchor(anchor, 0);
        if (!enabled) alignPagedRow(page);
        positioning = false;
        app.currentPage = page;
        app.schedulePositionSave();
    }
    function alignPagedRow(page) {
        const item = pageList.itemAtIndex(pageRows[page]);
        if (item) pageList.contentY = clampY(Math.max(item.y, Math.min(item.y + item.height - pageList.height, pageList.contentY)));
    }
    // ListView owns row origins. Use the live delegate, including an open Interleaf,
    // rather than deriving a page index from the Y offset or the PDF page count.
    function turnScreen(forward, wholePage) {
        if (app.continuousScrolling || !rows.length || app.positionRestoring) return;
        pageList.cancelFlick();
        ++interactionEpoch;
        pendingPaperZoom = null;
        stopPaperZoomSettlement();
        pageList.forceLayout();
        let index = pageRows[app.currentPage];
        const item = pageList.itemAtIndex(index);
        if (!item) return;
        const edge = forward ? item.y + item.height - pageList.height : item.y;
        const remaining = (forward ? 1 : -1) * (edge - pageList.contentY);
        if (!wholePage && remaining > .5) {
            pageList.contentY = clampY(pageList.contentY + (forward ? 1 : -1) * Math.min(remaining, pageList.height * .9));
            return;
        }
        index += forward ? 1 : -1;
        if (index < 0 || index >= rows.length) return;
        const page = rows[index].pages[0].index;
        app.navigate(page, 0);
        const target = pageList.itemAtIndex(index);
        if (target) pageList.contentY = clampY(target.y + (forward || wholePage ? 0 : target.height - pageList.height));
        app.currentPage = page;
    }
    function configureFit(page) {
        const row=rows[pageRows[page]];
        if(!row)return false;
        return app.currentReader.configureFitPageSpacing(row.bottom-row.top,pageList.height,app.zoom,
            app.currentReader.layoutConfiguration.gap);
    }
    readonly property var paperState:app.currentReader.aiRegionPaper
    readonly property bool paperActive:!!paperState.rows && !paperState.error
    readonly property bool paperPlanning:!!paperState.loading
    readonly property real paperProgress:paperActive && app.regionPaper.owner===app.currentReader
            && app.regionPaper.opened ? app.regionPaper.paperProgress : 1
    readonly property bool paperMotionActive:paperActive && app.regionPaper.owner===app.currentReader
            && (app.regionPaper.motionActive || app.regionPaper.streamKeepsDemand)
    // Animate between the two Rust-produced endpoint layouts. This is a native view
    // interpolation, not another row grouping or paper-placement implementation.
    function paperMetric(source,target){return source+(target-source)*paperProgress;}
    property int interactionEpoch:0
    property real pendingAlignedY: NaN
    onInteractionEpochChanged: pendingAlignedY = NaN
    // Conversation text stays in view pixels. This pointer anchor exists only until
    // the asynchronous gap replan settles; persisted reading anchors stay in PDF space.
    property var pendingPaperZoom:null
    property var settlingPaperZoom:null
    property int paperZoomFrames:0
    function stopPaperZoomSettlement(){settlingPaperZoom=null;paperZoomFrames=0;paperZoomDeadline.stop();}
    function paperZoomSettlementCurrent(anchor) {
        const card=app.regionPaper;
        return !!anchor && card && card.opened && !card.motionActive && anchor.owner===app.currentReader
            && anchor.id===paperState.id && anchor.interaction===interactionEpoch
            && Math.abs(anchor.zoom-app.zoom)<1e-9 && Math.abs(anchor.height-card.fullHeight)<.01;
    }
    function settlePaperZoom(frame) {
        const anchor=settlingPaperZoom;
        if(!anchor)return;
        if(!paperZoomSettlementCurrent(anchor) || !restorePaperViewAnchor(anchor)){stopPaperZoomSettlement();return;}
        if(frame && ++paperZoomFrames>=2)stopPaperZoomSettlement();
    }
    // A late ListView virtual-origin correction can follow the plan's first layout.
    // Track two queued scene frames, with a bounded event-loop fallback for hidden
    // surfaces. No document query, raster or animation is created by this correction.
    Timer {id:paperZoomDeadline;interval:100;onTriggered:{canvas.settlePaperZoom(false);canvas.stopPaperZoomSettlement();}}
    Connections {target:typeof app.nativeWindow === "undefined" ? app : app.nativeWindow;enabled:!!canvas.settlingPaperZoom;function onFrameSwapped(){canvas.settlePaperZoom(true);}}

    // A fixed-pixel conversation keeps the fitted blank below it when a pointer
    // zoom removes document fitting. This bounded view-only tail is not a PDF gap
    // or a persisted reading coordinate, and explicit navigation retires it.
    property real paperTailPixels:0
    property string paperTailId:""
    readonly property real paperTail:paperActive && paperTailId===paperState.id ? paperTailPixels : 0
    onPaperActiveChanged:if(!paperActive){pendingPaperZoom=null;paperTailPixels=0;paperTailId="";stopPaperZoomSettlement();}
    Connections {target:app;function onCurrentReaderChanged(){canvas.paperTailPixels=0;canvas.paperTailId="";canvas.stopPaperZoomSettlement();}}
    function restorePaperViewAnchor(anchor) {
        if(!anchor || anchor.owner!==app.currentReader || !paperActive
                || anchor.id!==paperState.id || anchor.interaction!==interactionEpoch)return false;
        pageList.forceLayout();
        const frame=regionCardFrame(anchor.owner);
        if(!frame)return false;
        const prior=positioning;positioning=true;
        pageList.contentY=clampY(pageList.contentY+frame.y+anchor.offsetY-anchor.viewY);
        positioning=prior;
        return true;
    }
    function finishPaperZoom(owner) {
        const anchor=pendingPaperZoom;
        if(!anchor || anchor.owner!==owner)
            return settlingPaperZoom && settlingPaperZoom.owner===owner && paperZoomSettlementCurrent(settlingPaperZoom) ? restorePaperViewAnchor(settlingPaperZoom) : false;
        pendingPaperZoom=null;stopPaperZoomSettlement();
        if(!restorePaperViewAnchor(anchor))return false;
        settlingPaperZoom=Object.assign({},anchor,{zoom:app.zoom,height:app.regionPaper.fullHeight});
        paperZoomDeadline.restart();
        Qt.callLater(function(){canvas.settlePaperZoom(false);});
        return true;
    }
    function displayRowTop(index){return paperActive ? paperMetric(rows[index].top,paperState.rows[index].top) : rows[index].top;}
    function regionCardFrame(owner,epoch) {
        if(!owner || owner!==app.currentReader || !paperActive)return null;
        const index=paperState.card_row;const item=pageList.itemAtIndex(index);
        const page=owner.pages[paperState.card.page];
        if(!item || !page)return null;
        const width=Math.min(Math.max(320,page.width*app.zoom-24),Math.max(240,Math.min(canvas.width-24,760)));
        const centre=(pageList.contentWidth-owner.documentWidth*app.zoom)/2+(page.left+page.width/2)*app.zoom-pageList.contentX;
        return {x:Math.min(Math.max(12,centre-width/2),Math.max(12,canvas.width-width-12)),
            y:item.y+rowLeading(index)+(paperState.gap_top-displayRowTop(index))*app.zoom-pageList.contentY,
            width:width,height:paperState.card.gap_pt*app.zoom*paperProgress,page:paperState.card.page};
    }
    function showRegionCard(owner) {
        if(owner!==app.currentReader || !paperActive)return;
        positioning=true;
        if(!pageList.itemAtIndex(paperState.card_row))pageList.positionViewAtIndex(paperState.card_row,ListView.Beginning);
        pageList.forceLayout();
        const frame=regionCardFrame(owner);
        if(frame && frame.y<0)pageList.contentY=clampY(pageList.contentY+frame.y);
        else if(frame && frame.y+frame.height>height)
            pageList.contentY=clampY(pageList.contentY+frame.y+frame.height-height);
        positioning=false;app.updateCurrentPage();
    }
    property bool positioning: false
    property int placementEpoch: 0
    function refreshPlacement(){++placementEpoch;}
    property real observedHeight: 0
    property bool pendingHeightChange: false
    property var focusLayout: null
    function chromeOnly(transition) {
        return transition && (transition.surfaceResize || (app.nativeWindow
            && transition.windowWidth===app.nativeWindow.width && transition.windowHeight===app.nativeWindow.height));
    }
    function prepareFocusLayout(surfaceResize) {
        focusLayout = {reader:app.currentReader, epoch:app.positionRestoreEpoch,
            revision:app.currentReader.data.document_revision, interaction:interactionEpoch,
            windowWidth:app.nativeWindow.width, windowHeight:app.nativeWindow.height,
            surfaceResize:!!surfaceResize, anchor:viewportAnchor(0)};
        pendingHeightChange = false;
    }
    property var resizeReader: null
    property int resizeEpoch: -1
    property var resizeRevision: null
    property int resizePage:0
    clip: true
    readonly property var pageRows: {
        const result = {};
        for (let row = 0; row < rows.length; ++row)
            for (const page of rows[row].pages)
                result[page.index] = row;
        return result;
    }
    // Keep the native editor outside virtualized page delegates. A layout snapshot may
    // replace those delegates while the user is typing; its QTextDocument must survive.
    function pageFrame(page, epoch) {
        const row=pageRows[page];
        const item=row===undefined ? null : pageList.itemAtIndex(row);
        if(!item)return null;
        for(let index=0;index<item.pageSheets.count;++index) {
            const sheet=item.pageSheets.itemAt(index);
            if(sheet && sheet.modelData.index===page)
                return {x:item.x+sheet.x-pageList.contentX,y:item.y+sheet.y-pageList.contentY,
                    width:sheet.width,height:sheet.height,paperMap:sheet.paperMap,dragHost:sheet.dragHost,focusTarget:sheet.focusTarget};
        }
        return null;
    }
    // Prefer the pointer, otherwise the largest visible paper segment.
    function objectPastePoint() {
        let best = null, area = 0;
        for (const row of pageList.contentItem.children) {
            if (row.objectName !== "pdfCanvasRow") continue;
            for (let i = 0; i < row.pageSheets.count; ++i) {
                const sheet = row.pageSheets.itemAt(i);
                if (!sheet || !sheet.focusTarget) continue;
                const page = sheet.modelData.index, pointer = sheet.focusTarget;
                if (pointer.containsMouse) {
                    const p = pointer.paperPosition(Qt.point(pointer.mouseX,pointer.mouseY),false);
                    if (p) return {page:page,x:p.x,y:p.y};
                }
                const frame = pageFrame(page,placementEpoch);
                if (!frame) continue;
                const x = Math.max(0,frame.x), y = Math.max(0,frame.y);
                const w = Math.min(width,frame.x+frame.width)-x, h = Math.min(height,frame.y+frame.height)-y;
                if (w<=0 || h<=0 || w*h<=area) continue;
                const p = pointer.paperPosition(Qt.point(x+w/2-frame.x,y+h/2-frame.y),false);
                if (p) { best={page:page,x:p.x,y:p.y}; area=w*h; }
            }
        }
        return best;
    }
    // Use actual instantiated sheets, including virtualized row origins and facing-page
    // offsets. One captured pointer can sweep across a gap into another visible page.
    function eraserSegments(sourcePage, from, to) {
        let source = null;
        const sheets = [];
        for (const row of pageList.contentItem.children) {
            if (row.objectName !== "pdfCanvasRow")
                continue;
            for (let i = 0; i < row.pageSheets.count; ++i) {
                const sheet = row.pageSheets.itemAt(i);
                if (!sheet) continue;
                sheets.push(sheet);
                if (sheet.modelData.index === sourcePage) source = sheet;
            }
        }
        if (!source) return {error:qsTr("The page moved. Try the eraser again.")};
        const segments=[];
        for(const sheet of sheets) {
            if(!sheet.paperMap)return {error:qsTr("The page moved. Try the eraser again.")};
            const a = source.mapToItem(sheet, from.x * app.zoom, from.y * app.zoom);
            const b = source.mapToItem(sheet, to.x * app.zoom, to.y * app.zoom);
            const mapped=sheet.paperMap.paperEraserSegments(Qt.point(a.x/app.zoom,a.y/app.zoom),Qt.point(b.x/app.zoom,b.y/app.zoom));
            if(mapped.error)return {error:mapped.error};
            for(const line of mapped.segments)segments.push({page:sheet.modelData.index,from:line.from,to:line.to});
        }
        return {segments:segments};
    }
    function clampY(value) {
        const first = pageList.originY;
        const clamped = app.currentReader.clampScroll(value-first,pageList.contentHeight,pageList.height);
        // An incomplete ListView layout has no scroll range yet; preserve its offset.
        return Number.isFinite(clamped) ? first+clamped : pageList.contentY;
    }
    function viewportChanged() {
        const heightChanged=observedHeight>0 && Math.abs(pageList.height-observedHeight)>.5;
        observedHeight=pageList.height;
        if(!app || app.positionRestoring || !app.currentReader || app.currentReader.loading || !rows.length
                || app.textViewVisible || app.effectiveOverviewVisible) {
            // No settle callback will consume a chrome relocation in this mode.
            focusLayout=null;
            return;
        }
        if(resizeReader!==app.currentReader || resizeEpoch!==app.positionRestoreEpoch)pendingHeightChange=false;
        if(heightChanged && !pendingHeightChange)resizePage=app.currentPage;
        const focusOnly=chromeOnly(focusLayout);
        pendingHeightChange=pendingHeightChange || (heightChanged && !focusOnly);
        resizeReader=app.currentReader;resizeEpoch=app.positionRestoreEpoch;
        resizeRevision=app.currentReader.data.document_revision;
        if (app.sidePanelMotionActive) viewportSettle.stop();
        else viewportSettle.restart();
    }
    Connections {
        target: canvas.app
        function onSidePanelMotionActiveChanged() {
            if (!canvas.app.sidePanelMotionActive) canvas.viewportChanged();
        }
    }
    function settleViewport() {
        if (app.sidePanelMotionActive) return;
        const transition=focusLayout;focusLayout=null;
        // A real window resize can arrive before the chrome's final layout report.
        const focusOnly=chromeOnly(transition);
        const changed=pendingHeightChange && !focusOnly;pendingHeightChange=false;
        if(resizeReader!==app.currentReader || resizeEpoch!==app.positionRestoreEpoch || app.positionRestoring
                || resizeRevision!==app.currentReader.data.document_revision || app.currentReader.loading
                || app.textViewVisible || app.effectiveOverviewVisible || !rows.length)return;
        const chosenPage=app.currentPage;
        const prior=positioning;positioning=true;
        try {
            pageList.forceLayout();
            if(focusOnly && transition.reader===app.currentReader && transition.epoch===app.positionRestoreEpoch
                    && transition.revision===app.currentReader.data.document_revision && transition.interaction===interactionEpoch
                    && transition.anchor) {
                restoreViewportAnchor(transition.anchor,0);
                if (transition.x!==undefined) restoreDocumentX(transition.x);
            }
            if(changed && !app.focusReadingMode && app.continuousScrolling) {
                const row=rows[pageRows[resizePage]];
                if(!row || !row.pages.length)return;
                const left=Math.min.apply(null,row.pages.map(p=>p.left));
                const right=Math.max.apply(null,row.pages.map(p=>p.left+p.width));
                // A fractional pinch percentage rounds down only at the integer policy boundary;
                // a returned integer still strictly exceeds the actual current percentage.
                const target=app.currentReader.viewportFitPercent(Math.floor(app.zoomPercent),right-left,row.bottom-row.top,pageList.width-48,pageList.height,app.calibrationFactor);
                const maintained=fitActive && app.currentReader.fitPercent(true,right-left,row.bottom-row.top,
                    pageList.width-48,pageList.height,app.calibrationFactor)===app.zoomPercent;
                if((target>0 || maintained) && app.applyFit("page",resizePage)) {
                    app.operationStatus=qsTr("Fit page · %1%").arg(app.zoomPercent);
                    return;
                }
                if(fitActive) {
                    const anchor=viewportAnchor(0);
                    app.currentReader.clearFitPageSpacing();pageList.forceLayout();
                    restoreViewportAnchor(anchor,0);
                }
            }
            if (!app.continuousScrolling) alignPagedRow(chosenPage);
            else pageList.contentY=clampY(pageList.contentY);
            const x=app.currentReader.clampScroll(pageList.contentX,pageList.contentWidth,pageList.width);
            if(Number.isFinite(x))pageList.contentX=x;
        } finally {positioning=prior;}
        // Viewport polish is not a reading gesture. Keep an explicit right-page
        // target while it is still visible, including late startup width changes.
        const frame=pageFrame(chosenPage,placementEpoch);
        if(frame && frame.x<pageList.width && frame.x+frame.width>0
                && frame.y<pageList.height && frame.y+frame.height>0)
            app.currentPage=chosenPage;
        else app.updateCurrentPage();
        app.schedulePositionSave();
    }
    Timer {id:viewportSettle;interval:0;onTriggered:canvas.settleViewport()}
    // ListView may move its origin when earlier, uninstantiated rows change size.
    // Capture the actual row rather than interpreting contentY as a document offset.
    function viewportAnchor(viewY) { return readingAnchor(viewY,false); }
    function readingAnchor(viewY,layoutAnchor) {
        if (!rows.length)
            return null;
        const point = pageList.contentY + (viewY || 0);
        // In fitted blank space probe toward the paper, while retaining the original
        // coordinate for the canonical anchor. Each gap is at least twice the inset.
        let row = pageList.indexAt(pageList.contentX + pageList.width / 2, point+(fitActive ? fitInset*app.zoom+.01 : 0));
        if (row < 0)
            row = point < pageList.originY ? 0 : rows.length - 1;
        const item = pageList.itemAtIndex(row);
        if (!item)
            return {
                page: app.currentPage,
                y: 0
            };
        const display=displayRowTop(row)+(point-item.y-rowLeading(row))/app.zoom;
        const source=paperActive ? app.currentReader.unshiftedPaperScroll(display,paperProgress) : display;
        if(!Number.isFinite(source))return null;
        const local=source-rows[row].top;
        // Persist paper coordinates, never the first screen-space blank. Pointer zoom may
        // retain that leading blank as a transient negative layout anchor.
        return {page:rows[row].pages[0].index,y:fitActive ? Math.max(0,Math.min(rows[row].bottom-rows[row].top,local))
            : row===0 ? Math.max(layoutAnchor ? -documentInset : 0,local) : local};
    }
    function positionAnchor(anchor, viewY) {
        const row = pageRows[anchor.page];
        if (row === undefined)
            return;
        pageList.forceLayout();
        if (!pageList.itemAtIndex(row)) {
            pageList.positionViewAtIndex(row, ListView.Beginning);
            pageList.forceLayout();
        }
        const item = pageList.itemAtIndex(row);
        if (item) {
            pageList.contentY = clampY(item.y + rowLeading(row) + anchor.y * app.zoom - (viewY || 0));
            // ListView can round the offset after positioning ends. That correction
            // must not replace an explicit right-page target with the spread's left page.
            pendingAlignedY = Math.round(pageList.contentY);
        }
    }
    function restoreViewportAnchor(anchor,viewY) {
        if(!anchor)return;
        const row=pageRows[anchor.page];if(row===undefined)return;
        const source=rows[row].top+anchor.y;
        const display=paperActive ? app.currentReader.shiftedPaperScroll(source,paperProgress) : source;
        if(!Number.isFinite(display))return;
        const prior=positioning;positioning=true;
        positionAnchor({page:anchor.page,y:display-displayRowTop(row)},viewY || (anchor.y===0 && (fitActive || row===0 || !app.continuousScrolling) ? documentInset*app.zoom : 0));
        if (!app.continuousScrolling) alignPagedRow(anchor.page);
        positioning=prior;
    }
    function navigate(page, y) {
        if(contentDrag.active && (!app.positionRestoring || contentDrag.page!==page))contentDrag.cancel();
        stopPaperZoomSettlement();++interactionEpoch;positioning=true;paperTailPixels=0;paperTailId="";
        const row=pageRows[page];
        if(row===undefined){positioning=false;return;}
        pageList.positionViewAtIndex(row,ListView.Beginning);pageList.forceLayout();
        const frame=pageFrame(page,placementEpoch);
        let target=y || 0;
        if(frame && frame.paperMap) {
            const mapped=frame.paperMap.paperAxisY(target,true,frame.paperMap.paperGeometryRevision);
            if(mapped.error || !mapped.hit){positioning=false;return;}
            target=mapped.y;
        }
        positionAnchor({page:page,y:target},target===0 && (fitActive || row===0 || !app.continuousScrolling) ? documentInset*app.zoom : 0);
        if (!app.continuousScrolling) alignPagedRow(page);
        positioning=false;
    }
    function restoreDocumentOffset(offset) {
        const y = offset / app.zoom;
        let row = 0;
        while (row + 1 < rows.length && rows[row + 1].top <= y)
            ++row;
        if (rows.length)
            restoreViewportAnchor({page:rows[row].pages[0].index,y:y-rows[row].top},0);
    }
    function documentOffset(anchor) {
        const row = anchor ? pageRows[anchor.page] : undefined;
        return row === undefined ? 0 : (rows[row].top + anchor.y) * app.zoom;
    }
    function pageOffset(page) {
        const item = pageList.itemAtIndex(pageRows[page]);
        if(!item)return 0;
        const local=(pageList.contentY-item.y-rowLeading(pageRows[page]))/app.zoom;
        const frame=pageFrame(page,placementEpoch);const card=regionCardFrame(app.currentReader);
        if(card && card.page===page && card.y<=0 && card.y+card.height>0)
            return app.currentReader.unshiftedPaperScroll(displayRowTop(pageRows[page])+local,paperProgress)-rows[pageRows[page]].top;
        if(frame && frame.paperMap) {
            const point=frame.paperMap.paperAxisY(local,false,frame.paperMap.paperGeometryRevision);
            if(point.hit)return Math.max(0,point.y);
        }
        return Math.max(0,local);
    }
    function documentX() {
        return (pageList.contentX - (pageList.contentWidth - app.currentReader.documentWidth * app.zoom) / 2) / app.zoom;
    }
    function restoreDocumentX(value) {
        const left = (pageList.contentWidth - app.currentReader.documentWidth * app.zoom) / 2;
        pageList.contentX = Math.max(0, Math.min(pageList.contentWidth - pageList.width, value * app.zoom + left));
    }
    function revealPage(page) {
        const placement = app.currentReader.pages[page];
        if (!placement)
            return;
        const left = (pageList.contentWidth - app.currentReader.documentWidth * app.zoom) / 2 + placement.left * app.zoom;
        if (left >= pageList.contentX + pageList.width || left + placement.width * app.zoom <= pageList.contentX)
            pageList.contentX = Math.max(0, Math.min(pageList.contentWidth - pageList.width, left - 24));
    }
    function revealPageRegion(page, x, width) {
        const placement = app.currentReader.pages[page];
        if (!placement) return;
        const left = (pageList.contentWidth - app.currentReader.documentWidth * app.zoom) / 2
                     + (placement.left + x) * app.zoom;
        const right = left + width * app.zoom;
        if (left < pageList.contentX || right > pageList.contentX + pageList.width)
            pageList.contentX = Math.max(0, Math.min(pageList.contentWidth - pageList.width, left - 24));
    }
    function changeZoom(value, anchorX, anchorY, preserveFit) {
        if(contentDrag.active)contentDrag.cancel();
        const previous=pendingPaperZoom;
        stopPaperZoomSettlement();++interactionEpoch;
        const cardFrame=regionCardFrame(app.currentReader);
        const card=app.regionPaper;
        // The previous zoom can leave the gap temporarily shorter than the
        // unchanged controls while its new plan is pending. Another wheel step
        // at the same view point is still anchored to that conversation.
        const continuing=previous && cardFrame && card && previous.owner===app.currentReader
                && previous.id===paperState.id && previous.interaction+1===interactionEpoch
                && Math.abs(previous.viewY-anchorY)<1 && card.height<card.fullHeight;
        const cardHeight=card ? (continuing ? card.fullHeight : card.height) : 0;
        pendingPaperZoom=cardFrame && card && card.opened && anchorX>=cardFrame.x
                && anchorX<cardFrame.x+cardFrame.width && anchorY>=cardFrame.y
                && anchorY<cardFrame.y+cardHeight ? {owner:app.currentReader,id:paperState.id,
                    interaction:interactionEpoch,viewY:anchorY,offsetY:anchorY-cardFrame.y} : null;
        const anchor = readingAnchor(anchorY,true);
        const old = app.zoom;
        if(pendingPaperZoom && fitActive && paperState.card_row===rows.length-1 && paperState.card.split_pt===null) {
            paperTailPixels=Math.min(pageList.height,fitInset*old);paperTailId=paperState.id;
        } else if(!pendingPaperZoom){paperTailPixels=0;paperTailId="";}
        if (!app.focusReadingMode && !preserveFit) app.currentReader.clearFitPageSpacing();
        const oldLeft = (pageList.contentWidth - app.currentReader.documentWidth * old) / 2;
        const pointX = (pageList.contentX + anchorX - oldLeft) / old;
        positioning = true;
        app.zoom = Math.max(0.25 * app.calibrationFactor, Math.min(4 * app.calibrationFactor, value));
        pageList.forceLayout();
        if (!restorePaperViewAnchor(pendingPaperZoom) && anchor)
            restoreViewportAnchor(anchor, anchorY);
        if (!app.continuousScrolling) alignPagedRow(app.currentPage);
        if(app.zoom===old)pendingPaperZoom=null;
        const newLeft = (pageList.contentWidth - app.currentReader.documentWidth * app.zoom) / 2;
        pageList.contentX = Math.max(0, Math.min(pageList.contentWidth - pageList.width, pointX * app.zoom + newLeft - anchorX));
        positioning = false;
        app.updateCurrentPage();
        app.schedulePositionSave();
    }
    function pageAtOffset() {
        const sample=Math.min(pageList.height/3,180);const card=regionCardFrame(app.currentReader);
        if(card && sample>=card.y && sample<card.y+card.height)return card.page;
        const anchor = viewportAnchor(sample);
        if (!anchor)
            return 0;
        const row = rows[pageRows[anchor.page]];
        if (!row)
            return Math.min(app.currentPage, app.currentReader.pageCount - 1);
        for (const page of row.pages)
            if (page.height >= anchor.y)
                return page.index;
        return row.pages[row.pages.length - 1].index;
    }
    // Behind the page delegates: paper, annotations and controls get first refusal.
    MouseArea {
        anchors.fill: pageList
        acceptedButtons: Qt.RightButton
        enabled: pageList.visible && app.currentReader.pageCount > 0
        onPressed: function(mouse) { app.showCanvasMarginMenu(this, mouse.x, mouse.y); }
    }
    ListView {
        id: pageList
        objectName: "pageList"
        anchors.fill: parent
        visible: app.currentReader.pageCount > 0
        model: canvas.rows
        clip: true
        contentWidth: Math.max(width, app.currentReader.documentWidth * app.zoom + (app.focusReadingMode ? 0 : 64))
        // The document starts at the viewport top and ends at its bottom scroll limit.
        topMargin: 0
        bottomMargin: 0
        cacheBuffer: height / 2
        reuseItems: false
        // Canvas selection and page anchors are explicit; the unused ListView
        // highlight must not animate across distant virtual row origins.
        highlightFollowsCurrentItem: false
        Keys.onPressed: function(event) {
            if (!app.continuousScrolling && app.readerPageNavigationEnabled && !event.modifiers
                    && (event.key === Qt.Key_Up || event.key === Qt.Key_Down)) {
                canvas.turnScreen(event.key === Qt.Key_Down);
                event.accepted = true;
            }
        }
        boundsBehavior: Flickable.StopAtBounds
        interactive: !canvas.contentPointerOwner
        flickableDirection: Flickable.AutoFlickIfNeeded
        // Qt owns the thumb geometry and pointer grab. Only the painted capsule
        // moves with easing so the hit target remains exact during a scroll.
        ScrollBar.vertical: Basic.ScrollBar {
            id: lane
            objectName: "documentVerticalScrollBar"
            padding: 0
            implicitWidth: 13
            minimumSize: Math.min(1, 44 / Math.max(1, height))
            policy: app.focusReadingMode ? ScrollBar.AlwaysOff : ScrollBar.AsNeeded
            visible: policy !== ScrollBar.AlwaysOff && size > 0 && size < 1 && height > 44
            hoverEnabled: true
            wheelEnabled: false
            readonly property bool inUse: idle.running || pressed || pageList.moving
            onPositionChanged: if (visible) idle.restart()
            onPressedChanged: if (pressed) {
                pageList.cancelFlick();
                ++canvas.interactionEpoch;
                canvas.pendingPaperZoom = null;
                canvas.stopPaperZoomSettlement();
            }
            Timer { id: idle; interval: 1200 }
            contentItem: Item {}
            background: Item {
                Rectangle {
                    objectName: "readerScrollCapsule"
                    anchors.right: parent.right
                    anchors.rightMargin: 2
                    width: lane.hovered || lane.pressed ? 9 : 6
                    radius: width / 2
                    height: lane.contentItem.height
                    y: lane.contentItem.y
                    color: lane.inUse ? app.colors.scrollThumbHover : app.colors.scrollThumb
                    opacity: lane.inUse || lane.hovered ? 1 : 0
                    Behavior on y {
                        enabled: !lane.pressed && !app.reduceMotion
                        NumberAnimation { duration: 150; easing.type: Easing.BezierSpline; easing.bezierCurve: [0,0,.58,1,1,1] }
                    }
                    Behavior on width {
                        enabled: !app.reduceMotion
                        NumberAnimation { duration: 250; easing.type: Easing.BezierSpline; easing.bezierCurve: [0,0,.58,1,1,1] }
                    }
                    Behavior on opacity {
                        enabled: !app.reduceMotion
                        NumberAnimation { duration: 250; easing.type: Easing.BezierSpline; easing.bezierCurve: [0,0,.58,1,1,1] }
                    }
                }
            }
            // Leave the native drag alone. A track click advances one screen
            // with overlap instead of jumping to an arbitrary distant page.
            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.LeftButton
                onPressed: function(mouse) {
                    const thumb = lane.contentItem;
                    if (mouse.y >= thumb.y && mouse.y <= thumb.y + thumb.height) {
                        mouse.accepted = false;
                        return;
                    }
                    const forward = mouse.y > thumb.y;
                    if (app.continuousScrolling)
                        readingWheel.scrollRequested(0, (forward ? 1 : -1) * pageList.height * .9);
                    else
                        canvas.turnScreen(forward);
                }
            }
        }
        ScrollBar.horizontal: ScrollBar {
            objectName: "documentHorizontalScrollBar"
            policy: !app.focusReadingMode && pageList.contentWidth > pageList.width
                    ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
        }
        onMovementStarted:++canvas.interactionEpoch
        onContentYChanged: {
            const aligned = !moving && contentY === canvas.pendingAlignedY;
            canvas.pendingAlignedY = NaN;
            if (!aligned)
                app.updateCurrentPage();
            app.schedulePositionSave();
        }
        onWidthChanged: canvas.viewportChanged()
        onHeightChanged: canvas.viewportChanged()
        delegate: Item {
            id: rowItem
            objectName: "pdfCanvasRow"
            property alias pageSheets: sheetRepeater
            required property var modelData
            required property int index
            // Repeater completion precedes ListView's row registration. Refresh once
            // that registration has settled so overlays can find a recreated row.
            Component.onCompleted:Qt.callLater(canvas.refreshPlacement)
            readonly property var displayGeometry:canvas.paperActive ? canvas.paperState.rows[index] : modelData
            width: pageList.contentWidth
            readonly property real displayHeight: (canvas.paperActive ? canvas.paperMetric(modelData.height,displayGeometry.height) : modelData.height) * app.zoom
            // A short spread gets an entire screen. Consecutive rows already include
            // their trailing gap in the engine's display height; omit it when paging.
            readonly property real trailingGap: (modelData.height - (modelData.bottom - modelData.top)) * app.zoom
            height: app.continuousScrolling
                ? displayHeight + canvas.rowLeading(index) + (index===canvas.rows.length-1 ? canvas.documentInset*app.zoom+canvas.paperTail : canvas.fitExtraGap*app.zoom)
                : Math.max(pageList.height, displayHeight - trailingGap + 2*canvas.documentInset*app.zoom)
            visible: app.continuousScrolling || canvas.pageRows[app.currentPage] === index
            Repeater {
                id: sheetRepeater
                onItemAdded: function(index,item){++canvas.placementEpoch;}
                model: parent.modelData.pages
                delegate: Rectangle {
                    id: sheet
                    property alias paperMap: pdfPage
                    property alias dragHost: objectDragHost
                    property alias focusTarget: pageInteraction.focusTarget
                    required property var modelData
                    readonly property var displayGeometry:canvas.paperActive ? canvas.paperState.pages[modelData.index] : modelData
                    readonly property var cut: canvas.paperActive && canvas.paperState.card.page === modelData.index ? canvas.paperState.card : null
                    readonly property real splitY: cut ? cut.split_pt * app.zoom : 0
                    readonly property real gapHeight: cut ? cut.gap_pt * canvas.paperProgress * app.zoom : 0
                    readonly property color paperFill: app.currentReader.paperBackground(app.paperAppearance)
                    function syncPaper() {
                        if(!pdfPage || pdfPage.pageIndex!==modelData.index)return;
                        const card=canvas.paperState.card;
                        if(canvas.paperActive && card.page===modelData.index && Number.isFinite(card.split_pt) && card.gap_pt>0)
                            pdfPage.configurePaper(modelData.height,card.split_pt,card.gap_pt*canvas.paperProgress);
                        else pdfPage.clearPaperGeometry();
                    }
                    function sourceViewport() {
                        const viewport=Qt.rect((pageList.contentX-rowItem.x-sheet.x)/app.zoom,(pageList.contentY-rowItem.y-sheet.y)/app.zoom,pageList.width/app.zoom,pageList.height/app.zoom);
                        if(!canvas.paperActive)return viewport;
                        const mapped=pdfPage.paperViewport(viewport,pdfPage.paperGeometryRevision);
                        return mapped.hit ? mapped.rect : Qt.rect(0,0,0,0);
                    }
                    onDisplayGeometryChanged:syncPaper()
                    Connections {target:canvas;function onPaperProgressChanged(){sheet.syncPaper();}}
                    Component.onCompleted:syncPaper()
                    width: modelData.width * app.zoom
                    height: (canvas.paperActive ? canvas.paperMetric(modelData.height,displayGeometry.height) : modelData.height) * app.zoom
                    y:canvas.rowLeading(rowItem.index)
                    x: (pageList.contentWidth - app.currentReader.documentWidth * app.zoom) / 2 + modelData.left * app.zoom
                    color: gapHeight > 0 ? "transparent" : paperFill
                    Rectangle {visible:sheet.gapHeight>0;width:sheet.width;height:sheet.splitY;color:sheet.paperFill}
                    Rectangle {visible:sheet.gapHeight>0;y:sheet.splitY+sheet.gapHeight;width:sheet.width;height:Math.max(0,sheet.height-y);color:sheet.paperFill}
                    PdfPage {
                        id: pdfPage
                        objectName: "pdfPage" + sheet.modelData.index
                        anchors.fill: parent
                        paperAppearance: app.paperAppearance
                        controller: app.currentReader
                        pageIndex: sheet.modelData.index
                        rasterScale: app.zoom
                        tilesEnabled: true
                        rasterDemandPaused:canvas.paperMotionActive || app.sidePanelMotionActive
                        revisionContinuityAllowed:!canvas.paperActive
                        visibleRegion:sheet.sourceViewport()
                        Accessible.role: Accessible.Graphic
                        Accessible.name: qsTr("PDF page %1").arg(sheet.modelData.index + 1)
                    }
                    Loader {
                        active: sheet.cut !== null
                        anchors.fill: parent
                        sourceComponent: PaperTearEdges {
                            objectName: "aiRegionPaperTear"
                            page: sheet.modelData.index
                            split: sheet.splitY
                            gap: sheet.gapHeight
                            zoom: app.zoom
                            colors: app.colors
                        }
                    }
                    Item {id:objectDragHost;anchors.fill:parent;clip:true}
                    AnnotationsLayer {
                        anchors.fill: parent
                        app: canvas.app
                        page: sheet.modelData.index
                        inlineNotes: true
                        visibleRegion: pdfPage.visibleRegion
                        paperMap: pdfPage
                        noteHoverPosition: pageInteraction.noteHoverPosition
                    }
                    RedactionLayer {
                        anchors.fill: parent
                        app: canvas.app
                        page: sheet.modelData.index
                    }
                    TranslationLayer {
                        anchors.fill: parent
                        z: 15
                        app: canvas.app
                        page: sheet.modelData.index
                        paperMap: pdfPage
                    }
                    PageInteraction {
                        id:pageInteraction
                        anchors.fill: parent
                        app: canvas.app
                        page: sheet.modelData.index
                        paperMap: pdfPage
                    }
                    FormOverlay {
                        anchors.fill: parent
                        app: canvas.app
                        page: sheet.modelData.index
                        paperMap: pdfPage
                    }
                    BusyIndicator {
                        anchors.centerIn: parent
                        // Retained virtual rows can stay unloaded indefinitely outside
                        // the source viewport. Their invisible spinner must not animate.
                        visible: !pdfPage.loaded && pdfPage.rasterDemandVisible
                        running: visible
                        width: 34
                        height: 34
                    }
                    PageBookmarkFlag {
                        app: canvas.app
                        page: sheet.modelData.index
                        viewport: canvas
                        z: 20
                        x: sheet.width - 62
                        y: -6
                        placementRevision: [rowItem.x, rowItem.y, sheet.x, sheet.y, sheet.width, sheet.height,
                            pageList.contentX, pageList.contentY, pageList.originY, canvas.placementEpoch,
                            canvas.paperProgress, canvas.width, canvas.height]
                    }
                }
            }
        }
        ReadingWheelHandler {
            id: readingWheel
            paged: !app.continuousScrolling
            onTurnRequested: function(forward) { canvas.turnScreen(forward); }
            scrollEnabled: pageList.interactive
            onZoomRequested: function (factor, x, y) {
                // Flickable reparents handlers into its scrolling contentItem.
                // Convert their local point before applying a viewport anchor.
                const point=readingWheel.parent.mapToItem(pageList,Qt.point(x,y));
                app.fitting = false;
                app.changeZoom(app.zoom * factor, point.x, point.y);
            }
            onScrollRequested: function (dx, dy) {
                pageList.cancelFlick();
                ++canvas.interactionEpoch;
                canvas.pendingPaperZoom = null;
                canvas.stopPaperZoomSettlement();
                pageList.contentX = Math.max(0, Math.min(pageList.contentWidth - pageList.width, pageList.contentX + dx));
                pageList.contentY = canvas.clampY(pageList.contentY + dy);
            }
        }
        PinchHandler {
            id: readingPinch
            target: null
            property real previousScale: 1
            onActiveChanged: previousScale = 1
            onActiveScaleChanged: if (active) {
                const point=readingPinch.parent.mapToItem(pageList,centroid.position);
                app.fitting = false;
                app.changeZoom(app.zoom * activeScale / previousScale, point.x, point.y);
                previousScale = activeScale;
            }
        }
    }
    DocumentSelectionPointer {id:documentSelection;app:canvas.app;canvas:canvas;z:.5}
    function beginDocumentSelection(source,point){return documentSelection.begin(source,point);}
    PlacedTextLayer {
        app: canvas.app
        page: canvas.app.placedTextEditor && canvas.app.placedTextEditor.entry ? canvas.app.placedTextEditor.entry.page : -1
        readonly property var paperFrame: canvas.pageFrame(page,canvas.placementEpoch)
        paperMap: paperFrame ? paperFrame.paperMap : null
        // A temporarily absent delegate parks the editor outside the clipped viewport;
        // it does not destroy the editor, its focus, selection or native undo history.
        x: paperFrame ? paperFrame.x : -width-1
        y: paperFrame ? paperFrame.y : -height-1
        width: paperFrame ? paperFrame.width : canvas.width
        height: paperFrame ? paperFrame.height : canvas.height
        z: 1
    }
    AnnotationNotePaper {id:annotationPaper;app:canvas.app;anchors.fill:parent;z:7}
    ContentTextLayer {
        app: canvas.app
        page: canvas.app.contentEditor.textDraft ? canvas.app.contentEditor.draft.page : -1
        readonly property var paperFrame: canvas.pageFrame(page,canvas.placementEpoch)
        paperMap: paperFrame ? paperFrame.paperMap : null
        x: paperFrame ? paperFrame.x : -width-1
        y: paperFrame ? paperFrame.y : -height-1
        width: paperFrame ? paperFrame.width : canvas.width
        height: paperFrame ? paperFrame.height : canvas.height
        z: 2
    }

}
