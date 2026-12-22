import QtQuick
import QtQuick.Controls
import LyraReader 1.0
import "ReaderLogic.js" as Logic

Item {
    id: annotationLayer
    readonly property alias menuFocusItem: pointer
    required property var app
    required property int page
    property var paperMap: null
    property rect visibleRegion: paperMap ? paperMap.visibleRegion : Qt.rect(0,0,width/app.zoom,height/app.zoom)
    readonly property bool readingPointerEnabled: app.annotationTool === "select" && !app.regionSelecting
        && app.secondaryRow !== "edit" && !(app.secondaryRow === "fill" && app.fillTool.length)
    function linkAt(x,y) { return readingTargets.linkAt(x,y); }
    ReadingTargets {
        id: readingTargets
        objectName: "readingTargets" + annotationLayer.page
        reader: app.currentReader
        page: annotationLayer.page
        active: annotationLayer.visible && app.visible && !app.overviewVisible && !app.textViewVisible
            && annotationLayer.visibleRegion.width > 0 && annotationLayer.visibleRegion.height > 0
            && annotationLayer.visibleRegion.x < annotationLayer.width/app.zoom
            && annotationLayer.visibleRegion.y < annotationLayer.height/app.zoom
            && annotationLayer.visibleRegion.x + annotationLayer.visibleRegion.width > 0
            && annotationLayer.visibleRegion.y + annotationLayer.visibleRegion.height > 0
    }
    readonly property bool overReadingTarget: {
        const revision=readingTargets.revision, p=noteHoverPosition;
        if(!readingPointerEnabled || !p)return false;
        if(readingTargets.contains(p.x,p.y) || app.noteMarkerAt(page,p.x,p.y))return true;
        return app.annotations.some(function(a) {
            const r=a.rect;
            return a.page===page && a.visible && (a.kind==="stickyNote" || a.kind==="textBox") && r
                && p.x>=r.x && p.y>=r.y && p.x<=r.x+r.width && p.y<=r.y+r.height;
        });
    }
    property alias focusTarget: pointer
    readonly property bool paperActive: !!paperMap && paperMap.paperGeometryActive
    readonly property var noteHoverPosition: {
        // The canvas MouseArea receives hover before the annotation paint underneath it.
        if (!pointer.containsMouse || pointer.pressed || (paperActive && !paperMap.paperGeometryRevision))
            return null;
        return pointer.paperPosition(Qt.point(pointer.mouseX, pointer.mouseY), false);
    }
    readonly property var textPage: app.currentReader.textPages[page.toString()] || {
        chars: [],
        text: ""
    }
    readonly property bool overText: {
        const p=noteHoverPosition;
        if(!p || !textPage.cursor_runs)return false;
        return textPage.cursor_runs.some(r=>p.x>=r[0] && p.y>=r[1] && p.x<=r[2] && p.y<=r[3]);
    }
    readonly property var activeRange: app.selectionFragment(page)
    readonly property var pendingRange: {
        const pending=app.pendingTextMarkup;
        if(!pending || pending.generation!==app.currentReader.documentGeneration)return null;
        if(pending.fragments) {
            const fragment=pending.fragments.find(function(f){return f && f.page===page;});
            return fragment ? Object.assign({},fragment,{kind:pending.kind,color:pending.color}) : null;
        }
        return pending.page===page ? pending : null;
    }
    readonly property var displayedRange: activeRange || pendingRange
    readonly property var selectedRects: displayedRange && (displayedRange.rects || textPage.chars.length)
                                         ? (displayedRange.rects || app.currentReader.selectionRects(page, displayedRange.start, displayedRange.end)) : []
    readonly property bool markupSelection: (!activeRange && pendingRange !== null) || app.isTextMarkup(app.annotationTool)
    readonly property var searchRects: app.activeSearchHit && app.activeSearchHit.page === page ? Logic.quads(textPage.chars, app.activeSearchHit.start, app.activeSearchHit.end - 1) : []
    Component.onCompleted: app.currentReader.requestText(page)
    Repeater {
        model: annotationLayer.paperActive ? [] : annotationLayer.searchRects
        Rectangle {
            required property var modelData
            x: modelData.x * app.zoom
            y: modelData.y * app.zoom
            width: modelData.width * app.zoom
            height: modelData.height * app.zoom
            color: app.colors.searchCurrentBg
            opacity: 0.55
            border.width: 1
            border.color: app.colors.accentBorder
        }
    }
    // Ephemeral source geometry shares paper clipping, but is never a saved mark.
    PdfAnnotations {
        objectName: "paperAiSourceHighlight"
        anchors.fill: parent
        readonly property var flash: app.aiSourceHighlight || ({})
        visible: flash.page === annotationLayer.page && (flash.rects || []).length > 0
        zoom: app.zoom; paperMap: annotationLayer.paperMap; paperAppearance: "original"
        annotations: visible ? [{id:"ui-ai-source-highlight", kind:"highlight", blend:"normal",
            color:flash.phase === "faint" ? app.colors.aiSourceFaint : flash.phase === "soft" ? app.colors.aiSourceSoft : app.colors.aiSourceFull,
            quads:flash.rects}] : []
    }
    // Reuse the committed markup renderer, including clipping around opened conversation paper.
    PdfAnnotations {
        objectName: "paperTextSelection"
        anchors.fill: parent
        visible: annotations.length > 0
        zoom: app.zoom
        paperMap: annotationLayer.paperMap
        paperAppearance: annotationLayer.markupSelection || app.paperAppearance === "night" ? app.paperAppearance : "original"
        annotations: annotationLayer.selectedRects.length ? [{
            id:"ui-text-selection",
            kind:!annotationLayer.activeRange && annotationLayer.pendingRange ? annotationLayer.pendingRange.kind
                 : annotationLayer.markupSelection ? app.annotationTool : "highlight",
            color:!annotationLayer.activeRange && annotationLayer.pendingRange ? annotationLayer.pendingRange.color
                  : annotationLayer.markupSelection ? app.markupColor : Qt.alpha(app.colors.textSelectionBg, .55),
            quads:annotationLayer.selectedRects
        }] : []
    }
    PdfAnnotations {
        objectName: "paperSearchSelection"
        anchors.fill: parent
        visible: annotationLayer.paperActive
        zoom: app.zoom
        paperMap: annotationLayer.paperMap
        opacity: .55
        annotations: annotationLayer.paperActive ? [{id:"ui-search-selection",kind:"highlight",blend:"normal",color:app.colors.searchCurrentBg,quads:annotationLayer.searchRects}].concat(annotationLayer.searchRects.map(function(r){return {id:"ui-search-border",kind:"square",rect:r,color:app.colors.accentBorder,strokeWidth:1/app.zoom};})) : []
    }
    MouseArea {
        id: pointer
        objectName: "pdfPointer"
        anchors.fill: parent
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        cursorShape: annotationLayer.overReadingTarget ? Qt.PointingHandCursor : app.regionSelecting || (app.secondaryRow==="fill" && app.fillTool.length) ? Qt.CrossCursor : app.annotationTool === "select" || app.isTextMarkup(app.annotationTool) ? (annotationLayer.overText || pressed ? Qt.IBeamCursor : Qt.ArrowCursor) : Qt.CrossCursor
        hoverEnabled: true
        property int start: -1
        property real pressX: 0
        property real pressY: 0
        property bool dragged: false
        property string gestureTool: "select"
        property var points: []
        property var previousPoint: null
        property var firstPaperPoint: null
        property var gestureOwner: null
        property var gestureGeneration: null
        property var editBase: null
        property var keyBase: null
        property var keyOwner: null
        activeFocusOnTab: true
        Accessible.role: Accessible.Canvas
        Accessible.name: qsTr("Page %1").arg(page + 1)
        Accessible.description: qsTr("Select an annotation, then use arrow keys to move it, Control and arrow keys to resize, or Shift for ten-point steps. Escape cancels.")
        function finishKeyboardEdit() {
            if (!keyBase)
                return;
            const base = keyBase;
            keyBase = null;
            if (keyOwner === app.currentReader && app.selectedAnnotation && app.selectedAnnotation.id === base.id && app.annotationDraft && app.annotationDraft.id === base.id)
                app.commitAnnotationGeometry(base.id, Logic.geometryPatch(base, app.annotationDraft.rect));
            keyOwner = null;
        }
        onActiveFocusChanged: if (!activeFocus)
            finishKeyboardEdit()
        Keys.onTabPressed: function(event) {event.accepted=app.focusReadingMode && app.focusModeExitControl();}
        Keys.onBacktabPressed: function(event) {event.accepted=app.focusReadingMode && app.focusModeExitControl();}
        Keys.onPressed: function (event) {
            if (event.key === Qt.Key_Menu || (event.key === Qt.Key_F10 && (event.modifiers & Qt.ShiftModifier))) {
                const area = annotationLayer.visibleRegion;
                const rect = annotationLayer.selectedRects[0] || area;
                const p = {x:rect.x + rect.width/2, y:rect.y + rect.height/2};
                const mapped = annotationLayer.paperActive
                    ? paperMap.paperAxisY(p.y, true, paperMap.paperGeometryRevision) : {hit:true,y:p.y};
                if (mapped.hit && app.commandActive) {
                    app.showSelectionMenu(annotationLayer, page, p.x*app.zoom, mapped.y*app.zoom, p);
                    event.accepted = true;
                }
                return;
            }
            // These actions belong to the focused page, so text editors keep Control+A.
            if((event.modifiers & Qt.ControlModifier) && !(event.modifiers & (Qt.AltModifier|Qt.MetaModifier))) {
                if(event.key===Qt.Key_A && !(event.modifiers & Qt.ShiftModifier) && app.annotationTool==="select" && app.secondaryRow!=="edit" && !(app.secondaryRow==="fill" && app.fillTool.length) && annotationLayer.textPage.chars.length) {
                    app.selection={page:page,start:0,end:annotationLayer.textPage.chars.length-1};
                    event.accepted=true;return;
                }
                if(event.key===Qt.Key_L && (event.modifiers & Qt.ShiftModifier) && app.selection && app.selection.page===page) {
                    app.performTranslationAction(app.translationSelectionContext);
                    event.accepted=true;return;
                }
            }
            const arrows = [Qt.Key_Left, Qt.Key_Right, Qt.Key_Up, Qt.Key_Down];
            if (arrows.indexOf(event.key) < 0 || event.modifiers & (Qt.AltModifier | Qt.MetaModifier) || app.annotationTool !== "select")
                return;
            const selected = app.selectedAnnotation;
            if (!selected || selected.page !== page || !Logic.editableGeometry(selected))
                return;
            event.accepted = true;
            if (!keyBase) {
                if (app.currentReader.pendingCommands > 0)
                    return;
                keyBase = selected;
                keyOwner = app.currentReader;
                app.pendingDraftRequestId = -1;
            }
            if (keyOwner !== app.currentReader || selected.id !== keyBase.id)
                return;
            const previous = app.annotationDraft && app.annotationDraft.id === keyBase.id ? app.annotationDraft.rect : keyBase.rect;
            const step = event.modifiers & Qt.ShiftModifier ? 10 : 1;
            const dx = event.key === Qt.Key_Left ? -step : event.key === Qt.Key_Right ? step : 0;
            const dy = event.key === Qt.Key_Up ? -step : event.key === Qt.Key_Down ? step : 0;
            const size = app.currentReader.pages[page];
            const target = event.modifiers & Qt.ControlModifier ? {
                x: previous.x,
                y: previous.y,
                width: Math.min(size.width - previous.x, Math.max(2, previous.width + dx)),
                height: Math.min(size.height - previous.y, Math.max(2, previous.height + dy))
            } : Logic.translatedRect(previous, dx, dy, size);
            app.annotationDraft = Object.assign({}, keyBase, Logic.geometryPatch(keyBase, target), {
                rect: target
            });
        }
        Keys.onReleased: function (event) {
            if (keyBase && [Qt.Key_Left, Qt.Key_Right, Qt.Key_Up, Qt.Key_Down].indexOf(event.key) >= 0) {
                event.accepted = true;
                if (!event.isAutoRepeat)
                    finishKeyboardEdit();
            }
        }
        preventStealing: pressed
        function paperPosition(mouse, reportError = true) {
            if (annotationLayer.paperActive) {
                const hit=annotationLayer.paperMap.paperPoint(Qt.point(mouse.x/app.zoom,mouse.y/app.zoom));
                if(reportError && hit.error)app.operationStatus=hit.error;
                return hit.hit ? {x:hit.x,y:hit.y} : null;
            }
            const size = app.currentReader.pages[page];
            return size ? {x:Math.max(0,Math.min(size.width,mouse.x/app.zoom)),y:Math.max(0,Math.min(size.height,mouse.y/app.zoom))} : null;
        }
        function position(mouse) {
            if (gestureTool === "eraser")
                return {x: mouse.x / app.zoom, y: mouse.y / app.zoom};
            return paperPosition(mouse);
        }
        function draw(p) {
            const first = firstPaperPoint;
            const entry = {
                kind: gestureTool,
                page: page,
                version: 1,
                color: app.brushColor + "ff",
                note: "",
                strokeWidth: app.brushWidth
            };
            if (gestureTool === "ink") {
                const last = points[points.length - 1];
                if (!last || Math.hypot(last.x - p.x, last.y - p.y) > .4)
                    points.push(p);
                if (points.length > 12000)
                    points = points.filter(function (v, i) {
                        return i % 2 === 0;
                    });
                entry.paths = [points.slice()];
            } else if (gestureTool === "line" || gestureTool === "arrow") {
                entry.lineStart = first;
                entry.lineEnd = p;
            } else
                entry.rect = {
                    x: Math.min(first.x, p.x),
                    y: Math.min(first.y, p.y),
                    width: Math.abs(first.x - p.x),
                    height: Math.abs(first.y - p.y)
                };
            if (gestureTool === "redact")
                app.redactionDraft = {
                    page: page,
                    rect: entry.rect
                };
            else
                app.annotationDraft = entry;
        }
        onPressed: function (mouse) {
            if (mouse.button === Qt.RightButton) {
                const p=paperPosition(mouse);
                if(p)app.showSelectionMenu(annotationLayer, page, mouse.x, mouse.y, p);
                return;
            }
            pressX = mouse.x;
            pressY = mouse.y;
            dragged = false;
            gestureTool = app.annotationTool;
            gestureOwner=app.currentReader;
            gestureGeneration=app.currentReader.documentGeneration;
            points = [];
            const p = position(mouse);
            if(!p){gestureTool="canceled";return;}
            forceActiveFocus();
            app.pendingDraftRequestId = -1;
            firstPaperPoint=p;
            previousPoint = p;
            if(app.regionSelecting){gestureTool="region";app.selection=null;return;}
            if (gestureTool === "redact" && !app.canRedact) {
                gestureTool = "canceled";
                return;
            }
            editBase = null;
            if (gestureTool === "select") {
                const hit = app.annotationAt(page, p.x, p.y, false);
                if (Logic.editableGeometry(hit)) {
                    editBase = hit;
                    app.selectAnnotation(hit, false);
                    app.selection = null;
                    gestureTool = "move";
                    return;
                }
            }
            if (["ink", "square", "circle", "line", "arrow", "redact"].indexOf(gestureTool) >= 0) {
                app.selection = null;
                points = [p];
                draw(p);
                return;
            }
            if (gestureTool === "eraser") {
                app.selection = null;
                app.beginErase(page, p);
                return;
            }
            // Preserve the page's original double-click word/editor delivery.
            if(!(mouse.flags & Qt.MouseEventCreatedDoubleClick)
                && (gestureTool==="select" || app.isTextMarkup(gestureTool))
                && app.documentCanvas.beginDocumentSelection(pointer,Qt.point(mouse.x,mouse.y))) {
                gestureTool="documentSelection";return;
            }
            start = Logic.nearestCharacter(annotationLayer.textPage.chars, p.x, p.y,annotationLayer.textPage.selection_excluded_indices);
            if (gestureTool === "stamp" || gestureTool === "signature") {
                app.selection = null;
                start = -1;
                return;
            }
            if (start >= 0)
                app.selection = {
                    page: page,
                    start: start,
                    end: start
                };
        }
        Keys.onEscapePressed: {
            if (app.focusReadingMode) {
                app.setFocusReadingMode(false);
                return;
            }
            app.cancelRegionSelection();
            app.cancelErase();
            if (app.annotationTool === "stamp" || app.annotationTool === "signature")
                app.annotationTool = "select";
            gestureTool = "canceled";
            editBase = null;
            keyBase = null;
            keyOwner = null;
            app.annotationDraft = null;
            app.redactionDraft = null;
            app.selectedAnnotation = null;
            app.selection = null;
        }
        onPositionChanged: function (mouse) {
            if (gestureTool === "canceled")
                return;
            if (!(pressedButtons & Qt.LeftButton))
                return;
            if(gestureOwner!==app.currentReader || gestureGeneration!==app.currentReader.documentGeneration) {
                gestureTool="canceled";editBase=null;points=[];return;
            }
            if (Math.abs(mouse.x - pressX) + Math.abs(mouse.y - pressY) > 3)
                dragged = true;
            const p = position(mouse);
            if(!p)return;
            if(gestureTool==="region") {
                if(!app.regionSelecting){gestureTool="canceled";return;}
                app.regionDraft={page:page,x:Math.min(firstPaperPoint.x,p.x),y:Math.min(firstPaperPoint.y,p.y),width:Math.abs(firstPaperPoint.x-p.x),height:Math.abs(firstPaperPoint.y-p.y)};
                return;
            }
            if (gestureTool === "move") {
                if (!app.selectedAnnotation || app.selectedAnnotation.id !== editBase.id)
                    return;
                const target = Logic.translatedRect(editBase.rect, p.x - firstPaperPoint.x, p.y - firstPaperPoint.y, app.currentReader.pages[page]);
                app.annotationDraft = Object.assign({}, editBase, Logic.geometryPatch(editBase, target), {
                    rect: target
                });
                return;
            }
            if (["ink", "square", "circle", "line", "arrow", "redact"].indexOf(gestureTool) >= 0) {
                draw(p);
                return;
            }
            if (gestureTool === "eraser") {
                app.eraseAlong(page, previousPoint, p);
                previousPoint = p;
                return;
            }
            const end = Logic.nearestCharacter(annotationLayer.textPage.chars, p.x, p.y,annotationLayer.textPage.selection_excluded_indices);
            if (gestureTool === "stamp" || gestureTool === "signature")
                return;
            if (start >= 0 && end >= 0)
                app.selection = {
                    page: page,
                    start: start,
                    end: end
                };
        }
        onReleased: function (mouse) {
            if (mouse.button !== Qt.LeftButton || gestureTool === "canceled" || gestureTool === "documentSelection")
                return;
            if(gestureOwner!==app.currentReader || gestureGeneration!==app.currentReader.documentGeneration){gestureTool="canceled";editBase=null;points=[];return;}
            if(gestureTool==="region") {
                if(!app.regionSelecting)return;
                const p=position(mouse);
                if(!p){app.cancelRegionSelection();return;}
                app.finishRegionSelection(page,{x:Math.min(firstPaperPoint.x,p.x),y:Math.min(firstPaperPoint.y,p.y),width:Math.abs(firstPaperPoint.x-p.x),height:Math.abs(firstPaperPoint.y-p.y)});
                return;
            }
            if (gestureTool === "move") {
                if (dragged && app.annotationDraft)
                    app.commitAnnotationGeometry(editBase.id, Logic.geometryPatch(editBase, app.annotationDraft.rect));
                else
                    app.annotationDraft = null;
                return;
            }
            if (["ink", "square", "circle", "line", "arrow", "redact"].indexOf(gestureTool) >= 0) {
                if (!dragged) {
                    app.annotationDraft = null;
                    app.redactionDraft = null;
                    return;
                }
                if (gestureTool === "redact") {
                    if (app.redactionDraft)
                        app.addRedaction(page, app.redactionDraft.rect);
                    app.redactionDraft = null;
                    return;
                }
                const entry = app.annotationDraft;
                if (entry && (gestureTool !== "ink" || points.length > 1))
                    app.pendingDraftRequestId = app.currentReader.submit("mark_create", {
                        entry: entry
                    });
                return;
            }
            if (gestureTool === "eraser") {
                app.eraseAlong(page, previousPoint, position(mouse));
                app.commitErase();
                return;
            }
            if (!dragged) {
                const p=position(mouse);
                if(!p)return;
                const scene = annotationLayer.mapToItem(null, mouse.x, mouse.y);
                app.pageClicked(page, p.x, p.y, scene.x, scene.y);
            } else
                app.selectionFinished();
        }
        onCanceled: {
            if(gestureTool==="documentSelection")return;
            if(gestureOwner!==app.currentReader || gestureGeneration!==app.currentReader.documentGeneration)return;
            app.cancelRegionSelection();
            app.annotationDraft = null;
            app.redactionDraft = null;
            app.cancelErase();
        }
        onDoubleClicked: function (mouse) {
            if (mouse.button !== Qt.LeftButton) return;
            const p=paperPosition(mouse);
            if(!p)return;
            const hit = app.annotationAt(page, p.x, p.y, false);
            if (hit) {
                app.selectAnnotation(hit);
                return;
            }
            if (!annotationLayer.readingPointerEnabled) return;
            gestureTool = "canceled";
            const hitWord = app.currentReader.selectionHit(page, p.x, p.y, false, true);
            if (hitWord.error) { app.operationStatus = hitWord.error; return; }
            if (!hitWord.ready) {
                app.currentReader.submit("text",{page:page});
                app.operationStatus=qsTr("Loading page text. Double-click again to select a word.");
                return;
            }
            if (!hitWord.range) { app.selection = null; return; }
            app.selection = {page:page, start:hitWord.range[0], end:hitWord.range[1]};
            app.selectionFinished();
        }
    Rectangle {
        visible:!!app.regionDraft && app.regionDraft.page===page
        x:app.regionDraft ? app.regionDraft.x*app.zoom : 0;y:app.regionDraft ? app.regionDraft.y*app.zoom : 0
        width:app.regionDraft ? app.regionDraft.width*app.zoom : 0;height:app.regionDraft ? app.regionDraft.height*app.zoom : 0
        color:app.colors.textSelectionBg;opacity:.65;border.color:app.colors.accent;border.width:2
    }
    }
    AnnotationHandles {
        focusTarget: pointer
        anchors.fill: parent
        app: annotationLayer.app
        page: annotationLayer.page
        paperMap: annotationLayer.paperMap
    }
    ContentPageLayer {anchors.fill:parent;app:annotationLayer.app;page:annotationLayer.page;paperMap:annotationLayer.paperMap;visible:app.secondaryRow==="edit" && app.canModifyPdf;z:20}
}
