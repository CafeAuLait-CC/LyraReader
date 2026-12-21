import QtQuick
import LyraReader 1.0

// A retained canvas-level grab survives virtual page delegates during edge scrolling.
SelectionGrabber {
    id: pointer
    objectName: "documentSelectionPointer"
    required property var app
    required property var canvas
    anchors.fill: parent
    enabled: visible && app.currentReader.pageCount>0 && !app.effectiveOverviewVisible && !app.textViewVisible
        && !app.regionSelecting && app.secondaryRow!=="edit" && app.secondaryRow!=="fill"
        && (app.annotationTool==="select" || app.isTextMarkup(app.annotationTool))
    focus: false
    property var owner: null
    property double generation: -1
    property var anchor: null
    property point lastPoint
    property point pressPoint
    property bool moved: false
    property bool awaitingEndpoint: false
    property var warming: null
    property bool finishing: false
    property string tool: ""
    property int focusedPage: 0
    function current() {return owner && owner===app.currentReader && generation===owner.documentGeneration;}
    function retire(clear) {
        releasePointer();edgeScroll.stop();awaitingEndpoint=false;finishing=false;anchor=null;owner=null;warming=null;
        app.selectionPointerPending=false;
        if(clear)app.selection=null;
    }
    function target(point, extending) {
        let nearest=null,distance=Infinity;
        for(const row of canvas.view.contentItem.children) {
            if(row.objectName!=="pdfCanvasRow")continue;
            for(let n=0;n<row.pageSheets.count;++n) {
                const sheet=row.pageSheets.itemAt(n);
                if(!sheet)continue;
                const page=sheet.modelData.index,frame=canvas.pageFrame(page,canvas.placementEpoch);
                if(!frame)continue;
                const dx=Math.max(frame.x-point.x,0,point.x-frame.x-frame.width);
                const dy=Math.max(frame.y-point.y,0,point.y-frame.y-frame.height);
                const d=dx*dx+dy*dy;
                if(d<distance){nearest={page:page,frame:frame};distance=d;}
            }
        }
        if(!nearest || (!extending && distance>0))return null;
        const frame=nearest.frame,size=app.currentReader.pages[nearest.page];
        let p={x:Math.max(0,Math.min(frame.width,point.x-frame.x))/app.zoom,
            y:Math.max(0,Math.min(frame.height,point.y-frame.y))/app.zoom};
        if(frame.paperMap && frame.paperMap.paperGeometryActive) {
            const paper=frame.paperMap.paperPoint(Qt.point(p.x,p.y));
            if(!paper.hit)return null;
            p={x:paper.x,y:paper.y};
        }
        return resolveHit(nearest.page,p,extending);
    }
    function resolveHit(page,p,extending) {
        const hit=app.currentReader.selectionHit(page,p.x,p.y,extending);
        if(hit.error){app.operationStatus=hit.error;return null;}
        if(!hit.ready) {
            // Qt may retain the text after the bounded Rust hit-test cache evicts it.
            // Keep the press in PDF coordinates until the engine can resolve it.
            if(warming===null)warming=app.currentReader.submit("text",{page:page});
            return {pending:true,page:page,x:p.x,y:p.y};
        }
        if(hit.index===null || hit.index===undefined)return null;
        return {page:page,index:hit.index,x:p.x,y:p.y};
    }
    function extend() {
        if(!current() || !anchor){retire(false);return false;}
        if(anchor.empty)return false;
        if(anchor.pending) {
            const start=resolveHit(anchor.page,anchor,false);
            if(!start) {
                awaitingEndpoint=false;app.selectionPointerPending=false;
                anchor={empty:true,page:anchor.page,x:anchor.x,y:anchor.y};
                return false;
            }
            if(start.pending)return false;
            anchor=start;
        }
        const end=target(lastPoint,true);
        awaitingEndpoint=!!end && !!end.pending;
        app.selectionPointerPending=awaitingEndpoint;
        if(!end || end.pending)return false;
        app.selection=end.page===anchor.page ? {page:anchor.page,start:anchor.index,end:end.index}
            : {page:anchor.page,start:anchor.index,end:end.index,anchorPage:anchor.page,
                anchorIndex:anchor.index,endPage:end.page,endIndex:end.index};
        return true;
    }
    function begin(source, localPoint) {
        if(!enabled)return false;
        if(finishing)retire(true);
        const point=source.mapToItem(pointer,localPoint),hit=target(point,false);
        if(!hit)return false;
        owner=app.currentReader;generation=owner.documentGeneration;anchor=hit;tool=app.annotationTool;focusedPage=hit.page;
        lastPoint=point;pressPoint=point;moved=false;finishing=false;
        if(!capture(source,localPoint)){retire(false);return false;}
        app.selectedAnnotation=null;
        awaitingEndpoint=!!hit.pending;app.selectionPointerPending=awaitingEndpoint;
        app.selection=hit.pending ? null : {page:hit.page,start:hit.index,end:hit.index};
        edgeScroll.start();return true;
    }
    onPointerMoved: function(position) {
        if(!pressed || !anchor)return;
        lastPoint=position;
        moved=moved || Math.abs(lastPoint.x-pressPoint.x)+Math.abs(lastPoint.y-pressPoint.y)>3;
        extend();
    }
    function finish() {
        if(!current()){retire(false);return;}
        if(!extend() && awaitingEndpoint){finishing=true;edgeScroll.start();return;}
        const first=anchor,last=lastPoint,dragged=moved;
        retire(false);
        if(!dragged) {
            const scene=mapToItem(null,last.x,last.y);
            app.pageClicked(first.page,first.x,first.y,scene.x,scene.y);
        } else app.selectionFinished();
    }
    onPointerReleased: function(position) {lastPoint=position;moved=moved || Math.abs(lastPoint.x-pressPoint.x)+Math.abs(lastPoint.y-pressPoint.y)>3;finish();}
    onPointerCancelled: retire(true)
    onEnabledChanged: if(!enabled && owner)retire(false)
    Keys.onEscapePressed: {
        if(app.focusReadingMode){app.setFocusReadingMode(false);return;}
        retire(true);app.cancelReadingInteraction();
    }
    Keys.onTabPressed: function(event) {event.accepted=app.focusReadingMode && app.focusModeExitControl();}
    Keys.onBacktabPressed: function(event) {event.accepted=app.focusReadingMode && app.focusModeExitControl();}
    Keys.onPressed: function(event) {
        if(event.matches(StandardKey.Copy)){app.copySelection();event.accepted=true;}
        else if(event.matches(StandardKey.SelectAll)) {
            const text=app.currentReader.textPages[focusedPage.toString()];
            if(text && text.chars.length)app.selection={page:focusedPage,start:0,end:text.chars.length-1};
            else app.currentReader.requestText(focusedPage);
            event.accepted=true;
        } else if(event.key===Qt.Key_L && (event.modifiers & Qt.ControlModifier) && (event.modifiers & Qt.ShiftModifier)) {
            app.performTranslationAction(null);event.accepted=true;
        }
    }
    Connections {
        target: pointer.app
        function onCurrentReaderChanged(){if(pointer.owner)pointer.retire(false);}
        function onAnnotationToolChanged(){if(pointer.owner && pointer.tool!==pointer.app.annotationTool)pointer.retire(false);}
    }
    Connections {
        target: pointer.owner
        function onDocumentReset(){pointer.retire(false);}
        function onCommandFinished(id,operation,result,error) {
            if(pointer.warming!==id)return;
            pointer.warming=null;
            if(error){pointer.retire(true);return;}
            if(pointer.finishing)pointer.finish();
        }
    }
    Timer {
        id: edgeScroll
        interval: 16;repeat: true
        onTriggered: {
            if(!pointer.current()){pointer.retire(false);return;}
            if(pointer.finishing){pointer.finish();return;}
            if(!pointer.pressed || !pointer.anchor){stop();return;}
            let dy=pointer.lastPoint.y<26 ? -14 : pointer.lastPoint.y>pointer.height-26 ? 14 : 0;
            if(dy) {
                const view=pointer.canvas.view,before=view.contentY;
                view.contentY=pointer.canvas.clampY(before+dy);view.forceLayout();
                if(view.contentY!==before)pointer.extend();
            } else if(pointer.awaitingEndpoint)pointer.extend();
        }
    }
    Component.onDestruction: if(owner)retire(false)
}
