import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import QtQuick.Window
import QtQml.Models
import LyraReader 1.0
import "ReaderLogic.js" as Logic

Page {
    id: root
    signal cancelContentGesture()
    objectName: "readerPane"
    required property var nativeWindow
    property bool commandActive: true
    property bool retiring: false
    function retireSurface() {
        retiring=true;contentReset.stop();positionTimer.stop();closeRetry.stop();
        ++positionRestoreEpoch;canvas.stopPaperZoomSettlement();
    }
    Timer {id:contentReset;interval:0;onTriggered:contentController.reset()}
    property var splitHost: null
    property bool compactPane: false
    property bool windowInputBlocked: false
    readonly property bool passwordPromptVisible: !!passwordDialog && passwordDialog.visible
    readonly property bool active: !!nativeWindow && nativeWindow.active
    readonly property var activeFocusItem: nativeWindow ? nativeWindow.activeFocusItem : null
    readonly property var screen: nativeWindow ? nativeWindow.screen : null
    visible: !!nativeWindow && nativeWindow.visible
    function closeAfterTabTransfer() {if(splitHost && splitHost.splitMode==="document"){if(root===splitHost.secondaryPane)splitHost.closeSplit();else splitHost.activatePane(splitHost.secondaryPane);}else close();}
    function startSystemMove() {return nativeWindow ? nativeWindow.startSystemMove() : false;}
    function close() { if(splitHost)splitHost.requestPaneClose(root);else if(nativeWindow)nativeWindow.close(); }
    Component.onCompleted: {
        if(session && !session.attachReaderSurface(root,nativeWindow))
            console.error("The reader surface could not attach to its owning window.");
    }
    title: currentReader.title === "LyraReader" ? "LyraReader" : currentReader.title + " — LyraReader"
    background: Rectangle { color: root.focusReadingMode ? theme.titlebarBg : theme.windowBg }
    padding: focusReadingMode && showFocusModeBorder ? 6 : 0
    readonly property bool showFocusModeBorder: session ? session.focusModeBorder : true
    onShowFocusModeBorderChanged: if(canvas && focusReadingMode) {
        canvas.prepareFocusLayout(true);canvas.viewportChanged();
    }
    function setFocusModeBorder(value) {
        if(splitHost)splitHost.prepareChromeLayout();
        else canvas.prepareFocusLayout(true);
        if(!session || !session.applyFocusModeBorder(value)) {
            operationStatus=qsTr("The Focus Mode border setting could not be saved.");return false;
        }
        return true;
    }
    function focusModeExitControl() {
        if(!focusReadingMode)return false;
        focusOverlay.focusExit();return true;
    }
    FocusModeOverlay {id:focusOverlay;parent:root;anchors.fill:parent;app:root}
    // Palette specification defaults to light; the user can opt into dark or system.
    required property var session
    readonly property var previewController: session ? session.preview : null
    readonly property var navigationHistory: navigationController.state.back || []
    readonly property var forwardHistory: navigationController.state.forward || []
    readonly property alias auxiliaryWindowOwner: auxiliaryOwner
    AuxiliaryWindowOwner {id:auxiliaryOwner;window:root.nativeWindow}
    readonly property bool canGoBack: navigationHistory.length > 0
    readonly property bool canGoForward: forwardHistory.length > 0
    NavigationController {id:navigationController;objectName:"navigationController";window:root.nativeWindow}
    function clearNavigation(){if(navigationController)navigationController.clear();}
    readonly property var currentReader: session ? session.activeReader : reader
    // Presentation only: preserve drawer contents, tool state and document drafts.
    property bool focusReadingMode: false
    property var readerDismissals:[]
    function trackReaderLayer(kind,shown) {
        const layers=readerDismissals.filter(layer=>kind==="row"?!layer.startsWith("row:"):layer!==kind);
        if(shown)layers.push(kind==="row"?"row:"+secondaryRow:kind);
        readerDismissals=layers;
    }
    function dismissLatestReaderLayer() {
        if(!readerDismissals.length)return false;
        const layer=readerDismissals[readerDismissals.length-1];
        if(layer==="search"){closeSearch();return true;}
        if(layer==="overview"){overviewVisible=false;focusReadingView();return true;}
        if(layer==="performance"){hidePerformancePanel();return true;}
        if(layer==="assistant"){showAiPanel(false);return true;}
        if(layer.startsWith("row:")) {
            if(secondaryRow==="annotate" || secondaryRow==="fill") {
                if(annotationTool!=="select" || fillTool.length || formToolActive || selectedAnnotation) {
                    cancelErase();annotationDraft=null;redactionDraft=null;clearFillTool();annotationTool="select";formToolActive=false;selectedAnnotation=null;
                    focusReadingView();return true;
                }
            } else if(secondaryRow==="edit") {
                if(contentController.gesture || contentController.tool!=="select") {
                    cancelContentGesture();contentController.gesture=null;contentController.tool="select";
                    focusReadingView();return true;
                }
                if(contentController.selected){contentController.selected=null;focusReadingView();return true;}
            }
            setSecondaryRow("");focusReadingView();return true;
        }
        return false;
    }
    // The reading pane also exposes PDF selectedText. Native editors have a cursor.
    readonly property bool readingTextInputActive: !!activeFocusItem
        && typeof activeFocusItem.cursorPosition === "number"
        && typeof activeFocusItem.selectedText !== "undefined"
        && (!focusReadingMode || (activeFocusItem.visible && activeFocusItem.enabled))
    readonly property bool effectiveOverviewVisible: overviewVisible && !focusReadingMode
    // The ordinary zoom belongs to the document. A temporary focus presentation
    // belongs to this pane and must not enter the document's saved view state.
    property var normalView: null
    property real chosenFocusPercent: 0
    readonly property string focusZoomKey: splitHost && splitHost.splitOpen
        ? "splitFocusZoomPercent" : "focusZoomPercent"
    function focusRecommendation() {
        const row = canvas.rows[canvas.pageRows[currentPage]];
        if (!row || !row.pages.length) return 0;
        const paperWidth = layoutMode === "Facing" ? currentReader.documentWidth : row.pages[0].width;
        return displayCalibration.focusPercent(paperWidth, row.bottom - row.top, width - 2 * padding);
    }
    function enterFocusZoom() {
        if (normalView || textViewVisible || !currentReader.pageCount || positionRestoring) return;
        const key = focusZoomKey;
        const saved = Number(session.preference(key, 0));
        const manual = Number.isFinite(saved) && saved >= 25 && saved <= 400;
        const percent = manual ? saved : focusRecommendation();
        if (!percent) return;
        normalView = { reader:currentReader, percent:zoomPercent, preset:fitPreset, fitting:fitting,
                       x:canvas.documentX(), key:key };
        fitting = false;
        canvas.changeZoom(percent / 100 * calibrationFactor, pageList.width / 2, 0);
    }
    function storeFocusZoom() {
        if (normalView && chosenFocusPercent && session)
            session.setPreference(normalView.key, chosenFocusPercent);
        chosenFocusPercent = 0;
    }
    function exitFocusZoom() {
        const original = normalView;
        storeFocusZoom();
        normalView = null;
        if (!original || original.reader !== currentReader || !currentReader.pageCount || positionRestoring) return;
        fitPreset = original.preset;
        fitting = original.fitting;
        canvas.changeZoom(original.percent / 100 * calibrationFactor, pageList.width / 2, 0, true);
    }
    function setFocusReadingMode(enabled) {
        if ((enabled && currentReader.pageCount === 0) || focusReadingMode === enabled) return;
        if (splitHost) splitHost.prepareChromeLayout(true);
        else if (canvas) canvas.prepareFocusLayout();
        const anchor = canvas.focusLayout;
        const original = normalView;
        const initialX = enabled ? canvas.documentX() : undefined;
        if (!enabled && original && anchor && anchor.anchor && original.anchor
                && original.reader === currentReader && original.revision === currentReader.data.document_revision
                && original.anchor.page === anchor.anchor.page && original.interaction === canvas.interactionEpoch
                && Math.abs(anchor.anchor.y - original.anchor.y) * zoom <= 0.51)
            anchor.anchor = original.anchor;
        focusReadingMode = enabled;
        readerBody.ensurePolished();
        readerColumns.ensurePolished();
        if (enabled) {
            enterFocusZoom();
            if (normalView && anchor) {
                normalView.x = initialX;
                normalView.anchor = anchor.anchor;
                normalView.interaction = canvas.interactionEpoch;
                normalView.revision = anchor.revision;
            }
        }
        else exitFocusZoom();
        if (anchor && anchor.reader === currentReader && !positionRestoring && !textViewVisible) {
            // Keep the pre-transition paper point until drawers finish sliding.
            anchor.interaction = canvas.interactionEpoch;
            anchor.x = enabled ? undefined : original ? original.x : undefined;
            canvas.restoreViewportAnchor(anchor.anchor, 0);
        }
        // Retained hidden focus scopes can consume Escape before window shortcuts.
        // Visible editors keep ownership; only hidden/disabled chrome yields focus.
        Qt.callLater(function() {
            if (root.focusReadingMode !== enabled) return;
            const item=root.activeFocusItem;
            if (item && (!item.visible || !item.enabled)) root.focusReadingView();
        });
    }
    function toggleFocusReadingMode() { setFocusReadingMode(!focusReadingMode); }
    function toggleSidebar() {
        setFocusReadingMode(false);
        if (overviewVisible) {
            overviewVisible = false;
            sidebarVisible = true;
        } else sidebarVisible = !sidebarVisible;
    }
    function focusPageNumber() {
        if (!currentReader.pageCount) return;
        setFocusReadingMode(false);
        Qt.callLater(pageHud.editPage);
    }
    readonly property var signatureStatus: currentReader.data.signature_status || {}
    readonly property bool originalReadOnly: !!signatureStatus.signed
    readonly property bool xfaReadOnly: !!(currentReader.data.xfa_status || {}).is_xfa
    readonly property string readOnlyReason: (currentReader.data.xfa_status || {}).read_only_reason || signatureStatus.read_only_reason || ""
    readonly property bool canModifyPdf: currentReader.pageCount > 0 && !xfaReadOnly
    function blockXfaWrite() {
        if (!xfaReadOnly) return false;
        operationStatus=readOnlyReason;
        return true;
    }
    onXfaReadOnlyChanged: if (xfaReadOnly) {
        cancelErase();
        annotationTool="select";
        annotationToolsVisible=false;
        formToolActive=false;
        selectedAnnotation=null;
        setSecondaryRow("",true);
    }
    readonly property var colors: theme
    readonly property var pageList: canvas.view
    readonly property var documentCanvas:canvas
    readonly property var annotationNotePaper:canvas.annotationNotePaper
    readonly property var regionPaper:aiRegionCard
    readonly property alias regionCommands: regionNotes
    property string appearance: session ? session.preference("appearance", "light") : "light"
    property bool reduceMotion: session ? session.reduceMotion : false
    WindowGeometryActivity { id: geometryActivity; window: root.nativeWindow }
    readonly property bool windowGeometryChanging: geometryActivity.active
    property string sidebarTab: "thumbnails"
    property string aiPanelMode:"assistant"
    property bool aiPanelVisible: false
    property bool performancePanelVisible: false
    readonly property bool rightDrawerVisible: performancePanelVisible || (aiPanelVisible && !assistantDetached)
    function hidePerformancePanel() {
        performancePanelVisible = false;
        focusReadingView();
    }
    function showPerformancePanel() {
        if (!currentReader.pageCount || retiring) return;
        if (placedTextController.deferAction(function() { root.showPerformancePanel(); })) return;
        if (secondaryRow === "edit" && contentController.deferAction({kind:"performance"})) return;
        if (!assistantDetached && aiPanelVisible && assistantNeedsVisibleUi) {
            operationStatus = qsTr("Finish the current Lyra review before opening Performance.");
            return;
        }
        setFocusReadingMode(false);
        if (secondaryRow === "edit" || secondaryRow === "fill") setSecondaryRow("", true);
        if (!assistantDetached && aiPanelVisible) showAiPanel(false);
        overviewVisible = false;
        if (width < 1200) searchVisible = false;
        performancePanelVisible = true;
    }
    onPerformancePanelVisibleChanged: {
        trackReaderLayer("performance", performancePanelVisible);
        if (performancePanelVisible) aiDrawer.showPerformance = true;
    }
    property bool assistantDetached: false
    property bool assistantRelocating: false
    readonly property alias assistantSurface: aiPanelContents
    readonly property var assistantHome: aiDock.contentItem
    // A layout close must keep an owned summary/review reachable instead of hiding
    // the UI whose visibility is part of its existing approval contract.
    readonly property bool assistantNeedsVisibleUi: !!summaryWorkflow.pending || !!aiContent.reviewTicket
        || !!aiTaskReview.ticket || (!!aiContent.summaryIntentOwner && !!aiContent.summaryIntentOwner.documentReading.summary_owner)
    // Qt can report both the reader and its non-modal Settings dialog active.
    // Only the actual keyboard owner should get shortcuts, including F11 when a
    // compositor keeps focus on the fullscreen reader after opening Settings.
    readonly property bool readerKeyboardEnabled: commandActive && !windowInputBlocked
        && !(splitHost && splitHost.sharedDocumentChrome && splitHost.readerPane.tabCommands.linkOpen)
        && (!passwordDialog || !passwordDialog.visible) && navigationController.keyboardFocus
        && !pageContext.visible
    // Action equivalents keep their menu hints; direct reader keys yield to popup navigation.
    readonly property bool documentKeysEnabled: readerKeyboardEnabled && !readerChrome.menuOpen && !secondaryTools.menuOpen && !appMenuOpen && !aiContent.taskMenuOpen
    // Only search navigation may run in a text field, and only in the search field itself.
    readonly property bool readerDialogVisible: aboutLyra.visible || fileDialog.visible || passwordDialog.visible || !!aiTaskReview.ticket
        || dialogs.tabTransferDialogVisible || aiContent.tabTransferDialogVisible || contentController.tabTransferDialogVisible
        || fillTools.tabTransferDialogVisible || pageExports.visible || pageExports.tabTransferDialogVisible
        || regionNotes.tabTransferDialogVisible || redactionReview.visible || documentReadingPopup.visible
    readonly property bool readerAccelerators: readerKeyboardEnabled && !readingTextInputActive
        && !readerDialogVisible && !dialogs.selectionMenu.visible
    readonly property bool matchKeysEnabled: documentKeysEnabled && !readerDialogVisible && searchVisible
        && searchResults.length > 0 && (!readingTextInputActive
            || (activeFocusItem === findSearchField() && !activeFocusItem.inputMethodComposing))
    readonly property bool readerPageNavigationEnabled: documentKeysEnabled && readerAccelerators && !textViewVisible
    property bool regionSelecting: false
    property var regionDraft: null
    readonly property string regionSelectionHint: qsTr("Drag an area of the page to ask about it. Escape cancels.")
    function cancelRegionSelection() {
        regionSelecting=false;
        regionDraft=null;
        if(operationStatus===regionSelectionHint)operationStatus="";
    }
    function armRegion(force) {
        if(placedTextController.deferAction(function(){root.armRegion(force);}))return;
        if(!force && secondaryRow==="edit" && contentController.deferAction({kind:"region"}))return;
        if(!currentReader.pageCount || currentReader.loading || currentReader.pendingCommands || currentReader.aiState.running)return;
        setSecondaryRow("lyra",true);
        aiRegionCard.close();cancelErase();clearFillTool();annotationTool="select";selection=null;selectedAnnotation=null;
        overviewVisible=false;textViewVisible=false;regionDraft=null;regionSelecting=true;
        operationStatus=regionSelectionHint;
    }
    function openRegionTool() {
        if(regionSelecting){cancelRegionSelection();return;}
        if(currentReader.aiRegion.image_png || currentReader.aiRegion.loading || currentReader.aiRegion.error){aiRegionCard.open();return;}
        armRegion();
    }
    function finishRegionSelection(page,rect) {
        if(!regionSelecting)return;
        cancelRegionSelection();
        if(currentReader.captureAiRegion(page,rect,zoom) || currentReader.aiRegion.error){operationStatus="";aiRegionCard.open();}
        else operationStatus=qsTr("The document is busy or changed. Select the area again when it is ready.");
    }
    AiRegionCard {id:aiRegionCard;app:root}
    DocumentReading {id:documentReadingPopup;app:root}
    AiPrereadingWorkflow {id:prereadingWorkflow;app:root}
    AiSummaryWorkflow {id:summaryWorkflow;app:root}
    function summaryTaskIsApproved(owner){return summaryWorkflow.owns(owner) && summaryWorkflow.current(summaryWorkflow.pending);}
    function cancelApprovedSummary(owner){summaryWorkflow.cancel(owner);}
    function abandonSummaryApproval(owner,plan) {
        if(!plan || !plan.summary_review)return;
        summaryWorkflow.cancel(owner,plan.summary_review);
        if(owner && owner.ownsDocumentSummary(plan))owner.cancelDocumentSummaryReview(plan);
    }
    signal aiTaskReviewCancelled(var ticket)
    AiTaskReviewWindow {id:aiTaskReview;app:root;onCancelled:function(ticket){
        if(ticket.reader && ticket.plan && ticket.plan.summary_review)ticket.reader.cancelDocumentSummaryReview(ticket.plan);
        root.aiTaskReviewCancelled(ticket);
    }}
    function openDocumentReading(){if(currentReader.documentReading.summary_owner){operationStatus=aiTaskBusyMessage(currentReader);return;}prereadingWorkflow.cancel();documentReadingPopup.gateMode=false;aiRegionCard.close();regionNotes.close();documentReadingPopup.open();}
    function requestAiTaskFromUi(owner,kind,valid,resume){return prereadingWorkflow.begin(owner,kind,valid,resume);}
    function aiTaskUiAvailable(){return visible && !closeApproved && !closeOperation && closingTab===-2 && !dialogs.closePromptVisible;}
    function showPrereadingChoice(owner,automatic){documentReadingPopup.openForGate(owner,automatic);}
    function hidePrereadingChoice(owner){if(documentReadingPopup.owner===owner && documentReadingPopup.gateMode)documentReadingPopup.close();}
    function adoptPrereadingPreview(owner){prereadingWorkflow.adopt(owner);}
    function skipPrereadingIntent(owner){return prereadingWorkflow.skip(owner);}
    function cancelPrereadingIntent(){prereadingWorkflow.cancel();}
    function prereadingMayStart(owner){return prereadingWorkflow.mayStart(owner);}
    function aiTaskBusyMessage(owner) {
        return owner && owner.documentReading.summary_owner
            ? qsTr("Document analysis is in progress. Continue when Lyra AI is ready.")
            : qsTr("Document prereading is in progress. Continue when Lyra AI is ready.");
    }
    function foregroundAiIsReady(owner,plan) {
        if(!owner || !session)return false;
        if(plan && owner.ownsDocumentSummary(plan))return true;
        const state=owner.documentReading;
        const gate=session.prereadingGate("never",state.phase || "idle",!!state.ready,"note");
        return !!gate.valid && gate.decision==="ready";
    }
    function openRegionNotes(){if(currentReader.pageCount>0){aiRegionCard.close();showAiPanelMode(true,"regions");}}
    function openReadingNotes(){if(currentReader.pageCount>0){aiRegionCard.close();showAiPanelMode(true,"notes");}}
    function showReadingNotice(message, owner) {
        if (owner === currentReader) aiContent.showNotice(message);
    }
    readonly property alias aiSourceHighlight: readingSourceHighlight.state
    ReadingSourceHighlight {
        id: readingSourceHighlight
        objectName: "readingSourceHighlight"
        reader: root.currentReader
        onFailed: function(message) { aiContent.locateContext = null; root.showReadingNotice(message, root.currentReader); }
        onRevealed: function(page, y) {
            aiContent.locateContext = null;
            if (root.positionRestoring) { clear(); root.readingSourceReady(); return; }
            root.navigate(page, y);
            const rects = state.rects || [];
            if (!root.textViewVisible && rects.length) canvas.revealPageRegion(page, rects[0].x, rects[0].width);
            root.operationStatus = rects.length
                ? qsTr("Source highlighted on page %1; it fades and is not saved.").arg(page + 1)
                : qsTr("Jumped to page %1. The source region has no text geometry.").arg(page + 1);
        }
    }
    function readingSourceReady() {
        if (!positionRestoring) return true;
        operationStatus = qsTr("The reading position is still restoring. Try Locate again when it is ready.");
        return false;
    }
    function locateReadingSource(page, text) {
        if (!readingSourceReady()) return false;
        readingSourceHighlight.locate(page, text);
        return true;
    }
    function cancelReadingSourceLookup() { readingSourceHighlight.cancelLookup(); }
    function revealReadingSource(page, rects) {
        if (readingSourceReady()) readingSourceHighlight.show(page, rects);
    }
    function openSavedReadingNote(id) {
        showAiPanel(true);
        if (aiPanelVisible && aiPanelMode === "assistant") aiContent.openSavedNote(id);
    }
    function prepareSplitLayout() {saveReadingPosition();canvas.prepareFocusLayout(true);}
    function focusReadingView() {
        if(!commandActive)return;
        if(currentReader.pageCount>0) {
            const frame=!effectiveOverviewVisible && !textViewVisible ? canvas.pageFrame(currentPage,canvas.placementEpoch) : null;
            const target=effectiveOverviewVisible ? overviewContent.focusTarget : textViewVisible ? accessibleTextView.focusTarget : frame && frame.focusTarget ? frame.focusTarget : pageList;
            if(target)target.forceActiveFocus();
        } else contentItem.forceActiveFocus();
    }
    function returnFocusFromAiPanel() {
        let item=activeFocusItem;
        while (item) {
            if (item===aiDock) {
                focusReadingView();
                return;
            }
            item=item.parent;
        }
    }
    function syncAssistantDrawer() {
        const inDrawer = aiPanelVisible && !assistantDetached;
        if (inDrawer) {
            performancePanelVisible = false;
            aiDrawer.showPerformance = false;
        }
        trackReaderLayer("assistant", inDrawer);
    }
    onAssistantDetachedChanged: syncAssistantDrawer()
    onAiPanelVisibleChanged: {
        syncAssistantDrawer();
        if (!aiPanelVisible) {
        if(assistantDetached && !assistantRelocating && splitHost) {
            splitHost.closeLyraSplit(false);
            aiContent.handleHidden();savedNotes.reset();
        }
        returnFocusFromAiPanel();
        }
    }
    // Restore and the first fit use settled chrome geometry, independently of
    // animation frames. User-initiated panel toggles animate after restoration.
    readonly property bool immediatePanelLayout: reduceMotion || positionRestoring || windowGeometryChanging || (!!splitHost && splitHost.splitLayoutChanging)
    readonly property bool sidePanelMotionActive: leftDrawer.moving || editDrawer.moving || fillDrawer.moving || searchDrawer.moving || aiDrawer.moving
    function toggleAiWorkspace(value) {
        const notes = value === "notes";
        const selected = aiPanelVisible && (notes ? aiPanelMode === "notes" : aiPanelMode === "assistant"
            && ((currentReader.aiState.input || {}).view || "summary") === value);
        if (selected) showAiPanelMode(false, notes ? "notes" : "assistant");
        else if (notes) openReadingNotes();
        else openAiWorkspace(value);
    }
    property real aiPanelWidth: session ? Number(session.preference("aiPanelWidth", 360)) : 360
    function openAiWorkspace(value) {
        currentReader.setAiInput("view",value);
        showAiPanel(true);
    }
    readonly property var translationSelectionContext: {
        const reader=currentReader,range=selection;
        if(!reader || !range || crossPageSelection(range))return null;
        // Published target ranges and cache metadata come from Rust. This binding only
        // resolves the native action and never refreshes a connection or creates a plan.
        const state=reader.translationState,overlays=reader.translationOverlays,text=reader.textPages;
        const generation=reader.documentGeneration,loading=reader.loading;
        const input=reader.aiState.input || {};
        const accounts=session ? session.chatGptAccounts : null;
        const language=input.language===undefined ? state.default_language || "" : String(input.language);
        const model=accounts && accounts.useForSelection ? accounts.model : aiSettings.model || "";
        const action=reader.translationSelectionAction(range.page,range.start,range.end,language,String(model));
        if(action.kind===ReaderController.NoTranslationAction)return null;
        const source={page:range.page,start:Math.min(range.start,range.end),end:Math.max(range.start,range.end)};
        const local=action.kind===ReaderController.ShowTranslationOriginal || action.kind===ReaderController.ShowCachedTranslation;
        const cancel=action.kind===ReaderController.CancelSelectionTranslation;
        const enabled=local || cancel || (!reader.pendingCommands && !reader.aiState.running);
        return {reader:reader,generation:generation,source:source,kind:action.kind,ids:action.ids,enabled:enabled,
            signature:JSON.stringify([generation,source,action.kind,action.ids,String(language),String(model),state.prompt_version,
                cancel || action.kind===ReaderController.RetrySelectionTranslation ? state.token : ""])};
    }
    readonly property string translationSelectionTitle: {
        const value=translationSelectionContext;
        if(!value)return qsTr("Translate");
        if(value.kind===ReaderController.ShowTranslationOriginal)return qsTr("Show original");
        if(value.kind===ReaderController.CancelSelectionTranslation)return qsTr("Cancel Translation");
        if(value.kind===ReaderController.RetrySelectionTranslation)return qsTr("Retry Translation");
        return qsTr("Translate");
    }
    function performTranslationAction(context) {
        if(crossPageSelection(selection)) {
            const text=selectedTextResult();if(text.error!==undefined){operationStatus=text.error;return false;}
            currentReader.setAiInput("inplace",false);currentReader.setAiInput("translationScope","selection");
            openAiWorkspace("translation");aiContent.prepareFromUi();return true;
        }
        const live=translationSelectionContext;
        if(!context)context=live;
        if(!context || !live || context.reader!==currentReader || context.generation!==live.generation
                || context.signature!==live.signature || !live.enabled)return false;
        const reader=context.reader,kind=context.kind;
        if(kind===ReaderController.ShowTranslationOriginal || kind===ReaderController.ShowCachedTranslation)
            return reader.setTranslationOriginal(context.ids,kind===ReaderController.ShowTranslationOriginal,context.generation);
        if(kind===ReaderController.CancelSelectionTranslation) {
            let cancelled=false;
            for(const id of context.ids) {
                if(reader!==currentReader || context.generation!==reader.documentGeneration)return cancelled;
                if(reader.cancelTranslation(id))cancelled=true;
            }
            return cancelled;
        }
        return previewSelectionTranslation(context.reader,context.generation,
            kind===ReaderController.RetrySelectionTranslation ? context.ids : []);
    }
    function previewSelectionTranslation(reader,generation,retryIds) {
        if(reader!==currentReader || generation!==reader.documentGeneration || reader.loading
                || reader.pendingCommands || reader.aiState.running || !selection)return false;
        const range=selection;
        const current=function(){return reader===currentReader && generation===reader.documentGeneration && !reader.loading
            && selection && selection.page===range.page && selection.start===range.start && selection.end===range.end;};
        reader.setAiInput("action",3);if(!current())return false;
        reader.setAiInput("translationScope","selection");if(!current())return false;
        reader.setAiInput("inplace",true);if(!current())return false;
        openAiWorkspace("translation");
        if(!current() || !aiPanelVisible || aiPanelMode!=="assistant")return false;
        if(retryIds.length)return aiContent.prepareInplaceRetry(retryIds);
        aiContent.prepareFromUi();return true;
    }
    function previewTranslationRetry(reader,generation,id) {
        if(reader!==currentReader || generation!==reader.documentGeneration || reader.loading
                || reader.pendingCommands || reader.aiState.running)return false;
        const row=(reader.translationState.rows || []).find(function(value){return value.id===id && value.state==="failed";});
        if(!row)return false;
        const source=row.target;
        selection={page:source.page,start:source.start,end:source.end};
        return previewSelectionTranslation(reader,generation,[id]);
    }
    function finishReadingNoteInput() { savedNotes.finishInput(); aiContent.finishReadingNoteInput(); }
    function showAiPanel(show) {showAiPanelMode(show,"assistant");}
    function showAiPanelMode(show,mode) {
        const panelMode=mode==="notes" || mode==="regions" ? mode : "assistant";
        if (placedTextController.deferAction(function(){root.showAiPanelMode(show,panelMode);})) return;
        if (show && secondaryRow==="edit" && contentController.deferAction({kind:"assistant",value:true,mode:panelMode})) return;
        finishReadingNoteInput();
        if (show) {
            setFocusReadingMode(false);
            if (secondaryRow==="edit" || secondaryRow==="fill") setSecondaryRow("",true);
            overviewVisible=false;
            aiPanelMode=panelMode;
        }
        aiPanelVisible = show;
        if (show && !assistantDetached && !assistantRelocating && width < 1200) searchVisible = false;
    }
    onSearchVisibleChanged: {
        trackReaderLayer("search",searchVisible);
        if (searchVisible && width < 1200) {
            performancePanelVisible = false;
            if (!assistantDetached) aiPanelVisible = false;
        }
    }
    onWidthChanged: if (width < 1200 && rightDrawerVisible && searchVisible) searchVisible = false
    function resizeAiPanel(value, save) {
        aiPanelWidth = Math.max(280, Math.min(520, value));
        if (save && session) session.setPreference("aiPanelWidth", aiPanelWidth);
    }
    property string secondaryRow: ""
    property alias contentEditor: contentController
    property alias externalDocumentReload: externalReload
    property var externalReloadPosition: null
    ExternalDocumentReload {id:externalReload;app:root;dialogs:dialogs}
    function saveExternalDocumentVersion() {
        if(placedTextController.deferAction(function(){root.saveExternalDocumentVersion();}))return;
        if(contentController.deferAction({kind:"externalCopy"}))return;
        externalReload.prepareCopy();
    }
    readonly property var placedTextEditor: placedTextController
    readonly property var fillTools: secondaryTools.fillTools
    property string fillTool: ""
    property string fillText: "Text"
    property int fillFontSize: 14
    property string fillDateFormat: "medium"
    property int fillDateRotation: 0
    property var fillDateGeneration: null
    property var formattedFillDate: ({})
    onFillDateFormatChanged: if (fillTool === "date") refreshFillDate()
    property string fillImageSize: "medium"
    property color fillColor: theme.documentInk
    readonly property bool editInspectorVisible: currentReader.pageCount>0 && secondaryRow==="edit" && (contentController.tool!=="select" || contentController.inlineEditing || (contentController.hasDraft && !contentController.pending) || (!!contentController.selected && contentController.selected.kind!=="text"))
    readonly property bool fillInspectorVisible: currentReader.pageCount>0 && secondaryRow==="fill" && fillTool.length>0
    property string previousSecondaryRow:""
    onSecondaryRowChanged: {
        const leftLyra=previousSecondaryRow==="lyra" && secondaryRow!=="lyra";
        previousSecondaryRow=secondaryRow;
        if(leftLyra)aiPanelVisible=false;
        if(secondaryRow!=="lyra"){
            cancelRegionSelection();
            if(secondaryRow.length)aiRegionCard.close();
        }
        annotationToolsVisible=secondaryRow==="annotate";
        if (secondaryRow!=="fill") {clearFillTool();formToolActive=false;}
        if (secondaryRow==="edit" || secondaryRow==="fill") {
            aiPanelVisible=false;
            performancePanelVisible=false;
        }
        if (secondaryRow!=="annotate" && secondaryRow!=="fill") {cancelErase();annotationTool="select";}
        if (secondaryRow==="edit") {overviewVisible=false;textViewVisible=false;contentController.reload();}
        else if (secondaryRow==="fill") currentReader.submit("forms");
        trackReaderLayer("row",secondaryRow.length>0);
    }
    function toggleSecondaryRow(value) {setFocusReadingMode(false);setSecondaryRow(secondaryRow===value && !overviewVisible ? "" : value);}
    function setSecondaryRow(value,force) {
        if(placedTextController.waitingForCreation)placedTextController.suppressPendingEditor();
        if (placedTextController.deferAction(function(){root.setSecondaryRow(value,force);})) return;
        if (!force && secondaryRow==="edit" && contentController.deferAction({kind:"row",value:value})) return;
        if (value.length && !currentReader.pageCount) return;
        if (["annotate","edit","fill"].indexOf(value)>=0 && blockXfaWrite()) return;
        dialogs.flushAnnotation();
        if(value.length){overviewVisible=false;textViewVisible=false;dialogs.annotationDialog.close();}
        secondaryRow=value;
        if (value!=="edit") {contentController.tool="select";contentController.selected=null;contentController.inlineEditing=false;contentController.gesture=null;}
    }
    function selectReaderTab(index,force) {
        if (!session || !Number.isInteger(index) || index<0 || index>=session.tabs.length) return;
        const target=session.tabs[index].reader;
        if(placedTextController.deferAction(function(){root.selectReaderTab(root.readerIndex(target),force);}))return;
        if (!force && secondaryRow==="edit" && contentController.deferAction({kind:"tab",reader:session.tabs[index].reader})) return;
        session.selectTab(index);
    }
    function showHome(force) {
        if(!session || session.tabTransferInProgress || !currentReader.pageCount)return;
        if(placedTextController.deferAction(function(){root.showHome(force);}))return;
        if(!force && secondaryRow==="edit" && contentController.deferAction({kind:"home"}))return;
        fileDialog.close();
        session.showHome();
        if(session.activeIndex!==-1)return;
        setSecondaryRow("",true);
        aiPanelVisible=false;performancePanelVisible=false;overviewVisible=false;textViewVisible=false;
        closeSearch();
    }
    signal tabReorderFinished(var owner)
    signal cancelTabReorder()
    function reorderReaderTab(owner,before,force) {
        if(!session || readerIndex(owner)<0 || (before && readerIndex(before)<0))return;
        if(!force && owner!==currentReader && secondaryRow==="edit" && contentController.deferAction({kind:"reorder",reader:owner,before:before}))return;
        if(session.moveTab(owner,before))tabReorderFinished(owner);
    }
    function showOverview(force) {
        if(placedTextController.deferAction(function(){root.showOverview(force);}))return;
        if(placedTextController.waitingForCreation)placedTextController.suppressPendingEditor();
        if (!force && secondaryRow==="edit" && contentController.deferAction({kind:"overview"})) return;
        overviewVisible=!overviewVisible;
    }
    function clearFillTool() {fillTool="";fillDateGeneration=null;pendingStampStyle="";pendingSignatureImage=null;pendingDrawnSignature=null;annotationTool="select";}
    function refreshFillDate() {
        const result=currentReader.formattedDate(fillDateFormat,"","");
        if(result.error){operationStatus=result.error;return false;}
        formattedFillDate=result;fillText=result.text;return true;
    }
    function setFillTool(value) {
        if(placedTextController.waitingForCreation || (placedTextController.active && !placedTextController.current)) {
            operationStatus=qsTr("Wait for the pending placed-text edit to finish.");return;
        }
        if(placedTextController.deferAction(function(){root.setFillTool(value);}))return;
        if (blockXfaWrite()) return;
        if (secondaryRow!=="fill") setSecondaryRow("fill");
        if (secondaryRow!=="fill") return;
        const next=fillTool===value ? "" : value;
        clearFillTool();fillTool=next;
        if (["text","date","check","cross"].indexOf(next)>=0) {
            annotationTool="textBox";
            if(next==="date") {
                fillDateGeneration=currentReader.documentGeneration;
                if(!refreshFillDate()){clearFillTool();return;}
            } else fillText=next==="check" ? "✓" : next==="cross" ? "✕" : qsTr("Text");
        }
        setTextViewEnabled(false);overviewVisible=false;
    }
    function fillColour() {return "#"+Logic.hex(fillColor.r*255)+Logic.hex(fillColor.g*255)+Logic.hex(fillColor.b*255)+Logic.hex(fillColor.a*255);}
    ContentEditing {id:contentController;app:root}
    PlacedTextEditing {id:placedTextController;app:root}
    property bool annotationToolsVisible: false
    onAnnotationToolsVisibleChanged: {
        if(annotationToolsVisible && secondaryRow!=="annotate")secondaryRow="annotate";
        else if(!annotationToolsVisible && secondaryRow==="annotate")secondaryRow="";
    }
    property bool overviewVisible: false
    property bool textViewVisible: false
    readonly property real textViewZoom: accessibleTextView.textSize / 16
    onOverviewVisibleChanged: {if(overviewVisible) {aiRegionCard.close();textViewVisible=false;}trackReaderLayer("overview",overviewVisible);}
    onTextViewVisibleChanged:if(textViewVisible)aiRegionCard.close()
    function setTextViewEnabled(show) {
        if(placedTextController.deferAction(function(){root.setTextViewEnabled(show);}))return;
        if(show && placedTextController.waitingForCreation)placedTextController.suppressPendingEditor();
        if (show && secondaryRow==="edit" && contentController.deferAction({kind:"textView",value:show})) return;
        const returningToPage = textViewVisible && !show;
        const page = currentPage;
        textViewVisible = show;
        if (show) {
            overviewVisible = false;
            annotationToolsVisible = false;
            formToolActive = false;
            selection = null;
        }
        if (returningToPage)
            Qt.callLater(function () {
                root.navigate(page);
            });
    }
    property bool formToolActive: false
    property string annotationTool: "select"
    property string pendingStampStyle: ""
    property var pendingSignatureImage: null
    property var pendingDrawnSignature: null
    property var pendingDrawnGeneration: null
    onAnnotationToolChanged: {
        if(deferredSelectionMarkup && deferredSelectionMarkup.kind!==annotationTool)deferredSelectionMarkup=null;
        if (annotationTool !== "eraser")
            cancelErase();
        if (annotationTool !== "stamp")
            pendingStampStyle = "";
        if (annotationTool !== "signature") {
            pendingSignatureImage = null;
            pendingDrawnSignature = null;
        }
    }
    property string layoutMode: "Continuous"
    // Independent of the single/facing layout and of the neighbouring pane.
    property bool continuousScrolling: true
    function setContinuousScrolling(enabled) {
        if (continuousScrolling === enabled || !currentReader.pageCount) return;
        canvas.setContinuousScrolling(enabled);
    }
    function turnPage(forward) {
        if (continuousScrolling || effectiveOverviewVisible) navigate(currentPage + (forward ? 1 : -1));
        else canvas.turnScreen(forward, true);
    }
    function choosePageLayout(mode) {
        overviewVisible = false;
        if (layoutMode !== mode) setPageLayout(mode);
    }
    property real pageGap: 12
    property var selection: null
    property var deferredSelectionMarkup: null
    property var selectionOwner: null
    property bool selectionPointerPending: false
    function selectionEndpoints(range) {
        if(!range)return null;
        return {anchorPage:range.anchorPage===undefined ? range.page : range.anchorPage,
            anchorIndex:range.anchorIndex===undefined ? range.start : range.anchorIndex,
            endPage:range.endPage===undefined ? range.page : range.endPage,
            endIndex:range.endIndex===undefined ? range.end : range.endIndex};
    }
    function selectionKey(range) {return JSON.stringify(selectionEndpoints(range));}
    function selectionCoverageKey(range) {
        const e=selectionEndpoints(range);if(!e)return "";
        return JSON.stringify(e.anchorPage<e.endPage || (e.anchorPage===e.endPage && e.anchorIndex<=e.endIndex)
            ? [e.anchorPage,e.anchorIndex,e.endPage,e.endIndex] : [e.endPage,e.endIndex,e.anchorPage,e.anchorIndex]);
    }
    function crossPageSelection(range) {
        const endpoints=selectionEndpoints(range);
        return endpoints && endpoints.anchorPage!==endpoints.endPage;
    }
    readonly property var documentSelectionState: currentReader ? currentReader.documentSelection : ({})
    function resolvedDocumentSelection(range) {
        const state=documentSelectionState,request=state.request,e=selectionEndpoints(range);
        return request && e && selectionCoverageKey(range)===selectionCoverageKey({anchorPage:request.anchor_page,
            anchorIndex:request.anchor_index,endPage:request.end_page,endIndex:request.end_index}) ? state : null;
    }
    function selectionFragment(page) {
        if(!selection)return null;
        if(!crossPageSelection(selection))return selection.page===page ? selection : null;
        const state=resolvedDocumentSelection(selection);
        if(!state || state.pending || state.error)return null;
        const fragment=(state.selection.fragments || []).find(function(f){return f.page===page;});
        const geometry=(state.geometry || []).find(function(f){return f.page===page;});
        return fragment && geometry ? Object.assign({},fragment,{rects:geometry.rects.map(function(r){
            return {x:r.x_pt,y:r.y_pt,width:r.width_pt,height:r.height_pt};
        })}) : null;
    }
    onSelectionChanged: {
        if(deferredSelectionMarkup && deferredSelectionMarkup.key!==selectionKey(selection))deferredSelectionMarkup=null;
        if(selectionOwner && selectionOwner!==currentReader)selectionOwner.clearDocumentSelection();
        selectionOwner=currentReader;
        if(!currentReader)return;
        if(crossPageSelection(selection)) {
            const e=selectionEndpoints(selection);
            currentReader.requestDocumentSelection(e.anchorPage,e.anchorIndex,e.endPage,e.endIndex);
        } else currentReader.clearDocumentSelection();
    }

    property string searchQuery: ""
    property var searchResults: []
    property int searchIndex: -1
    property bool searchVisible: false
    readonly property var activeSearchHit: searchIndex >= 0 && searchIndex < searchResults.length ? searchResults[searchIndex] : null
    readonly property var markState: currentReader.data.marks || {
        annotations: [],
        // The raw annotations command retains PDF subtype DTOs. Only marks supplies the
        // shared canvas projection (rect, cache kind, artwork); wait for that snapshot.
        file_annotations: [],
        bookmarks: []
    }
    readonly property var bookmarks: markState.bookmarks || []
    readonly property var annotations: (markState.annotations || []).map(function (a) {
        return Logic.normalized(a, false);
    }).concat((markState.file_annotations || []).map(function (a) {
        return Logic.normalized(a, true);
    }))
    readonly property var annotationThreads: Logic.annotationThreads(annotations)
    property var noteMarkerLayouts: ({})
    property string selectedSidebarAnnotationID: ""
    function activateAnnotationPassage(row,owner,epoch) {
        if(!row || !row.annotation || owner!==currentReader || epoch!==owner.documentGeneration)return;
        const reader=currentReader,generation=reader.documentGeneration;
        if(placedTextController.deferAction(function(){if(reader===currentReader && generation===reader.documentGeneration)root.activateAnnotationPassage(row,owner,epoch);}))return;
        const annotation=annotations.find(function(a){return a.id===row.annotation.id && !!a.foreign===!!row.annotation.foreign;});if(!annotation)return;
        dialogs.flushAnnotation();if(reader!==currentReader || generation!==reader.documentGeneration)return;
        annotationNotePaper.close();selectedAnnotation=annotation;selectedSidebarAnnotationID=annotation.id;
        selection=!annotation.foreign && !annotation.fileQuads && annotation.start>=0 && annotation.end>=annotation.start ? {page:annotation.page,start:annotation.start,end:annotation.end} : null;
        navigate(annotation.page,annotation.rect ? annotation.rect.y : 0);
    }
    function openSidebarPassageNote(row,owner,epoch) {
        if(!row || !row.annotation || owner!==currentReader || epoch!==owner.documentGeneration)return;
        const reader=currentReader,generation=reader.documentGeneration;
        if(placedTextController.deferAction(function(){if(reader===currentReader && generation===reader.documentGeneration)root.openSidebarPassageNote(row,owner,epoch);}))return;
        const annotation=annotations.find(function(a){return a.id===row.annotation.id && !!a.foreign===!!row.annotation.foreign;});if(!annotation)return;
        dialogs.flushAnnotation();if(reader!==currentReader || generation!==reader.documentGeneration)return;
        dialogs.annotationDialog.close();selectedSidebarAnnotationID=annotation.id;annotationNotePaper.openNote(annotation,false,true);
    }
    function activateAnnotationThreadRow(row) {
        if(!row || !row.annotation)return;
        const source=currentReader,generation=source.documentGeneration;
        if(placedTextController.deferAction(function(){if(currentReader===source && source.documentGeneration===generation)root.activateAnnotationThreadRow(row);}))return;
        const annotation=annotations.find(function(a){return a.id===row.annotation.id;});
        if(!annotation)return;
        if(!annotation.is_reply){selectAnnotation(annotation);return;}
        const currentRow=annotationThreads.rows.find(function(r){return r.annotation.id===annotation.id;});
        if(!currentRow)return;
        dialogs.flushAnnotation();annotationNotePaper.close();dialogs.annotationDialog.close();
        const target=annotations.find(function(a){return a.id===currentRow.rootID;}) || annotation;
        selectedAnnotation=null;selection=null;selectedSidebarAnnotationID=annotation.id;
        navigate(target.page,target.rect ? target.rect.y : 0);
        if(currentRow.orphanReason)operationStatus=currentRow.orphanReason;
    }
    function publishNoteMarkers(layer, page, owner, generation, markers) {
        if(owner!==currentReader || generation!==owner.documentGeneration)return;
        const next=Object.assign({},noteMarkerLayouts);
        next[page]={layer:layer,owner:owner,generation:generation,markers:markers};noteMarkerLayouts=next;
    }
    function forgetNoteMarkers(layer,page) {
        if(!noteMarkerLayouts[page] || noteMarkerLayouts[page].layer!==layer)return;
        const next=Object.assign({},noteMarkerLayouts);delete next[page];noteMarkerLayouts=next;
    }
    function pageNoteMarkers(page) {
        const value=noteMarkerLayouts[page];
        return value && value.layer && value.layer.page===page && value.owner===currentReader && value.generation===currentReader.documentGeneration ? value.markers : [];
    }
    function noteMarkerRect(annotation) {
        if(!annotation)return null;
        const value=pageNoteMarkers(annotation.page).find(function(m){return m.id===annotation.id;});
        return value ? value.rect : null;
    }
    function noteMarkerAt(page,x,y) {
        const marker=pageNoteMarkers(page).find(function(m){const r=m.rect;return x>=r.x && x<=r.x+r.width && y>=r.y && y<=r.y+r.height;});
        return marker ? annotations.find(function(a){return a.id===marker.id;}) || null : null;
    }
    function openInlineNote(annotation) {
        if(placedTextController.deferAction(function(){root.openInlineNote(annotation);}))return;
        selectedSidebarAnnotationID=annotation.id;
        dialogs.flushAnnotation();dialogs.annotationDialog.close();annotationNotePaper.openNote(annotation,true,false);
    }
    property var annotationDraft: null
    property var pendingTextMarkup: null
    property var redactionDraft: null
    property var eraseDraft: []
    property double pendingDraftRequestId: -1
    property double searchRequestId: -1
    property string brushColor: "#E8BC55"
    property real brushOpacity: 0.32
    readonly property string markupColor: brushColor + Logic.hex(brushOpacity * 255)
    property real brushWidth: 2
    property string annotationFont: "LyraReader Sans SC"
    property var aiSettings: session ? session.preference("ai", {}) : ({})
    readonly property var aiOutputLanguageValue:session ? session.aiOutputLanguage : ""
    readonly property bool aiOutputLanguageValid:typeof aiOutputLanguageValue==="string"
    readonly property string defaultAiOutputLanguage:aiOutputLanguageValid ? aiOutputLanguageValue : ""
    readonly property var aiReviewBeforeSendingValue:session ? session.aiReviewBeforeSending : true
    readonly property bool aiReviewPreferenceKnown:typeof aiReviewBeforeSendingValue==="boolean"
    readonly property bool requiresAiTaskReview:!aiReviewPreferenceKnown || aiReviewBeforeSendingValue
    property int aiReviewRevision:0
    readonly property var prereadingPolicyValue:session ? session.aiPrereadingPolicy : "ask"
    property int prereadingPolicyRevision:0
    property var previousReader: null
    property var pendingPosition: null
    property var pendingLayoutPosition: null
    property bool positionRestoring: true
    property int positionRestoreEpoch: 0
    property alias searchDebounce: searchTimer
    property var selectedAnnotation: null
    readonly property var infoData: currentReader ? currentReader.data.document_info || ({}) : ({})
    readonly property var formValues: currentReader.editDrafts.forms || ({})
    readonly property var pendingRedactions: currentReader.editDrafts.redactions || []
    readonly property bool canRedact: false // Annotation redaction is retired; content editing has its own tools.
    property string exportKind: ""
    readonly property bool pageEditsPending: !!markState.page_pending
    property bool pageEditBusy: false
    property var selectedPages: []
    property var pageSelectionAnchor: null
    property int pendingPage: 0
    property var pendingPageSelection: []
    property string paperAppearance: session ? session.preference("paper", "original") : "original"
    readonly property var readingPresets: session ? session.readingPresets : []
    readonly property var regionConversationStyles: session ? session.regionConversationStyles : []
    readonly property string regionConversationStyle: session ? session.regionConversationStyle : "parchment"
    function regionConversationStyleIndex(id) {
        for(let i=0;i<regionConversationStyles.length;++i)if(regionConversationStyles[i].id===id)return i;
        return -1;
    }
    function applyRegionConversationStyle(id) {
        if(!session || !session.applyRegionConversationStyle(id)) {
            operationStatus=qsTr("The conversation style could not be applied.");
            return false;
        }
        return true;
    }
    function readingPresetIndex(id) {
        for(let i=0;i<readingPresets.length;++i)if(readingPresets[i].id===id)return i;
        return -1;
    }
    function applyReadingPreset(id) {
        if(!session || !session.applyReadingPreset(id)) {
            operationStatus=qsTr("The reading preset could not be applied.");
            return false;
        }
        return true;
    }
    Connections {
        target: root.session
        function onReadingPresetChanged() {
            const owner=root.session;
            if(!owner)return;
            const snapshot=owner.readingPresetSnapshot;
            const revision=snapshot.revision, paper=snapshot.paper, appearance=snapshot.appearance;
            root.paperAppearance=paper;
            // A direct property observer may choose a newer preset. Finish only
            // the current snapshot, without installing a reentrant binding.
            if(owner && root.session===owner && owner.readingPresetSnapshot.revision===revision)
                root.appearance=appearance;
        }
    }
    readonly property string bibtex: currentReader.data.bibtex || (currentReader.data.metadata ? currentReader.data.metadata.bibtex : "")
    readonly property var metadataDraft: currentReader ? currentReader.metadataDraft : ({})
    readonly property var propertiesDraft: currentReader ? currentReader.documentPropertiesDraft : ({})
    property string operationStatus: ""
    property string previewStatus: ""
    onOperationStatusChanged: previewStatus = ""
    onAppearanceChanged: if (session)
        session.setPreference("appearance", appearance)
    onCurrentReaderChanged: {
        normalView = null;
        chosenFocusPercent = 0;
        operationStatus = "";
        previewStatus = "";
        if (!currentReader || !currentReader.pageCount) performancePanelVisible = false;
        copyingObject=null;
        if(retiring)return;
        if(passwordDialog){passwordDialog.dismiss();Qt.callLater(passwordDialog.showForCurrent);}
        if (currentReader && !currentReader.loading && currentReader.pageCount === 0) setFocusReadingMode(false);
        if(externalReload)externalReload.cancel("");
        abandonStaleSummaryCredential();
        noteMarkerLayouts=({});
        selectedSidebarAnnotationID="";
        pendingLayoutPosition=null;
        cancelRegionSelection();if(aiRegionCard)aiRegionCard.close();
        contentReset.restart();
        if (fillTool.length>0) clearFillTool();
        else fillTool="";
        cancelErase();
        pendingArtworkRequest = -1;
        pendingStampStyle = "";
        pendingSignatureImage = null;
        pendingDrawnSignature = null;
        if (annotationTool === "stamp" || annotationTool === "signature")
            annotationTool = "select";
        ++positionRestoreEpoch;
        positionRestoring = true;
        printRequested = false;
        clearNavigation();
        previousReader = currentReader;
        selectedAnnotation = null;
        selectedPages = [];
        pageSelectionAnchor = null;
        annotationDraft = null;
        pendingTextMarkup = null;
        redactionDraft = null;
        pendingDraftRequestId = -1;
        selection = null;
        searchResults = [];
        searchIndex = -1;
        if (currentReader && currentReader.pageCount > 0) {
            const epoch = positionRestoreEpoch;
            Qt.callLater(function () {
                if (epoch === root.positionRestoreEpoch)
                    root.restorePosition();
            });
            if (formToolActive)
                currentReader.submit("forms");
        }
    }
    property bool closeApproved: false
    property int closingTab: -2
    property var pendingCloseReader: null
    readonly property alias tabCommands: readerChrome
    function tabTransferUiBlockReason() {return paneOperationUiBlockReason(false);}
    function splitUiBlockReason() {return paneOperationUiBlockReason(true);}
    function paneOperationUiBlockReason(allowViewMenu) {
        // Popups added by inspectors must be protected too. The invoking File menu
        // may still be open during Action.triggered; its own panel is harmless.
        const overlay=Overlay.overlay;
        // The shared, passive hover tip has no pending input. Never exempt
        // arbitrary overlays by name; a custom popup can own an editor.
        const tip = root.ToolTip.toolTip;
        const tipPanel = tip && tip.contentItem ? tip.contentItem.parent : null;
        const appPanel=lyraMenu.contentItem ? lyraMenu.contentItem.parent : null;
        const menuPanel=mainFileMenu.contentItem ? mainFileMenu.contentItem.parent : null;
        const transferPanel=moveWindowMenu.contentItem ? moveWindowMenu.contentItem.parent : null;
        // Split commands originate in View; only that initiating menu may be ignored.
        const viewPanel=allowViewMenu===true && mainViewMenu.contentItem ? mainViewMenu.contentItem.parent : null;
        if(overlay)for(let i=0;i<overlay.children.length;++i) {
            const panel=overlay.children[i];
            if(panel.visible && panel.children.length && panel!==tipPanel && panel!==appPanel && panel!==menuPanel && panel!==transferPanel && panel!==viewPanel)
                return qsTr("Close the open dialog or panel before moving this tab. Its input stays here.");
        }
        if (closeApproved || closeOperation || closingTab!==-2 || pendingDocumentSave || printRequested || pendingAiReader || pendingAiPlan)
            return qsTr("Finish or cancel the pending window operation before moving this tab.");
        if (readerDialogVisible || aiRegionCard.visible || regionNotes.visible)
            return qsTr("Close the open dialog or panel before moving this tab. Its input stays here.");
        if (placedTextController.active || placedTextController.waitingForCreation || contentController.inlineEditing || contentController.gesture || contentController.pending || contentController.transition || contentController.imageRequest || contentController.imageExportRequest || contentController.rasterRequest || annotationDraft || redactionDraft || eraseDraft.length || eraserToken.length || regionSelecting || readerChrome.tabDragActive || fillTool.length || annotationTool!=="select" || (activeFocusItem && activeFocusItem.inputMethodComposing))
            return qsTr("Finish or cancel the active edit or tool before moving this tab.");
        if (currentReader.pageCount>0 && (positionRestoring || pendingLayoutPosition || canvas.paperPlanning))
            return qsTr("Wait for the reading position to settle before moving this tab.");
        return "";
    }
    function prepareForQuit() {
        if ((session && (session.tabTransferInProgress || session.nativeTabDragInProgress())) || closeOperation || pendingDocumentSave || dialogs.closePromptVisible || dialogs.saveDialog.visible) return false;
        finishReadingNoteInput();
        const tabs=session?session.tabs:[{reader:currentReader}];
        tabs.forEach(tab=>{tab.reader.flushAiRegionNote();tab.reader.flushAiChatDraft(true);tab.reader.flushReadingNoteThoughts();});
        if(tabs.some(tab=>tab.reader.hasUnsavedReadingNotes && !tab.reader.regionPersistencePending)){readingNotesBlockClose(-1);return false;}
        if(tabs.some(tab=>tab.reader.chatDraftPending && !tab.reader.chatDraftSaving)){chatDraftsBlockClose(-1);return false;}
        tabs.forEach(tab=>tab.reader.cancelIndexQueries());
        cancelErase();dialogs.flushAnnotation();saveReadingPosition();return true;
    }
    function prepareDiscardForQuit() {dialogs.cancelAnnotationDraft();}
    function prepareQuitSave(operation) {
        saveReadingPosition();
        if (operation==="document_save") {
            pendingSavePosition={reader:currentReader,position:session ? session.viewState(currentReader) : {page:currentPage,zoom:zoom,fitting:fitting}};
            pendingPage=currentPage;pendingPageSelection=selectedPages.slice();
        }
        // A restore in progress keeps the previously captured viewport, without waiting
        // for an animation frame or replacing it with an intermediate page-list position.
        return positionRestoring ? {} : {current_page:currentPage,selected_pages:selectedPages.slice()};
    }
    function saveReadingPosition() {
        positionTimer.stop();
        if(!session || currentReader.pageCount<=0)return;
        const targets={pageSelection:selectedPages.slice(),pageSelectionAnchor:pageSelectionAnchor,pageSelectionDocument:String(currentReader.fileUrl)};
        if(positionRestoring || canvas.paperPlanning) {
            // Preserve the last stable viewport, but never lose an explicit page
            // target while a document switch is waiting for layout or paper motion.
            session.saveViewState(currentReader,Object.assign({},session.viewState(currentReader),targets));
            return;
        }
        {
            const state = {
                page: currentPage,
                zoom: normalView ? normalView.percent / 100 * calibrationFactor : zoom,
                zoomPercent: normalView ? normalView.percent : zoomPercent,
                fitPreset: normalView ? normalView.preset : fitPreset,
                fitting: normalView ? normalView.fitting : fitting,
                pageSelection: targets.pageSelection,
                pageSelectionAnchor: targets.pageSelectionAnchor,
                pageSelectionDocument: targets.pageSelectionDocument,
                layout: layoutMode,
                gap: pageGap
            };
            if (!textViewVisible) {
                state.viewportAnchor = canvas.viewportAnchor(0);
                state.offset = canvas.documentOffset(state.viewportAnchor);
                state.documentX = normalView ? normalView.x : canvas.documentX();
            }
            session.saveViewState(currentReader, state);
        }
    }
    function readingNotesBlockClose(index) {
        const tabs=session ? session.tabs : [{reader:currentReader}];
        const blocked=tabs.some((tab,i)=>(index<0 || index===i) && tab.reader.hasUnsavedReadingNotes);
        if(blocked)operationStatus=qsTr("Save or discard the unsaved reading note before closing. A failed save keeps its draft in this tab.");
        return blocked;
    }
    function chatDraftsBlockClose(index) {
        const tabs=session ? session.tabs : [{reader:currentReader}];
        const blocked=tabs.some((tab,i)=>(index<0 || index===i) && tab.reader.chatDraftPending);
        if(blocked)operationStatus=qsTr("A chat draft still needs to be saved. Its text remains in the original tab.");
        return blocked;
    }
    function hasPendingCloseWork(index) {
        const tabs = session ? session.tabs : [
            {
                reader: currentReader
            }
        ];
        return tabs.some(function (tab, i) {
            return (index < 0 || i === index) && (tab.reader.pendingCommands > 0 || tab.reader.regionPersistencePending || tab.reader.chatDraftSaving);
        });
    }
    function hasUnsavedChanges(index) {
        const tabs = session ? session.tabs : [{reader:currentReader}];
        return tabs.some(function (tab,i) { return (index < 0 || i === index) && tab.reader.hasUnsavedChanges; });
    }
    function closeTarget(index) {
        const tabs = session ? session.tabs : [{reader:currentReader}];
        if (index >= 0) return index < tabs.length ? tabs[index].reader : null;
        const dirty = tabs.find(function (tab) { return tab.reader.hasUnsavedChanges; });
        return dirty ? dirty.reader : null;
    }
    function readerIndex(owner) {
        return session ? session.tabs.findIndex(function (tab) { return tab.reader === owner; }) : (owner === currentReader ? 0 : -1);
    }
    function closeNeedsReview(owner) {
        return !!owner && (owner.hasEditDrafts || Object.keys(owner.noteDrafts).length > 0);
    }
    function reviewClose(owner) {
        siblingClose=null;
        if (!owner) return;
        if (session) session.selectTab(readerIndex(owner));
        if (owner.editDrafts.content && Object.keys(owner.editDrafts.content).length) {
            setSecondaryRow("edit",true);
            contentController.inlineEditing=contentController.textDraft;
            navigate(owner.editDrafts.content.page);
            operationStatus=qsTr("Review the preserved PDF content draft before closing.");
            return;
        }
        const forms=owner.editDrafts.forms || {};
        if (Object.keys(forms).length) {
            formToolActive=true;
            owner.submit("forms");
            operationStatus=qsTr("Review the form values, then use Save before closing.");
        } else {
            const ids=Object.keys(owner.noteDrafts);
            const annotation=annotations.find(function (item) { return ids.indexOf(item.id)>=0; });
            if (annotation) selectAnnotation(annotation,true);
            operationStatus=qsTr("Review the pending edit before saving or discarding it.");
        }
    }
    // Snapshot owners, not indices. Close dirty tabs first through the regular
    // prompt. A cancelled or failed close must never advance the sequence.
    property var siblingClose: null
    function closeOtherTabs(keep) {
        if (!session || !keep || readerIndex(keep)<0 || closeOperation || dialogs.closePromptVisible || closingTab!==-2) return;
        const owners=session.tabs.map(t=>t.reader).filter(reader=>reader!==keep);
        siblingClose={keep:keep,owners:owners,waiting:null};
        nextSibling(siblingClose);
    }
    function nextSibling(batch) {
        if (!batch || batch!==siblingClose) return;
        if (!batch.keep || readerIndex(batch.keep)<0 || session.tabTransferInProgress) { siblingClose=null; return; }
        const others=batch.owners.filter(reader=>reader && readerIndex(reader)>=0);
        const next=others.find(reader=>reader.hasUnsavedChanges) || others[0];
        if (!next) { siblingClose=null; return; }
        batch.waiting=next;
        requestCloseTab(readerIndex(next));
    }
    function finishTabClose(index,discard) {
        const batch=siblingClose, owner=closeTarget(index);
        if (!owner || index<0) return;
        session.closeTab(index,discard);
        if (batch && batch.waiting===owner && readerIndex(owner)<0) {
            batch.waiting=null;
            Qt.callLater(function(){root.nextSibling(batch);});
        }
    }
    function requestCloseTab(index) {
        if (siblingClose && siblingClose.waiting!==closeTarget(index)) siblingClose=null;
        if (session && session.tabs[index] && session.tabs[index].reader===currentReader && secondaryRow==="edit" && contentController.deferAction({kind:"tabClose",reader:currentReader})) return;
        if (!session || closeOperation || dialogs.closePromptVisible) return;
        const owner=closeTarget(index);
        if (!owner) return;
        if(owner===currentReader)finishReadingNoteInput();
        owner.cancelIndexQueries();owner.flushAiRegionNote();owner.flushAiChatDraft(true);owner.flushReadingNoteThoughts();
        dialogs.flushAnnotation();
        closingTab=index;
        pendingCloseReader=owner;
        if (owner.pendingCommands>0 || owner.regionPersistencePending || owner.chatDraftSaving) { closeRetry.start(); return; }
        closingTab=-2;
        pendingCloseReader=null;
        const currentIndex=readerIndex(owner);
        if(readingNotesBlockClose(currentIndex) || chatDraftsBlockClose(currentIndex)) { siblingClose=null; return; }
        if (owner.hasUnsavedChanges) dialogs.confirmClose(currentIndex);
        else finishTabClose(currentIndex,false);
    }
    property var closeOperation: null
    function cancelCloseOperation(message) {
        siblingClose=null;
        closeOperation=null;
        if (message) operationStatus=message;
    }
    function closeCommand(ticket,operation,args) {
        ticket.phase="command";
        ticket.id=ticket.reader.submit(operation,args || {});
        ticket.revision=ticket.reader.editRevision;
    }
    function beginCloseOperation(kind,owner,wholeWindow) {
        if (!owner || closeOperation || owner.pendingCommands>0) { siblingClose=null; return; }
        if (kind === "save" && closeNeedsReview(owner)) { reviewClose(owner); return; }
        if (dialogs.noteReader === owner && kind === "discard") dialogs.cancelAnnotationDraft();
        const ticket={reader:owner,window:wholeWindow,phase:"command",id:-1,revision:owner.editRevision,next:"finish"};
        closeOperation=ticket;
        if (kind === "discard") closeCommand(ticket,"document_discard",{});
        else if ((owner.data.signature_status || {}).signed) {
            exportKind="document";
            exportContext={reader:owner,revision:owner.data.document_revision,kind:"document",forms:[],closeTicket:ticket};
            ticket.phase="panel";
            prepareExportDialog();
        } else closeCommand(ticket,"document_save",{expected_revision:owner.data.document_revision});
    }
    function discardAndClose(index) { beginCloseOperation("discard",closeTarget(index),index<0); }
    function closeCommandFinished(owner,id,operation,result,error) {
        if ((operation === "ai_chat_draft" || operation === "ai_reading_note_update" || operation === "region_save_generated_note") && error.length && closingTab !== -2
                && (closingTab < 0 || pendingCloseReader === owner)) {
            closeRetry.stop();
            closingTab = -2;
            pendingCloseReader = null;
            siblingClose=null;
            operationStatus = operation === "ai_chat_draft"
                ? qsTr("The chat draft could not be saved. The document is still open.")
                : qsTr("The reading note could not be saved. The document is still open.");
        }
        const ticket=closeOperation;
        if (!ticket || ticket.reader !== owner || ticket.id !== id) return;
        if (error.length) { cancelCloseOperation(error); return; }
        const report=result.report || result;
        const warning=report.cache_cleanup_error || report.sidecar_error || report.sidecar_cleanup_error || report.recovery_warning;
        if (warning) { cancelCloseOperation(qsTr("The PDF was saved, but its draft needs attention: %1").arg(warning)); return; }
        ticket.next=operation === "save_document_copy" ? "discard-copy-draft" : "finish";
        ticket.phase="draining";
        Qt.callLater(advanceCloseOperation);
    }
    function advanceCloseOperation() {
        const ticket=closeOperation;
        if (!ticket || ticket.phase !== "draining") return;
        const owner=ticket.reader;
        if (!owner || readerIndex(owner)<0) { closeOperation=null; return; }
        if (owner.pendingCommands>0) return;
        if (owner.editRevision !== ticket.revision || Object.keys(owner.noteDrafts).length || owner.hasEditDrafts) {
            cancelCloseOperation(qsTr("New changes remain unsaved. The document is still open."));
            return;
        }
        if (ticket.next === "discard-copy-draft") { closeCommand(ticket,"document_discard",{}); return; }
        if (owner.hasUnsavedChanges) { cancelCloseOperation(qsTr("Changes remain unsaved. The document is still open.")); return; }
        const index=readerIndex(owner),wholeWindow=ticket.window;
        closeOperation=null;
        if (session) finishTabClose(index,true);
        if (wholeWindow) Qt.callLater(function () { root.close(); });
    }
    function prepareClose(event) {
        storeFocusZoom();
        siblingClose=null;
        aiTaskReview.cancel();++aiReviewRevision;
        if (closeApproved) return;
        if (session && (session.tabTransferInProgress || readerChrome.nativeTabToken.length)) {event.accepted=false;return;}
        if (session && session.quitCoordinator.busy) {event.accepted=false;return;}
        if (secondaryRow==="edit" && contentController.deferAction({kind:"windowClose"})) {event.accepted=false;return;}
        cancelErase();
        if (closeOperation || dialogs.closePromptVisible) {event.accepted=false;return;}
        const tabs=session?session.tabs:[{reader:currentReader}];
        finishReadingNoteInput();
        tabs.forEach(tab=>{tab.reader.cancelIndexQueries();tab.reader.flushAiRegionNote();tab.reader.flushAiChatDraft(true);tab.reader.flushReadingNoteThoughts();});
        dialogs.flushAnnotation();
        saveReadingPosition();
        if (hasPendingCloseWork(-1)) {
            event.accepted = false;
            closingTab = -1;
            pendingCloseReader=null;
            closeRetry.start();
            return;
        }
        if(readingNotesBlockClose(-1) || chatDraftsBlockClose(-1)){event.accepted=false;return;}
        if (hasUnsavedChanges(-1)) {
            event.accepted = false;
            dialogs.confirmClose(-1);
        }
    }
    function retryPendingClose() {
        if (closingTab === -2) return;
        const owner=pendingCloseReader;
        if (closingTab >= 0 && (!owner || readerIndex(owner)<0)) {siblingClose=null;closingTab=-2;pendingCloseReader=null;return;}
        if (closingTab < 0 ? hasPendingCloseWork(-1) : (owner.pendingCommands>0 || owner.regionPersistencePending || owner.chatDraftSaving)) return;
        if (dialogs.annotationWriteError.length && (closingTab<0 || dialogs.noteReader === owner)) {
            operationStatus = dialogs.annotationWriteError;
            siblingClose=null;
            closingTab = -2;
            pendingCloseReader=null;
            return;
        }
        const index = closingTab<0 ? -1 : readerIndex(owner);
        closingTab = -2;
        pendingCloseReader=null;
        if(chatDraftsBlockClose(index)) { siblingClose=null; return; }
        if (index < 0)
            root.close();
        else
            requestCloseTab(index);
    }
    Instantiator {
        model: root.session ? root.session.tabs : [
            {
                reader: root.currentReader
            }
        ]
        delegate: Connections {
            required property var modelData
            target: modelData.reader
            function onCommandFinished(id, operation, result, error) {
                root.closeCommandFinished(modelData.reader,id,operation,result,error);
                if(operation==="export_suggestion")root.exportDialogPrepared(modelData.reader,id,result,error);
            }
            function onDocumentReset() {
                const context=root.exportContext;
                if(context && context.reader===modelData.reader && context.generation!==modelData.reader.documentGeneration) {
                    dialogs.saveDialog.close();
                    root.exportContext=null;
                    if(context.closeTicket===root.closeOperation)root.cancelCloseOperation("");
                }
            }
            function onCommandsChanged() {
                // Defer until the command's data/error notifications finish.
                // Unlike animation timers this also runs without frame callbacks.
                if (root.closingTab !== -2)
                    Qt.callLater(root.retryPendingClose);
                if (root.pendingDocumentSave)
                    Qt.callLater(root.finishDocumentSave);
                if (root.closeOperation)
                    Qt.callLater(root.advanceCloseOperation);
            }
        }
    }
    Timer {
        id: closeRetry
        interval: 80
        onTriggered: {
            if (root.closingTab === -2)
                return;
            root.retryPendingClose();
            if (root.closingTab !== -2) restart();
        }
    }
    SystemPalette {
        id: systemPalette
    }
    LyraReaderTheme {
        id: theme
        objectName: "lyraReaderTheme"
        dark: root.appearance === "dark" || (root.appearance === "system" && systemPalette.window.hslLightness < 0.5)
    }
    palette.window: theme.windowBg
    palette.windowText: theme.textPrimary
    palette.base: theme.fieldBg
    palette.alternateBase: theme.panelBg
    palette.text: theme.textPrimary
    palette.button: theme.toolbarBg
    palette.buttonText: theme.textPrimary
    palette.highlight: theme.selectedBg
    palette.highlightedText: theme.selectedFg
    palette.accent: theme.accent
    palette.link: theme.accent
    palette.placeholderText: theme.textPlaceholder
    palette.mid: theme.controlBorder
    palette.dark: theme.border
    palette.light: theme.raisedBg
    palette.toolTipBase: theme.raisedBg
    palette.toolTipText: theme.textPrimary
    palette.disabled.text: theme.textDisabled
    palette.disabled.buttonText: theme.textDisabled
    palette.disabled.windowText: theme.textDisabled
    palette.inactive.highlight: theme.inactiveSelectionBg
    palette.inactive.highlightedText: theme.inactiveSelectionFg
    onZoomChanged: if (eraserToken.length && !eraserCommitting) cancelErase()
    property real zoom: 1
    property bool fitting: true
    property string fitPreset: "width"
    readonly property real calibrationFactor: displayCalibration.factor
    readonly property real zoomPercent: zoom / calibrationFactor * 100
    property real previousCalibrationFactor: 1
    property bool calibrationReady: false
    DisplayCalibration {
        id: displayCalibration
        objectName: "displayCalibration"
        window: root.nativeWindow
        onCalibrationChanged: {
            if (root.calibrationReady && root.currentReader.pageCount > 0) {
                if (root.fitting) root.refit();
                else canvas.changeZoom(root.zoom / root.previousCalibrationFactor * factor,
                                     pageList.width / 2, pageList.height / 2);
            }
            root.previousCalibrationFactor = factor;
        }
        Component.onCompleted: {
            root.previousCalibrationFactor = factor;
            root.calibrationReady = true;
        }
    }
    property bool sidebarVisible: true
    property int currentPage: 0
    onCurrentPageChanged: if (secondaryRow==="edit")contentController.reload()

    function navigate(page, y) {
        if (currentReader.pageCount === 0)
            return;
        page = Math.max(0, Math.min(currentReader.pageCount - 1, page));
        if (!textViewVisible) {
            canvas.navigate(page, y || 0);
            canvas.revealPage(page);
        }
        root.currentPage = page;
        if (textViewVisible)
            schedulePositionSave();
    }
    function changeZoom(value, anchorX, anchorY) {
        canvas.changeZoom(value, anchorX, anchorY);
        if (normalView && !positionRestoring) chosenFocusPercent = zoomPercent;
    }

    function zoomBy(factor) {
        if (textViewVisible) {
            accessibleTextView.zoomBy(factor);
            return;
        }
        zoomToPercent(Math.round(zoomPercent) + (factor > 1 ? 10 : -10));
    }
    function zoomToPercent(percent) {
        fitting = false;
        changeZoom(Math.max(25, Math.min(400, percent)) / 100 * calibrationFactor,
                   pageList.width / 2, pageList.height / 2);
    }
    function actualSize() {
        fitting = false;
        changeZoom(calibrationFactor, pageList.width / 2, pageList.height / 2);
        operationStatus = displayCalibration.fallbackReason.length
            ? qsTr("100% · Uncalibrated display: ") + displayCalibration.fallbackReason
            : qsTr("Actual Size · 100%");
    }
    function applyFit(preset, targetPage) {
        if (currentReader.pageCount === 0) return false;
        // A layout response can arrive before Qt polishes the newly revealed
        // panels. Fit against their current geometry, without waiting for vsync.
        readerBody.ensurePolished();
        readerColumns.ensurePolished();
        const page = targetPage===undefined ? currentPage : targetPage;
        const row = canvas.rows[canvas.pageRows[page]];
        if (!row || !row.pages.length) return false;
        const left = Math.min.apply(null, row.pages.map(p => p.left));
        const right = Math.max.apply(null, row.pages.map(p => p.left + p.width));
        // Shared presets provide the 8pt inset per side. Reserve another 24pt on
        // each horizontal edge for the native canvas' existing 32pt side margins.
        const percent = currentReader.fitPercent(preset === "page",right-left,row.bottom-row.top,
            pageList.width - (focusReadingMode ? 0 : 48),pageList.height,calibrationFactor);
        if (!percent) return false;
        fitPreset = preset;
        changeZoom(percent / 100 * calibrationFactor, pageList.width / 2, 0);
        const rowCenter = (pageList.contentWidth - currentReader.documentWidth * zoom) / 2 + (left + right) / 2 * zoom;
        pageList.contentX = Math.max(0, Math.min(pageList.contentWidth - pageList.width, rowCenter - pageList.width / 2));
        if (preset === "page") {
            if(!focusReadingMode && !canvas.configureFit(page))return false;
            pageList.forceLayout();
            navigate(page, 0);
        }
        // Persist the resolved percentage. Legacy fitting records are resolved once
        // on restore. Width-only panel movement never reactivates a preset.
        fitting = false;
        return true;
    }
    function fitSplitColumn(originalPercent, restoring) {
        if(!currentReader.pageCount || !Number.isFinite(originalPercent) || originalPercent<=0)return false;
        const row=canvas.rows[canvas.pageRows[currentPage]];
        if(!row || !row.pages.length || pageList.width<=49)return false;
        const left=Math.min.apply(null,row.pages.map(p=>p.left));
        const right=Math.max.apply(null,row.pages.map(p=>p.left+p.width));
        const fit=currentReader.fitPercent(false,right-left,row.bottom-row.top,pageList.width-48,pageList.height,calibrationFactor);
        if(!restoring && !fit)return false;
        const percent=restoring ? originalPercent : Math.min(originalPercent,fit);
        if(Math.abs(zoomPercent-percent)>.000001) {
            fitting=false;changeZoom(percent/100*calibrationFactor,pageList.width/2,0);
        }
        return true;
    }
    function fitWidth() { applyFit("width"); }
    function fitPage() { applyFit("page"); }
    function refit() { applyFit(fitPreset); }
    function updateCurrentPage() {
        if (currentReader.pageCount > 0 && !textViewVisible && !effectiveOverviewVisible && !canvas.positioning)
            root.currentPage = canvas.pageAtOffset();
    }

    function openDialog() {
        fileDialog.open();
    }
    function showSidebar(tab) {
        if (tab === "ai") { showAiPanel(true); return; }
        if (width < 1100) {
            if (!assistantDetached) aiPanelVisible = false;
            performancePanelVisible = false;
        }
        sidebarTab = tab;
        sidebarVisible = true;
        overviewVisible = false;
    }
    function setPageLayout(mode) {
        aiRegionCard.close();
        pendingLayoutPosition=null;
        if(currentReader.pageCount>0 && !positionRestoring)
            pendingLayoutPosition={reader:currentReader,epoch:positionRestoreEpoch,
                revision:currentReader.data.document_revision,page:currentPage,y:canvas.pageOffset(currentPage)};
        layoutMode = mode;
        currentReader.setLayout(mode, pageGap);
    }
    function schedulePositionSave() {
        positionTimer.restart();
    }
    function restorePosition() {
        positionTimer.stop();
        positionRestoring = true;
        ++positionRestoreEpoch;
        const state = session ? session.viewState(currentReader) : ({});
        pendingPosition = Object.assign({}, state);
        // This explicit page-operation target belongs to its Reader, independently
        // of the visible reading page. Legacy position records have no selection.
        const pages=state.pageSelection;
        // QVariantList reaches QML as an array-like sequence, not a JS Array.
        // Check the sequence and bound its length before copying or iterating it.
        const sequence=pages!==null && typeof pages==="object" && typeof pages.slice==="function"
            && Number.isInteger(pages.length) && pages.length>=0 && pages.length<=currentReader.pageCount;
        const restored=sequence ? Array.prototype.slice.call(pages) : null;
        const valid=pages===undefined || (restored!==null
            && state.pageSelectionDocument===String(currentReader.fileUrl)
            && restored.every(function(page){return Number.isInteger(page) && page>=0 && page<currentReader.pageCount;})
            && new Set(restored).size===restored.length);
        const anchor=state.pageSelectionAnchor;
        const anchorValid=anchor===undefined || anchor===null || (valid && restored!==null
            && Number.isInteger(anchor) && anchor>=0 && anchor<currentReader.pageCount);
        selectedPages=valid && anchorValid && restored!==null ? restored : [];
        pageSelectionAnchor=valid && anchorValid && anchor!==undefined ? anchor : null;
        if(!valid || !anchorValid)operationStatus=qsTr("Saved page selection could not be restored. Select pages again before editing.");
        const recovered = currentReader.data.recovery ? currentReader.data.recovery.location : null;
        if (recovered && recovered.page !== undefined) {
            pendingPosition.page = recovered.page;
            selectedPages = recovered.selection || [];
            // The shared policy names the post-edit anchor (the lowest selected page).
            const editAnchor = currentReader.pageSelectionEditAnchor(selectedPages);
            pageSelectionAnchor = editAnchor >= 0 ? editAnchor : null;
            delete pendingPosition.offset;
            delete pendingPosition.viewportAnchor;
            delete pendingPosition.documentX;
        }
        if (requestedPage >= 0) {
            pendingPosition.page = requestedPage;
            pendingPosition.y = requestedY;
            delete pendingPosition.offset;
            delete pendingPosition.viewportAnchor;
            delete pendingPosition.documentX;
            requestedPage = -1;
        }
        layoutMode = state.layout || "Continuous";
        pageGap = state.gap === undefined ? 12 : state.gap;
        currentReader.setLayout(layoutMode, pageGap);
    }
    function runSearch() {
        if (currentReader.pageCount > 0)
            searchRequestId = currentReader.submit("search", {
                pattern: searchQuery
            });
    }
    function closeSearch() {
        searchTimer.stop();
        searchRequestId = -1;
        searchVisible = false;searchQuery="";searchResults=[];searchIndex=-1;
        focusReadingView();
    }
    function stepSearch(delta) {
        if (!searchResults.length)
            return;
        searchIndex = (searchIndex + delta + searchResults.length) % searchResults.length;
        navigate(activeSearchHit.page);
    }
    Connections {
        target: root.currentReader
        function onDocumentSelectionChanged() {
            const deferred=root.deferredSelectionMarkup;
            if(deferred && deferred.key===root.selectionKey(root.selection) && !root.documentSelectionState.pending
                && root.annotationTool===deferred.kind) {
                root.deferredSelectionMarkup=null;root.markSelection(deferred.kind);
            }
        }
    }
    function selectedTextResult(range) {
        if (range === undefined) range = selection;
        if (!range)return {text:""};
        if(selectionPointerPending)return {error:qsTr("The selected text is still loading.")};
        if(crossPageSelection(range)) {
            const state=resolvedDocumentSelection(range);
            if(!state || state.pending)return {error:qsTr("The selected pages are still loading.")};
            if(state.error)return {error:state.error};
            if(!state.selection || !state.selection.text_complete || state.selection.missing_pages.length)
                return {error:qsTr("The selected pages are still loading.")};
            return {text:state.selection.text,normalized:true};
        }
        const text=currentReader.textPages[range.page.toString()];
        if(!text)return {error:qsTr("The page text is still loading. Try the selection again.")};
        const cached=currentReader.selectionText(range.page,range.start,range.end);
        if(cached.error!==undefined)return cached;
        return {text:cached.ready ? cached.text : Logic.selectedText(text.chars,range.start,range.end,text.selection_excluded_indices)};
    }
    function selectedText() {
        const result=selectedTextResult();
        if(result.error!==undefined){operationStatus=result.error;return "";}
        return result.text;
    }
    function copySelection() {
        if(!session || !selection)return;
        copyingObject=null;
        const raw=selectedTextResult();
        if(raw.error!==undefined){operationStatus=raw.error;return;}
        if(!raw.text.length){operationStatus=qsTr("The selection contains no selectable text.");return;}
        const copied=raw.normalized ? raw : currentReader.normalizedCopiedText(raw.text);
        if(copied.error!==undefined){operationStatus=copied.error;return;}
        session.copyText(copied.text);operationStatus=qsTr("Selection copied.");
    }
    function selectionFinished() {
        if (isTextMarkup(annotationTool))
            markSelection(annotationTool);
    }
    function isTextMarkup(tool) {
        return tool === "highlight" || tool === "underline" || tool === "strikeout";
    }
    function pageClicked(page, x, y, sceneX, sceneY) {
        if(placedTextController.deferAction(function(){root.pageClicked(page,x,y,sceneX,sceneY);}))return;
        currentPage = page;
        if (annotationTool === "signature" && pendingDrawnSignature) {
            if(pendingArtworkRequest>=0 || blockXfaWrite())return;
            if(pendingDrawnGeneration!==currentReader.documentGeneration){clearFillTool();operationStatus=qsTr("The document changed. Draw the signature again.");return;}
            const size=currentReader.pages[page],rules=currentReader.data.annotation_rules,signature=pendingDrawnSignature;
            if(!size || !rules || !Number.isFinite(rules.default_signature_height_pt) || rules.default_signature_height_pt<=0 || !Number.isFinite(rules.default_stroke_width_pt) || rules.default_stroke_width_pt<=0){operationStatus=qsTr("The document service did not provide valid placement defaults. Reopen the document.");return;}
            const height=Math.min(size.height,rules.default_signature_height_pt),width=Math.min(size.width,rules.default_signature_height_pt*signature.aspect);
            const left=Math.max(0,Math.min(size.width-width,x-width/2)),top=Math.max(0,Math.min(size.height-height,y-height/2));
            const paths=signature.strokes.map(function(path){return path.map(function(p){return {x:left+p.x*width,y:top+p.y*height};});});
            pendingArtworkRequest=currentReader.submit("mark_create",{entry:{kind:"ink",page:page,version:rules.geometry_version,paths:paths,rect:{x:left,y:top,width:width,height:height},strokeWidth:rules.default_stroke_width_pt,color:fillColour(),note:""}});
        } else if (annotationTool === "stamp" || annotationTool === "signature") {
            if (pendingArtworkRequest >= 0)
                return;
            const size = currentReader.pages[page];
            const style = pendingStampStyle;
            const image = pendingSignatureImage;
            if (!size || (annotationTool === "stamp" && !style.length) || (annotationTool === "signature" && !image))
                return;
            const signature = annotationTool === "signature";
            const rules=currentReader.data.annotation_rules;
            if (!rules || ![rules.default_signature_height_pt,rules.default_picture_height_pt,rules.default_stamp_height_pt,rules.default_stamp_width_pt].every(function(n){return Number.isFinite(n) && n>0;})) {
                operationStatus=qsTr("The document service did not provide valid placement defaults. Reopen the document.");return;
            }
            const picture=signature && fillTool==="image";
            const requestedHeight=signature ? (picture ? (fillImageSize==="small" ? 80 : fillImageSize==="large" ? 220 : rules.default_picture_height_pt) : rules.default_signature_height_pt) : rules.default_stamp_height_pt;
            const height = Math.min(size.height, requestedHeight);
            const width = Math.min(size.width, signature ? requestedHeight * Math.max(.2, Math.min(8, image.width / image.height)) : rules.default_stamp_width_pt);
            const words = {
                approved: "APPROVED",
                reviewed: "REVIEWED",
                draft: "DRAFT",
                confidential: "CONFIDENTIAL",
                date: Qt.formatDate(new Date(), "yyyy-MM-dd")
            };
            const colors = {
                approved: "#1B7F3BFF",
                reviewed: "#1F5FA8FF",
                draft: "#6B7280FF",
                confidential: "#B3261EFF",
                date: "#334155FF"
            };
            const entry = {
                kind: annotationTool,
                page: page,
                version: signature ? rules.signature_version : rules.stamp_version,
                rect: {
                    x: Math.max(0, Math.min(size.width - width, x - width / 2)),
                    y: Math.max(0, Math.min(size.height - height, y - height / 2)),
                    width: width,
                    height: height
                },
                color: signature ? "#000000FF" : colors[style],
                note: signature ? "" : words[style],
                stampStyle: signature ? (picture ? "image" : "signature") : style
            };
            if (signature)
                entry.image = image.image;
            pendingArtworkRequest = currentReader.submit("mark_create", {
                entry: entry
            });
        } else if (secondaryRow==="fill" && ["text","date","check","cross"].indexOf(fillTool)>=0) {
            if(pendingArtworkRequest>=0)return;
            const date=fillTool==="date";
            if(date && fillDateGeneration!==currentReader.documentGeneration){clearFillTool();operationStatus=qsTr("The document changed. Choose Date again.");return;}
            if(date && !refreshFillDate())return;
            const size=currentReader.pages[page],symbol=["check","cross"].indexOf(fillTool)>=0;
            if(date && fillDateRotation!==0) {
                const picture=currentReader.datePicture(fillText,fillDateRotation),rules=currentReader.data.annotation_rules;
                if(picture.error){operationStatus=picture.error;return;}
                if(!rules || !Number.isInteger(rules.signature_version)){operationStatus=qsTr("The document service did not provide a valid image schema. Reopen the document.");return;}
                const fit=Math.min(1,size.width/picture.widthPt,size.height/picture.heightPt),w=picture.widthPt*fit,h=picture.heightPt*fit;
                pendingArtworkRequest=currentReader.submit("mark_create",{entry:{kind:"signature",page:page,version:rules.signature_version,
                    rect:{x:Math.max(0,Math.min(size.width-w,x-w/2)),y:Math.max(0,Math.min(size.height-h,y-h/2)),width:w,height:h},
                    image:picture.image,stampStyle:"date",note:"",strokeWidth:0,color:"#000000ff"}});
                return;
            }
            const width=Math.min(size.width,date ? formattedFillDate.width : symbol ? 30 : 180),height=Math.min(size.height,date ? formattedFillDate.height : symbol ? 32 : 50);
            const left=Math.max(0,Math.min(size.width-width,x-(date ? width/2 : 0))),top=Math.max(0,Math.min(size.height-height,y-(date ? height/2 : 0)));
            if(symbol) {
                const paths=fillTool==="check" ? [[{x:left+3,y:top+15},{x:left+11,y:top+24},{x:left+27,y:top+4}]] :
                    [[{x:left+4,y:top+4},{x:left+26,y:top+26}],[{x:left+26,y:top+4},{x:left+4,y:top+26}]];
                pendingArtworkRequest=currentReader.submit("mark_create",{entry:{kind:"ink",page:page,version:1,paths:paths,strokeWidth:2.5,color:fillColour(),note:""}});
            } else {
                pendingArtworkRequest=currentReader.submit("mark_create",{entry:{kind:"textBox",page:page,version:1,
                    rect:{x:left,y:top,width:width,height:height},fontSize:date ? formattedFillDate.fontSize : fillFontSize,color:date ? "#000000ff" : fillColour(),note:fillText}});
                if(date)placedTextController.expectCreation(currentReader,pendingArtworkRequest);
            }
        } else if (annotationTool === "stickyNote" || annotationTool === "textBox") {
            if(placedTextController.waitingForCreation)return;
            if(annotationTool==="stickyNote") {const existing=annotationAt(page,x,y,false);if(existing && existing.kind==="stickyNote"){selectAnnotation(existing,false);return;}}
            const size = currentReader.pages[page];
            const rules=currentReader.data.annotation_rules;
            if(!rules || !Number.isInteger(rules.placed_text_version) || !Number.isFinite(rules.default_text_box_font_size_pt)) {
                operationStatus=qsTr("The document service did not provide valid text defaults. Reopen the document.");return;
            }
            const textBox=annotationTool==="textBox";
            const width = annotationTool === "stickyNote" ? 22 : Math.min(180, size.width);
            const height = annotationTool === "stickyNote" ? 22 : Math.min(60, size.height);
            const request=currentReader.submit("mark_create", {
                entry: {
                    kind: annotationTool,
                    page: page,
                    version: rules.placed_text_version,
                    rect: {
                        x: Math.max(0, Math.min(size.width - width, x)),
                        y: Math.max(0, Math.min(size.height - height, y)),
                        width: width,
                        height: height
                    },
                    fontSize: rules.default_text_box_font_size_pt,
                    color: textBox ? "#2B2B2EFF" : brushColor + "ff",
                    note: ""
                }
            });
            annotationTool="select";
            placedTextController.expectCreation(currentReader,request,false);
        } else if (annotationTool === "select") {
            const marker=noteMarkerAt(page,x,y);
            if(marker){openInlineNote(marker);return;}
            const hit = annotationAt(page, x, y, false);
            if (hit)
                selectAnnotation(hit, false);
            else {
                selectedAnnotation = null;
                if (previewController) {
                    selection = null;
                    previewController.openAt(currentReader, page, x, y, sceneX === undefined ? width / 2 : sceneX, sceneY === undefined ? height / 2 : sceneY, zoom);
                }
            }
        }
    }
    property int previewReturnDepth: -1
    readonly property bool previewCanReturn: previewReturnDepth >= 0 && navigationHistory.length === previewReturnDepth && canGoBack
    function navigatePreviewPage(page, y) {
        if (!previewController || !previewController.visible || page === currentPage || currentReader.loading || positionRestoring
                || !Number.isInteger(page) || page < 0 || page >= currentReader.pageCount) return false;
        const model = previewController.model;
        if (page === model.from_page) {
            if (previewCanReturn && navigationHistory[navigationHistory.length - 1].page === page) return goBack();
            selection = null; navigate(page, 0); return true;
        }
        if (page !== model.page) return false;
        if (previewCanReturn) { navigate(page, y); return true; }
        if (!jumpFromPreview(page, y)) return false;
        previewReturnDepth = navigationHistory.length; return true;
    }
    function jumpFromPreview(page, y) {
        if(currentReader.loading || positionRestoring || !Number.isInteger(page) || page<0 || page>=currentReader.pageCount
                || (y!==undefined && !Number.isFinite(y)))return false;
        if(!navigationController.record(currentNavigationLocation())) {operationStatus=navigationController.error;return false;}
        selection = null;
        navigate(page, y);
        return true;
    }
    function outlineReadingPosition() {
        return {page:currentPage,y:canvas.pageOffset(currentPage)};
    }
    function currentNavigationLocation() {
        const anchor=canvas.viewportAnchor(0);
        return {
            page: currentPage,
            anchor: anchor,
            offsetPt: canvas.documentOffset(anchor)/zoom,
            xPt: canvas.documentX(),
            zoomPercent: zoomPercent,
            fitting: fitting,
            fitPreset: fitPreset,
            fittedPage: canvas.fitActive,
            selection: selection
        };
    }
    function applyNavigationLocation(location) {
        if(!location || location.page===undefined)return false;
        fitting = false;
        // These canvas helpers force the current virtualized layout synchronously.
        // No deferred callback can later restore this location into another tab/document.
        canvas.changeZoom(location.zoomPercent/100*calibrationFactor,0,0);
        if(location.fittedPage)canvas.configureFit(location.page);
        if(location.anchor)canvas.restoreViewportAnchor(location.anchor,0);
        else canvas.restoreDocumentOffset(location.offsetPt*zoom);
        canvas.restoreDocumentX(location.xPt);
        currentPage=location.page;
        selection = location.selection;
        fitPreset=location.fitPreset;fitting=location.fitting;
        schedulePositionSave();return true;
    }
    function goBack() {
        if(currentReader.loading || positionRestoring || !canGoBack)return false;
        const target=navigationController.back(currentNavigationLocation());
        if(navigationController.error.length){operationStatus=navigationController.error;return false;}
        return applyNavigationLocation(target);
    }
    function goForward() {
        if(currentReader.loading || positionRestoring || !canGoForward)return false;
        const target=navigationController.forward(currentNavigationLocation());
        if(navigationController.error.length){operationStatus=navigationController.error;return false;}
        return applyNavigationLocation(target);
    }
    Connections {
        target: root.previewController
        function onChanged() {
            root.previewStatus = "";
            if (!root.previewController.visible) root.previewReturnDepth = -1;
        }
        function onStatusMessage(message) {
            root.previewStatus = message;
        }
        function onNavigateRequested(page, y) {
            if (root.previewController.visible) root.navigatePreviewPage(page, y);
            else root.jumpFromPreview(page, y);
        }
    }
    function showMergeDialog() {
        if (blockXfaWrite()) return;
        pageExports.show(true);
    }
    function showSplitDialog() {
        if (blockXfaWrite()) return;
        pageExports.show(false);
    }
    PageExports {
        id: pageExports
        app: root
    }
    RedactionReview {
        id: redactionReview
        app: root
    }
    PreviewPanel {
        app: root
        controller: root.previewController
    }
    Shortcut {
        sequences: ["Alt+Left", "Ctrl+["]
        enabled: root.documentKeysEnabled && root.readerAccelerators && root.canGoBack
        onActivated: root.goBack()
    }
    Shortcut {
        sequences: ["Alt+Right", "Ctrl+]"]
        enabled: root.documentKeysEnabled && root.readerAccelerators && root.canGoForward
        onActivated:root.goForward()
    }
    property var copyingObject: null
    readonly property bool canPasteObject: canModifyPdf && !currentReader.loading && secondaryRow !== "edit"
                                            && !pageEditBusy && !pendingDocumentSave && pendingArtworkRequest < 0
    function movableObject(mark) {
        return !!mark && !mark.is_reply && Logic.editableGeometry(Object.assign({},mark,{foreign:false}));
    }
    function copyObject(mark) {
        if (!movableObject(mark)) return;
        copyingObject = {owner:currentReader, generation:currentReader.documentGeneration,
                         id:currentReader.submit("annotation_copy",{id:mark.id, foreign:!!mark.foreign})};
    }
    function pasteObject(point, keyboard) {
        if (!point || !canPasteObject) return;
        const source = session.annotationObject();
        if (!source.rect) return;
        const size = currentReader.pages[point.page], r = source.rect;
        if (!size || r.width > size.width || r.height > size.height) {
            operationStatus = qsTr("The copied annotation is larger than this page.");
            return;
        }
        let x = point.x, y = point.y;
        const occupied = keyboard ? annotations.filter(a=>a.page===point.page && a.kind===source.kind && a.rect) : [];
        for (let step=0;step<occupied.length;++step) {
            if (!occupied.some(a=>Math.abs(a.rect.x+a.rect.width/2-x)<1 && Math.abs(a.rect.y+a.rect.height/2-y)<1)) break;
            x+=12;
            y+=12;
        }
        const target = Logic.translatedRect(r,x-r.x-r.width/2,y-r.y-r.height/2,size);
        const copy = Object.assign({},source,{page:point.page},Logic.geometryPatch(source,target));
        if (["ink","line","arrow"].includes(copy.kind)) delete copy.rect;
        cancelRegionSelection();
        clearFillTool();
        selection = null;
        selectedAnnotation = null;
        pendingArtworkRequest = currentReader.submit("mark_create",{entry:copy});
    }
    function contextPlacement(tool, point) {
        if (!point || !canPasteObject) return;
        if (placedTextController.deferAction(function(){root.contextPlacement(tool,point);})) return;
        if (point.reader !== currentReader || point.epoch !== currentReader.documentGeneration) return;
        selection = null;
        selectedAnnotation = null;
        setSecondaryRow("annotate");
        annotationTool = tool;
        if (tool !== "ink" && point.page >= 0) pageClicked(point.page,point.x,point.y);
    }
    function showCanvasMarginMenu(item, x, y) {
        if (!commandActive || !currentReader.pageCount || currentReader.loading) return;
        const point = item.mapToItem(Overlay.overlay, x, y);
        dialogs.selectionMenu.context = {reader:currentReader, epoch:currentReader.documentGeneration,
            revision:currentReader.data.document_revision, page:-1, selected:false, mark:null, paste:false, link:null};
        dialogs.selectionMenu.focusReturnItem = null;
        dialogs.selectionMenu.popup(point.x, point.y);
    }
    function showSelectionMenu(item, page, x, y, paperPoint) {
        const hit=annotationAt(page,paperPoint ? paperPoint.x : x/zoom,paperPoint ? paperPoint.y : y/zoom,false);
        selectedAnnotation=hit || null;
        const point = item.mapToItem(Overlay.overlay, x, y);
        const place=paperPoint || {x:x/zoom,y:y/zoom};
        dialogs.selectionMenu.context={reader:currentReader,epoch:currentReader.documentGeneration,
            revision:currentReader.data.document_revision, page:page,x:place.x,y:place.y,mark:hit,
            scene:item.mapToItem(null,x,y),link:item.linkAt(place.x,place.y),
            selected:!!selection && item.selectedRects.some(r=>place.x>=r.x && place.x<=r.x+r.width
                                                         && place.y>=r.y && place.y<=r.y+r.height),
            paste:canPasteObject && !!session.annotationObject().rect};
        dialogs.selectionMenu.focusReturnItem = item.menuFocusItem;
        dialogs.selectionMenu.x = point.x;
        dialogs.selectionMenu.y = point.y;
        dialogs.selectionMenu.open();
    }
    function showAnnotationProperties() {
        const selected=selectedAnnotation;
        if(!selected)return;
        if(placedTextController.deferAction(function(){
            root.selectedAnnotation=root.annotations.find(function(a){return a.id===selected.id;}) || null;
            root.showAnnotationProperties();
        }))return;
        dialogs.showAnnotation();
    }
    function showExportMenu(item) {
        const point = item.mapToItem(Overlay.overlay, 0, item.height);
        dialogs.exportMenu.x = point.x;
        dialogs.exportMenu.y = point.y;
        dialogs.exportMenu.open();
    }
    Component {id:pdfPreviewFactory;PdfPreviewWindow {}}
    function showPdfPreviewWindow() {
        if(!previewController || !previewController.visible)return null;
        const target=previewController.model;
        const window=pdfPreviewFactory.createObject(root,{app:root});
        if(!window){operationStatus=qsTr("The PDF preview window could not be created.");return null;}
        window.previewReader=previewController.createWindowReader(window);
        window.requestedPage=target.page;window.targetRegion=target.region || ({});
        if(!window.previewReader || !window.open()){window.destroy();operationStatus=qsTr("The PDF preview window could not be opened.");return null;}
        previewController.close();return window;
    }
    Connections {
        target:root.previewController
        function onWindowRequested(){root.showPdfPreviewWindow();}
    }
    function showSettings() {
        dialogs.settingsDialog.open();
    }
    function showSettingsPage(id){dialogs.settingsDialog.openPage(id);}
    function showAuditTrail(){dialogs.settingsDialog.openAudit();}
    function showDocumentInformation() {
        currentReader.submit("document_info");
        if (!currentReader.data.metadata) currentReader.submit("metadata");
        dialogs.informationDialog.open();
    }
    function showFormsDialog() {
        currentReader.submit("forms");
        dialogs.formsDialog.open();
    }
    function toggleForms() {
        if (blockXfaWrite()) return;
        if(secondaryRow!=="fill")setSecondaryRow("fill");
        setTextViewEnabled(false);
        formToolActive = !formToolActive;
        if (formToolActive)
            currentReader.submit("forms");
    }
    function annotationNoteKind(annotation) {
        if(!annotation)return false;
        const flags=(currentReader.data.annotation_rules && currentReader.data.annotation_rules.kind_flags || []).find(function(k){return k.kind===annotation.kind;});
        return !!flags && flags.note_editable===true;
    }
    function selectAnnotation(annotation, edit) {
        if(placedTextController.deferAction(function(){root.selectAnnotation(annotation,edit);}))return;
        selectedSidebarAnnotationID=annotation ? annotation.id : "";
        dialogs.flushAnnotation();
        if(annotation && (annotation.kind==="stickyNote" || (edit!==false && (annotation.note || annotation.contents) && (annotationNoteKind(annotation) || annotation.drawing==="markup")))) {
            dialogs.annotationDialog.close();annotationNotePaper.openNote(annotation,edit===false,edit!==false);return;
        }
        if (edit === false)
            dialogs.annotationDialog.close();
        if (xfaReadOnly) {
            selectedAnnotation=annotation;
            if (edit !== false) dialogs.showAnnotation();
            operationStatus=readOnlyReason;
            return;
        }
        const reason = Logic.unsupportedReason(annotation);
        if (reason.length) {
            selectedAnnotation = annotation;
            operationStatus = reason;
            dialogs.showAnnotation();
        } else if (annotation.foreign) {
            if(edit!==false && annotation.kind==="textBox")dialogs.annotationDialog.close();
            const request=currentReader.submit("file_adopt", {
                id: annotation.id
            });
            selectedAnnotation = annotation;
            if(edit!==false && annotation.kind==="textBox")placedTextController.expectCreation(currentReader,request,false,false);
        } else {
            selectedAnnotation = annotation;
            if (edit !== false) {
                if(annotation.kind==="textBox") {
                    dialogs.annotationDialog.close();annotationTool="select";
                    placedTextController.openExisting(annotation);
                } else dialogs.showAnnotation();
            }
        }
        if (edit !== false)
            navigate(annotation.page);
    }
    function addBookmark() {
        if (currentReader.pageCount > 0) {
            showSidebar("bookmarks");
            currentReader.submit("bookmark_create", {
                page: currentPage,
                yPt: canvas.pageOffset(currentPage)
            });
        }
    }
    function editBookmark(bookmark, index) {
        dialogs.openBookmark(bookmark, index, null);
    }
    function editBookmarkAt(bookmark, index, anchor) {
        dialogs.openBookmark(bookmark, index, anchor);
    }
    function editPageBookmarkAt(bookmark, index, anchor) {
        dialogs.openBookmark(bookmark, index, anchor, true);
    }
    function annotationAt(page, x, y, inkOnly) {
        if(!inkOnly) {
            const entry=noteMarkerAt(page,x,y);if(entry)return entry;
        }
        const values = annotations.filter(function (a) {
            return a.page === page && (!inkOnly || a.kind === "ink");
        });
        for (let i = values.length - 1; i >= 0; --i)
            if (Logic.hit(values[i], x, y, inkOnly ? 10 : 4))
                return values[i];
        return null;
    }
    function setAnnotationTool(tool) {
        if(placedTextController.deferAction(function(){root.setAnnotationTool(tool);}))return;
        if (tool !== "select" && blockXfaWrite()) return;
        annotationTool = annotationTool === tool ? "select" : tool;
        if (isTextMarkup(annotationTool) && selection)
            markSelection(annotationTool);
    }
    property double pendingArtworkRequest: -1
    function armStamp(style) {armStampForRow(style,"fill");}
    function armStampForRow(style,row) {
        if (blockXfaWrite()) return;
        if (currentReader.pageCount === 0 || ["approved", "reviewed", "draft", "confidential", "date"].indexOf(style) < 0)
            return;
        setTextViewEnabled(false);
        overviewVisible = false;
        formToolActive = false;
        const target=row==="annotate" ? "annotate" : "fill";
        setSecondaryRow(target);
        if (secondaryRow!==target) return;
        fillTool=target==="fill" ? "stamp" : "";
        annotationTool = "stamp";
        pendingStampStyle = style;
        selectedAnnotation = null;
        selection = null;
        operationStatus = qsTr("Click on the page to place the stamp. Escape cancels.");
    }
    function armSignature(url) {return armImage(url,false);}
    function armPicture(url) {return armImage(url,true);}
    function armImage(url,picture) {
        if (blockXfaWrite()) return false;
        if (currentReader.pageCount === 0)
            return false;
        const image = currentReader.signatureImage(url);
        return armImageData(image,!!picture);
    }
    function armSignatureData(image) {return armImageData(image,false);}
    function armDrawnSignature(signature) {
        if(blockXfaWrite() || currentReader.pageCount===0 || !signature || !Number.isFinite(signature.aspect) || signature.aspect<.3 || signature.aspect>6 || !signature.strokes || !signature.strokes.length)return false;
        setTextViewEnabled(false);overviewVisible=false;formToolActive=false;setSecondaryRow("fill");
        if(secondaryRow!=="fill")return false;
        fillTool="signature";annotationTool="signature";pendingSignatureImage=null;pendingDrawnSignature=signature;pendingDrawnGeneration=currentReader.documentGeneration;selectedAnnotation=null;selection=null;
        operationStatus=qsTr("Click on the page to place the drawn signature. Escape cancels.");return true;
    }
    function armImageData(image,picture) {return armImageDataForRow(image,picture,"fill");}
    function armImageDataForRow(image,picture,row) {
        if (blockXfaWrite() || currentReader.pageCount===0) return false;
        if (!image || (!image.error && (!image.image || !Number.isFinite(image.width) || !Number.isFinite(image.height) || image.width<=0 || image.height<=0))) {
            operationStatus=qsTr("The signature preview is unavailable.");return false;
        }
        if (image.error) {
            operationStatus = image.error;
            return false;
        }
        setTextViewEnabled(false);
        overviewVisible = false;
        formToolActive = false;
        const target=row==="annotate" ? "annotate" : "fill";
        setSecondaryRow(target);
        if (secondaryRow!==target) return false;
        fillTool=target==="fill" ? (picture ? "image" : "signature") : "";
        annotationTool = "signature";
        pendingSignatureImage = image;
        pendingDrawnSignature = null;
        selectedAnnotation = null;
        selection = null;
        operationStatus = picture ? qsTr("Click on the page to place the picture. Escape cancels.") : qsTr("Click on the page to place the signature image. Escape cancels.");
        return true;
    }
    function addRedaction(page, rect) {
        if (!canRedact)
            return;
        const size = currentReader.pages[page];
        if (!size)
            return;
        const left = Math.max(0, rect.x), top = Math.max(0, rect.y);
        const right = Math.min(size.width, rect.x + rect.width), bottom = Math.min(size.height, rect.y + rect.height);
        if (right - left < 1 || bottom - top < 1)
            return;
        const area = {
            page: page,
            x_pt: left,
            y_pt: top,
            width_pt: right - left,
            height_pt: bottom - top
        };
        if (pendingRedactions.some(function (a) {
            return JSON.stringify(a) === JSON.stringify(area);
        }))
            return;
        currentReader.setEditDraft("redactions", pendingRedactions.concat([area]));
        operationStatus = qsTr("%1 pending redaction areas; the file is unchanged.").arg(pendingRedactions.length);
    }
    function markSelectionForRedaction() {
        if (!selection || !canRedact)
            return;
        if(crossPageSelection(selection)) {
            const text=selectedTextResult();if(text.error!==undefined){operationStatus=text.error;return;}
            const state=resolvedDocumentSelection(selection);
            for(const geometry of state.geometry || [])for(const rect of geometry.rects)
                addRedaction(geometry.page,{x:rect.x_pt,y:rect.y_pt,width:rect.width_pt,height:rect.height_pt});
            selection=null;return;
        }
        const text = currentReader.textPages[selection.page.toString()];
        if (!text)
            return;
        for (const rect of Logic.quads(text.chars, selection.start, selection.end,text.selection_excluded_indices))
            addRedaction(selection.page, rect);
        selection = null;
    }
    function reviewRedactions(replacing) {
        redactionReview.review(replacing);
    }
    function editSelectionNote(mark) {
        annotationTool="select";
        selectedSidebarAnnotationID=mark.id;
        dialogs.flushAnnotation();
        dialogs.annotationDialog.close();
        annotationNotePaper.openNote(mark,false,false);
        annotationNotePaper.edit();
    }
    function addSelectionNote() {
        if (!selection || blockXfaWrite() || pendingTextMarkup) return;
        const key=selectionKey(selection), reader=currentReader, epoch=reader.documentGeneration;
        if (placedTextController.deferAction(function(){
            if (reader && reader===root.currentReader && epoch===reader.documentGeneration && key===root.selectionKey(root.selection))
                root.addSelectionNote();
        })) return;
        const state=crossPageSelection(selection) ? resolvedDocumentSelection(selection) : null;
        if (crossPageSelection(selection) && (!state || state.pending || state.error)) {
            operationStatus=state && state.error ? state.error : qsTr("Wait for the selected pages to finish loading.");
            return;
        }
        const pages=state ? state.geometry : [{page:selection.page,
            runs:[[Math.min(selection.start,selection.end),Math.max(selection.start,selection.end)]]}];
        const existing=annotations.find(mark=>!mark.foreign && isTextMarkup(mark.kind)
            && pages.some(f=>f.page===mark.page && f.runs.some(run=>run[0]===mark.start && run[1]===mark.end)));
        if (existing) { editSelectionNote(existing); return; }
        submitSelectionMarkup("highlight",true);
    }
    function markSelection(kind) { submitSelectionMarkup(kind,false); }
    function submitSelectionMarkup(kind,editNote) {
        if (blockXfaWrite()) return;
        if (!selection)return;
        if(crossPageSelection(selection)) {
            const state=resolvedDocumentSelection(selection);
            if(selectionPointerPending || !state || state.pending) {
                deferredSelectionMarkup={kind:kind,key:selectionKey(selection)};return;
            }
            if(state.error){operationStatus=state.error;return;}
            const e=selectionEndpoints(selection),range=selection;
            const fragments=(state.selection.fragments || []).map(function(f){return selectionFragment(f.page);});
            pendingTextMarkup={kind:kind,color:markupColor,range:range,fragments:fragments,editNote:editNote,
                generation:currentReader.documentGeneration,
                request:currentReader.submit("mark_selection",{anchor_page:e.anchorPage,anchor_index:e.anchorIndex,
                    end_page:e.endPage,end_index:e.endIndex,kind:kind,color:markupColor,fragments:state.selection.fragments,
                    expected_revision:currentReader.data.document_revision})};
            deferredSelectionMarkup=null;selection=null;return;
        }
        const entry={kind:kind,page:selection.page,start:Math.min(selection.start,selection.end),
            end:Math.max(selection.start,selection.end),color:markupColor,note:""};
        pendingTextMarkup = Object.assign({},entry,{
            editNote:editNote,
            request:currentReader.submit("mark_create",{entry:entry}),
            generation:currentReader.documentGeneration
        });
        selection=null;
    }
    function updateSelectedAnnotation(patch) {
        const selected=selectedAnnotation;
        if(selected && placedTextController.deferAction(function(){
            root.selectedAnnotation=root.annotations.find(function(a){return a.id===selected.id;}) || null;
            root.updateSelectedAnnotation(patch);
        }))return -1;
        if (blockXfaWrite()) return -1;
        if (selectedAnnotation && !selectedAnnotation.foreign)
            return currentReader.submit("mark_update", {
                id: selectedAnnotation.id,
                patch: patch
            });
        return -1;
    }
    function commitAnnotationGeometry(id, patch) {
        if (blockXfaWrite()) return;
        if (!annotationDraft || annotationDraft.id !== id)
            return;
        if(placedTextController.deferAction(function(){root.pendingDraftRequestId=root.currentReader.submit("mark_update",{id:id,patch:patch});}))return;
        pendingDraftRequestId = currentReader.submit("mark_update", {
            id: id,
            patch: patch
        });
    }
    function updateAnnotationNote(note) {
        updateSelectedAnnotation({note:note});
    }
    function deleteSelectedAnnotation() {
        const selected=selectedAnnotation;
        if(selected && placedTextController.deferAction(function(){
            root.selectedAnnotation=root.annotations.find(function(a){return a.id===selected.id;}) || null;
            root.deleteSelectedAnnotation();
        }))return;
        if (blockXfaWrite()) return;
        dialogs.cancelAnnotationDraft();
        if (selectedAnnotation)
            currentReader.clearNoteDraft(selectedAnnotation.id);
        if (!selectedAnnotation)
            return;
        currentReader.submit(selectedAnnotation.foreign ? "file_delete" : "mark_delete", {
            id: selectedAnnotation.id
        });
        selectedAnnotation = null;
    }
    property var erasePreview: []
    property string eraserToken: ""
    property var eraserOwner: null
    property int eraserSequence: 0
    property double eraserPending: -1
    property var eraserQueue: []
    property bool eraserFinishing: false
    property bool eraserCommitting: false
    function cancelErase() {
        if (eraserToken.length && eraserOwner && !eraserCommitting)
            eraserOwner.submit("ink_erase_cancel", { token: eraserToken });
        eraserToken = "";
        eraserOwner = null;
        eraserPending = -1;
        eraserQueue = [];
        eraserFinishing = false;
        eraserCommitting = false;
        eraseDraft = [];
        erasePreview = [];
    }
    function beginErase(page, point) {
        if (blockXfaWrite()) return;
        cancelErase();
        dialogs.flushAnnotation();
        const sweep=canvas.eraserSegments(page,point,point);
        if(sweep.error){operationStatus=sweep.error;return;}
        selectedAnnotation = null;
        selection = null;
        eraserOwner = currentReader;
        eraserToken = "erase-" + (++eraserSequence) + "-" + Date.now();
        eraserPending = eraserOwner.submit("ink_erase_begin", {
            token: eraserToken, page: page, zoom: zoom,
            segments: sweep.segments
        });
    }
    function eraseAlong(page, start, end) {
        if (!eraserToken.length || eraserFinishing)
            return;
        // Release at the last sampled point adds no swept area. Avoid a redundant circle
        // changing a fractional cut boundary through a second numerical intersection.
        if (Math.abs(start.x - end.x) < 1e-9 && Math.abs(start.y - end.y) < 1e-9)
            return;
        if (eraserQueue.length >= 4096) {
            cancelErase();
            operationStatus = qsTr("The eraser is busy. Try a shorter stroke; no cut was saved.");
            return;
        }
        const sweep=canvas.eraserSegments(page,start,end);
        if(sweep.error){cancelErase();operationStatus=sweep.error;return;}
        eraserQueue = eraserQueue.concat(sweep.segments);
        flushErase();
    }
    function flushErase() {
        if (!eraserToken.length || !eraserOwner || eraserPending >= 0)
            return;
        if (eraserQueue.length) {
            const batch = eraserQueue.slice(0, 512);
            eraserQueue = eraserQueue.slice(512);
            eraserPending = eraserOwner.submit("ink_erase_preview", {token: eraserToken, segments: batch});
        } else if (eraserFinishing) {
            eraserCommitting = true;
            eraserPending = eraserOwner.submit("ink_erase_commit", {token: eraserToken, segments: []});
        }
    }
    function commitErase() {
        if (!eraserToken.length)
            return;
        eraserFinishing = true;
        flushErase();
    }
    function selectPage(index, modifiers) {
        const intent=modifiers & Qt.ShiftModifier ? 2 : modifiers & Qt.ControlModifier ? 1 : 0;
        const result=currentReader.updatePageSelection(selectedPages,pageSelectionAnchor,index,intent);
        if(result.error){operationStatus=result.error;return false;}
        selectedPages=Array.prototype.slice.call(result.pages);
        pageSelectionAnchor=result.anchor;
        return true;
    }
    readonly property alias pageMenu: pageContext
    PageContextMenu { id: pageContext; app: root }
    function activateThumbnail(index,modifiers) {
        if(selectPage(index,modifiers) && !(modifiers & (Qt.ShiftModifier | Qt.ControlModifier)))navigate(index);
    }
    function pageOperation(operation) {
        if(placedTextController.deferAction(function(){root.pageOperation(operation);}))return;
        if (blockXfaWrite()) return;
        if (pageEditBusy)
            return;
        pageEditBusy = true;
        pendingPage = currentPage;
        pendingPageSelection = selectedPages.slice();
        currentReader.submit("page_stage", {
            operation: operation,
            current_page: currentPage,
            selected_pages: selectedPages
        });
    }
    function movePages(gap) {
        if (!selectedPages.length) return;
        // A grid drop identifies a gap in the displayed list. The writer
        // inserts into the shorter list after lifting the selected pages.
        const destination = gap - selectedPages.filter(page => page < gap).length;
        if (selectedPages.every((page, offset) => page === destination + offset)) return;
        pageOperation({Move:{pages:selectedPages, destination:destination}});
    }
    function confirmPageDeletion() {
        dialogs.confirmPageDeletion();
    }
    function confirmDiscardPages() {
        dialogs.confirmDiscardPages();
    }
    function undo() {
        if(placedTextController.deferAction(function(){root.undo();}))return;
        if (secondaryRow==="edit" && contentController.deferAction({kind:"undo"})) return;
        if (markState.can_undo)
            currentReader.submit("marks_undo");
        else if (markState.can_page_undo) {
            pendingPage = currentPage;
            currentReader.submit("page_undo", {current_page: currentPage, selected_pages: selectedPages, preserve_viewport: secondaryRow==="edit"});
        }
    }
    function redo() {
        if(placedTextController.deferAction(function(){root.redo();}))return;
        if (secondaryRow==="edit" && contentController.deferAction({kind:"redo"})) return;
        if (markState.can_redo)
            currentReader.submit("marks_redo");
        else if (markState.can_page_redo) {
            pendingPage = currentPage;
            currentReader.submit("page_redo", {current_page: currentPage, selected_pages: selectedPages, preserve_viewport: secondaryRow==="edit"});
        }
    }
    property bool printRequested: false
    function printDocument() {
        if(placedTextController.deferAction(function(){root.printDocument();}))return;
        if (secondaryRow==="edit" && contentController.deferAction({kind:"print"})) return;
        if (dialogs.annotationWriteError.length) {
            operationStatus = dialogs.annotationWriteError;
            printRequested = false;
            return;
        }
        dialogs.flushAnnotation();
        if (currentReader.pendingCommands > 0) {
            printRequested = true;
            printRetry.restart();
            return;
        }
        printRequested = false;
        if (session)
            session.printDocument(currentReader, currentPage);
    }
    Timer {
        id: printRetry
        interval: 80
        onTriggered: if (root.printRequested)
            root.printDocument()
    }
    property var exportContext: null
    property var pendingSavePosition: null
    property var pendingDocumentSave: null
    function saveDocument(copy) {
        if(placedTextController.deferAction(function(){root.saveDocument(copy);}))return;
        if (secondaryRow==="edit" && contentController.deferAction({kind:"save",value:!!copy})) return;
        if (closeOperation || pendingDocumentSave) return;
        if (xfaReadOnly) {operationStatus=currentReader.data.xfa_status.read_only_reason;return;}
        if (pendingRedactions.length) {
            operationStatus = qsTr("Finish or clear the content redaction before saving.");
            return;
        }
        saveReadingPosition();
        pendingDocumentSave = {reader:currentReader,revision:currentReader.data.document_revision,copy:!!copy || originalReadOnly,forms:formPayload(),page:currentPage,selection:selectedPages.slice(),position:session ? session.viewState(currentReader) : {page:currentPage,zoom:zoom,fitting:fitting}};
        dialogs.flushAnnotation();
        finishDocumentSave();
    }
    function finishDocumentSave() {
        const context=pendingDocumentSave;
        if (!context || !context.reader || context.reader.pendingCommands > 0) return;
        pendingDocumentSave=null;
        if (Object.keys(context.reader.noteDrafts).length) {
            operationStatus=qsTr("The annotation note could not be saved. Retry or discard the note before saving the document.");
            return;
        }
        if (context.copy) {
            exportKind="document";
            exportContext={reader:context.reader,revision:context.revision,kind:"document",forms:context.forms};
            prepareExportDialog();
        } else {
            pendingSavePosition={reader:context.reader,position:context.position};
            if (context.reader===currentReader) {pendingPage=context.page;pendingPageSelection=context.selection;}
            context.reader.submit("document_save",{forms:context.forms,current_page:context.page,selected_pages:context.selection,expected_revision:context.revision});
        }
    }
    function exportActionReason(action) {
        if(!currentReader.pageCount || currentReader.loading)return qsTr("Open a PDF first.");
        if(action==="print")return "";
        if(action==="annotations")return annotations.length ? "" : qsTr("This document has no annotations to export.");
        if(xfaReadOnly)return readOnlyReason || qsTr("XFA forms are read-only.");
        if(pageEditBusy || pendingDocumentSave || currentReader.pendingCommands>0)return qsTr("Wait for the current document operation to finish.");
        if(action==="save" && !currentReader.hasUnsavedChanges)return qsTr("The document has no unsaved changes.");
        if(action==="flattened") {
            const info=currentReader.data.document_info;
            if(!info)return qsTr("Reading the document's export options…");
            if(info.is_encrypted)return qsTr("Flattened copies are unavailable for encrypted PDFs.");
        }
        if(action==="filledForm" || action==="formValues") {
            const forms=currentReader.data.forms;
            if(!forms)return qsTr("Reading the document's form options…");
            if(forms.encrypted)return qsTr("Form exports are unavailable for encrypted PDFs.");
            if(!formPayload().length)return qsTr("There are no pending form values to write.");
            if(action==="formValues" && originalReadOnly)return readOnlyReason || qsTr("Signed originals are read-only. Save a copy instead.");
            if(action==="formValues" && pageEditsPending)return qsTr("Save the page or content changes before replacing form values in the original.");
            if(action==="formValues" && (markState.pdf_dirty || Object.keys(currentReader.noteDrafts).length || currentReader.editDrafts.content || pendingRedactions.length))
                return qsTr("Save the other document changes before writing only form values to the original.");
        }
        return "";
    }
    function performExportAction(action) {
        const reason=exportActionReason(action);
        if(reason.length){operationStatus=reason;return;}
        if(action==="save")saveDocument(false);
        else if(action==="saveAs")saveDocument(true);
        else if(action==="annotated")chooseExport("annotations");
        else if(action==="flattened")dialogs.showFlattenNotice();
        else if(action==="filledForm")chooseExport("forms");
        else if(action==="formValues")confirmReplace("forms");
        else if(action==="annotations")chooseExport("annotation-text");
        else if(action==="print")printDocument();
    }
    function prepareExportDialog() {
        const previous=exportContext;
        if(!previous || !previous.reader)return;
        const context=Object.assign({},previous,{
            generation:previous.reader.documentGeneration,
            pageEdits:!!(previous.reader.data.marks || {}).page_pending
        });
        exportContext=context;
        context.suggestionRequest=context.reader.submit("export_suggestion",{
            kind:context.kind,page_edits:context.pageEdits,
            bibtex:context.kind==="bibtex" ? context.text : "",pages:context.pages || []
        });
    }
    function exportDialogPrepared(owner,id,result,error) {
        const context=exportContext;
        if(!context || context.reader!==owner || context.suggestionRequest!==id)return;
        if(error.length || context.generation!==owner.documentGeneration) {
            exportContext=null;
            if(context.externalReload)externalReload.cancel(error || qsTr("The document changed; the current version was kept."));
            if(context.closeTicket===closeOperation)cancelCloseOperation("");
            operationStatus=error || qsTr("The document changed. Choose the export again.");return;
        }
        dialogs.openSaveDialog(result);
    }
    function setAnnotationExportFormat(index) {
        if(!exportContext || exportContext.kind!=="annotation-text")return;
        if(index!==0 && index!==1)return;
        const kind=index===1 ? "csv" : "markdown";
        exportContext=Object.assign({},exportContext,{kind:kind,text:exportContext.textOptions[kind]});
    }
    function chooseExport(kind) { chooseExportAt(kind,null); }
    function chooseExportAt(kind, page) {
        const owner=currentReader, epoch=owner.documentGeneration;
        if(placedTextController.deferAction(function(){
            if (root.currentReader===owner && owner && owner.documentGeneration===epoch)
                root.chooseExportAt(kind,page);
        }))return;
        if (secondaryRow==="edit" && contentController.deferAction({kind:"export",value:kind})) return;
        if (["bibtex","markdown","csv","annotation-text"].indexOf(kind)<0 && blockXfaWrite()) return;
        if (kind === "properties" && !dialogs.informationDialog.canSaveProperties) {
            operationStatus = qsTr("Review the changed document properties before saving.");return;
        }
        exportKind = kind;
        exportContext = {
            reader: currentReader,
            kind: kind,
            generation: currentReader.documentGeneration,
            textOptions: kind==="annotation-text" ? {markdown:annotationExport("markdown"),csv:annotationExport("csv")} : null,
            forms: formPayload(),
            redactions: pendingRedactions.slice(),
            pages: page===null ? selectedPages.slice() : [page],
            properties: kind === "properties" ? dialogs.informationDialog.draft() : null,
            text: kind === "bibtex" ? bibtex : (kind === "markdown" || kind === "csv" ? annotationExport(kind) : "")
        };
        prepareExportDialog();
    }
    function chooseRedactionExport(owner, areas) {
        exportKind = "redactions";
        exportContext = {
            reader: owner,
            kind: "redactions",
            redactions: areas
        };
        prepareExportDialog();
    }
    function updateFormValue(id, value) {
        if (blockXfaWrite()) return;
        const next = Object.assign({}, formValues);
        const field = currentReader.data.forms ? currentReader.data.forms.fields.find(function (f) {
            return f.id === id;
        }) : null;
        if (!field || !field.editable)
            return;
        const same = field.kind === "text" ? value.text === (field.value || "") : field.kind === "checkBox" ? value.checked === field.checked : value.selected === (field.selected.length ? field.selected[0] : -1);
        if (same)
            delete next[id];
        else
            next[id] = Object.assign({
                field_id: id
            }, value);
        currentReader.setEditDraft("forms", next);
    }
    function formPayload() {
        return Object.keys(formValues).map(function (key) {
            return formValues[key];
        });
    }
    function editDocumentProperty(key, text) {
        if (!currentReader.data.document_info || xfaReadOnly || infoData.is_encrypted
                || ["title", "author", "subject", "keywords"].indexOf(key) < 0) return;
        const draft = Object.assign({}, currentReader.documentPropertiesDraft);
        draft[key] = text;
        currentReader.documentPropertiesDraft = draft;
    }
    function editMetadata(key, text) {
        const m = currentReader.data.metadata;
        if (!m || ["title", "authors", "venue", "year", "doi", "arxiv_id"].indexOf(key) < 0) return;
        const previous = currentReader.metadataDraft;
        const values = function(k) { return m[k].values.join(" "); };
        const draft = Object.assign({}, previous.values || {
            title: values("title"), authors: m.authors.values, venue: values("venue"),
            year: values("year"), doi: values("doi"), arxiv_id: values("arxiv_id")
        });
        draft[key] = key === "authors" ? text.split(/[;\r\n]+/).map(function(s) {
            return s.trim();
        }).filter(function(s) { return s.length; }) : text;
        // Preserve partial author separators and whitespace in the native editor;
        // only the shared generator formats the resulting BibTeX entry.
        const inputs = Object.assign({}, previous.texts || {});
        inputs[key] = text;
        currentReader.metadataDraft = {values: draft, texts: inputs};
        currentReader.submit("bibtex", {draft: draft});
    }
    function exportTo(url) {
        if (!session)
            return;
        const context = exportContext;
        if (!context) return;
        const owner = context.reader;
        if (!owner)
            return;
        if(context.generation!==undefined && context.generation!==owner.documentGeneration) {
            operationStatus=qsTr("The document changed. Choose the export again.");exportContext=null;return;
        }
        if(context.kind==="annotation-text") {
            operationStatus=qsTr("Choose Markdown or CSV before exporting annotation text.");return;
        }
        exportContext=null;
        const destination = session.localPath(url);
        if (context.kind === "document")
            {
                if(context.externalReload) {externalReload.saveTo(context,url);return;}
                const args=Object.assign({destination:destination,forms:context.forms},context.revision ? {expected_revision:context.revision} : {});
                if (context.closeTicket && context.closeTicket === closeOperation) closeCommand(context.closeTicket,"save_document_copy",args);
                else owner.submit("save_document_copy",args);
            }
        else if (context.kind === "redactions")
            owner.submit("save_redactions", {
                destination: destination,
                areas: context.redactions
            });
        else if (context.kind === "properties")
            owner.submit("save_properties", Object.assign({
                destination: destination
            }, context.properties));
        else if (context.kind === "flattened")
            owner.submit("save_flattened_copy",{destination:destination});
        else if (context.kind === "forms")
            owner.submit("save_forms", {
                destination: destination,
                values: context.forms
            });
        else if (context.kind === "extract")
            owner.submit("extract_pages", {
                destination: destination,
                pages: context.pages
            });
        else if (context.kind === "pages")
            owner.submit("save_current_edited_copy", {
                destination: destination
            });
        else if (context.kind === "bibtex")
            operationStatus = session.writeTextFile(url, context.text) || qsTr("BibTeX saved.");
        else if (context.kind === "markdown" || context.kind === "csv")
            operationStatus = session.writeTextFile(url, context.text) || qsTr("Annotations exported.");
        else
            owner.submit("save_current_annotations", {
                destination: destination
            });
    }
    function annotationPayload() {
        return {
            annotations: [],
            bookmarks: [],
            updates: [],
            deletions: []
        };
    }
    function annotationExport(format) {
        const quote = function (s) {
            return '"' + String(s || "").replace(/"/g, '""') + '"';
        };
        if (format === "csv")
            return "page,kind,text\r\n" + annotations.map(function (a) {
                return (a.page + 1) + "," + quote(a.kind) + "," + quote(a.note || a.contents);
            }).join("\r\n") + "\r\n";
        return "# " + currentReader.title + "\n\n" + annotations.map(function (a) {
            return "## Page " + (a.page + 1) + " · " + a.kind + "\n\n" + (a.note || a.contents || "") + "\n";
        }).join("\n");
    }
    property var replacementContext: null
    function confirmReplace(kind) {
        if(placedTextController.deferAction(function(){root.confirmReplace(kind);}))return;
        if(secondaryRow==="edit" && contentController.deferAction({kind:"replace",value:kind}))return;
        if (blockXfaWrite()) return;
        if (originalReadOnly) {
            operationStatus = readOnlyReason;
            return;
        }
        if(kind==="properties" && !dialogs.informationDialog.canReplaceProperties) {
            operationStatus=dialogs.informationDialog.propertiesReplaceReason || qsTr("Review the changed document properties before saving.");return;
        }
        if(kind==="forms") {
            const reason=exportActionReason("formValues");
            if(reason.length){operationStatus=reason;return;}
        }
        replacementContext={reader:currentReader,generation:currentReader.documentGeneration,kind:kind,
            forms:formPayload(),properties:kind==="properties" ? dialogs.informationDialog.draft() : null};
        dialogs.confirmReplacement(kind);
    }
    function performReplace(kind) {
        const context=replacementContext;replacementContext=null;
        if(!context || context.kind!==kind || context.reader!==currentReader || context.generation!==currentReader.documentGeneration) {
            operationStatus=qsTr("The document changed. Review the replacement again.");return;
        }
        if (blockXfaWrite()) return;
        if (originalReadOnly) {
            operationStatus = readOnlyReason;
            return;
        }
        dialogs.flushAnnotation();
        dialogs.annotationDialog.close();
        if (kind === "pages")
            currentReader.submit("page_apply");
        else if (kind === "properties") {
            const draft=dialogs.informationDialog.draft();
            if(!dialogs.informationDialog.canReplaceProperties || ["title","author","subject","keywords"].some(function(key){return draft[key]!==context.properties[key];})) {
                operationStatus=dialogs.informationDialog.propertiesReplaceReason || qsTr("The properties changed. Review the replacement again.");return;
            }
            currentReader.submit("replace_properties", context.properties);
        }
        else if (kind === "forms") {
            const reason=exportActionReason("formValues");
            if(reason.length){operationStatus=reason;return;}
            if(JSON.stringify(context.forms)!==JSON.stringify(formPayload())) {
                operationStatus=qsTr("The form values changed. Review the replacement again.");return;
            }
            // The unified save owns the source/cache identity change and reopening,
            // including when this reader is no longer the active tab on completion.
            saveDocument(false);
        }
        else
            currentReader.submit("replace_current_annotations");
    }
    function saveAiCredential(account, key) {
        if (session)
            session.credentials.write(account, key);
    }
    function removeAiCredential(account) {
        if (session)
            session.credentials.remove(account);
    }
    readonly property bool aiConnectionReady: !session || session.chatGptAccounts.connectionReady
    function refreshAiConnection() {
        const accounts=session ? session.chatGptAccounts : null;
        if(!accounts)return true;
        if(!accounts.refreshConnection()) {operationStatus=accounts.status;return false;}
        if(!accounts.connectionReady) {operationStatus=accounts.connectionModeNote;return false;}
        return true;
    }
    function beginAiPreparation() {
        if(!aiOutputLanguageValid) {
            operationStatus=qsTr("Choose a supported output language in Settings before preparing a new AI request.");
            return false;
        }
        const accounts=session ? session.chatGptAccounts : null;
        const revision=accounts ? accounts.profileRevision : 0;
        if(!refreshAiConnection())return false;
        if(accounts && accounts.profileRevision!==revision) {
            if(currentReader)currentReader.invalidateAiPlan();
            operationStatus=qsTr("The AI connection settings changed. Preview the request again.");return false;
        }
        return true;
    }
    function sameAiReviewPlan(first, second) {
        // This only retires stale UI intent. Native start remains the authority
        // for source, connection and exact request-plan validation.
        return !!first && !!second && JSON.stringify(first)===JSON.stringify(second);
    }
    function aiTaskReviewIsCurrent(ticket) {
        if(!ticket || !ticket.reader || ticket.reader!==currentReader
                || ticket.generation!==ticket.reader.documentGeneration
                || ticket.workflowRevision!==aiReviewRevision
                || closeApproved || closeOperation || closingTab!==-2 || dialogs.closePromptVisible)return false;
        if(ticket.purpose==="document-reading") {
            const state=ticket.reader.documentReading;
            return state.phase==="preview" && state.token===ticket.token && sameAiReviewPlan(state.plan,ticket.plan)
                && (!documentReadingPopup.gateMode || prereadingWorkflow.mayStart(ticket.reader));
        }
        if(!foregroundAiIsReady(ticket.reader,ticket.plan))return false;
        if(ticket.purpose==="term") {
            const state=ticket.reader.readingTerm.state;
            return state.phase==="preview" && sameAiReviewPlan(state.plan,ticket.plan);
        }
        const state=ticket.reader.aiState;
        if(ticket.purpose === "note-update" && (ticket.token !== ticket.reader.aiPreviewRevision
                || !ticket.plan || ticket.plan.note_id !== ticket.reader.aiPreviewNoteId
                || ticket.reader.hasUnsavedReadingNotes || ticket.reader.readingNoteSaving))return false;
        return !state.running && !state.planSent && sameAiReviewPlan(state.plan,ticket.plan);
    }
    function dispatchAiTaskFromUi(owner, plan, purpose, token) {
        const ticket={reader:owner,plan:plan,generation:owner ? owner.documentGeneration : 0,
            purpose:purpose || "assistant",token:token || "",workflowRevision:aiReviewRevision};
        if(!aiTaskReviewIsCurrent(ticket)) {
            operationStatus=qsTr("The task changed. Prepare it again before sending.");return false;
        }
        if(requiresAiTaskReview)return aiTaskReview.open(ticket);
        return sendAi(owner,plan,ticket.purpose,ticket.token);
    }
    readonly property var aiTaskReviewTicket:aiTaskReview ? aiTaskReview.ticket : null
    function cancelAiTaskReview(owner,purpose) {
        const ticket=aiTaskReview ? aiTaskReview.ticket : null;
        if(ticket && ticket.reader===owner && ticket.purpose===purpose)aiTaskReview.cancel();
    }
    function startPreparedAi(owner,key,plan,purpose,token) {
        if(purpose==="summary-continuation" && !summaryWorkflow.accepts(owner,plan))return false;
        if(!owner || !refreshAiConnection() || !owner || !aiConnectionMatches(plan))return false;
        if(purpose==="document-reading" && documentReadingPopup.gateMode && !prereadingWorkflow.mayStart(owner))return false;
        if(purpose!=="document-reading" && !foregroundAiIsReady(owner,plan))return false;
        if(purpose==="term")return owner.startAiTerm(key,plan);
        return purpose==="document-reading" ? owner.startDocumentReading(key,plan,token) : owner.startAi(key,plan);
    }
    function aiConnectionMatches(plan) {
        if(!plan)return false;
        const accounts=session ? session.chatGptAccounts : null;
        if(!accounts)return !plan.chatgpt_account;
        return accounts.connectionReady && (accounts.connectionMode==="legacy"
            || (accounts.connectionMode==="chatGPT")===!!plan.chatgpt_account);
    }
    function abandonTermCredential(owner,plan) {
        if(pendingAiPurpose==="term" && pendingAiReader===owner && plan && plan.term_token
                && pendingAiPlan && pendingAiPlan.term_token===plan.term_token) {
            if(dialogs.credentialDialog.visible)dialogs.credentialDialog.reject();
            credentialReadId=-1;pendingAiReader=null;pendingAiPlan=null;pendingAiToken="";
        }
    }
    function abandonNoteUpdateCredential(owner,token) {
        if (pendingAiPurpose !== "note-update" || pendingAiReader !== owner || pendingAiToken !== token) return;
        credentialReadId=-1; pendingAiReader=null; pendingAiPlan=null; pendingAiToken="";
        if (dialogs.credentialDialog.visible) dialogs.credentialDialog.reject();
    }
    function clearPendingSummaryCredential() {
        if(!pendingAiPlan || !pendingAiPlan.summary_review)return;
        credentialReadId=-1;pendingAiPlan=null;pendingAiReader=null;pendingAiToken="";
        if(dialogs.credentialDialog.visible)dialogs.credentialDialog.reject();
    }
    function abandonStaleSummaryCredential() {
        if(pendingAiPlan && pendingAiPlan.summary_review && (!pendingAiReader
                || pendingAiReader!==currentReader || !pendingAiReader.ownsDocumentSummary(pendingAiPlan)))
            clearPendingSummaryCredential();
    }
    onPendingAiReaderChanged:abandonStaleSummaryCredential()
    Connections {
        target:root.pendingAiReader
        function onAiStateChanged(){root.abandonStaleSummaryCredential();}
        function onDocumentChanged(){root.abandonStaleSummaryCredential();}
    }
    function abandonPrereadingCredential(owner,token) {
        if(pendingAiPurpose!=="document-reading" || pendingAiReader!==owner || pendingAiToken!==token)return;
        credentialReadId=-1;pendingAiReader=null;pendingAiPlan=null;pendingAiToken="";
        if(dialogs.credentialDialog.visible)dialogs.credentialDialog.reject();
    }
    function sendAi(owner, plan, purpose, token) {
        if(!owner || !plan)return false;
        const reject=function(message) {
            if(message)root.operationStatus=message;
            root.abandonSummaryApproval(owner,plan);
            return false;
        };
        if(purpose==="summary-continuation" && !summaryWorkflow.accepts(owner,plan))return false;
        if(purpose!=="document-reading" && !foregroundAiIsReady(owner,plan))
            return reject(aiTaskBusyMessage(owner));
        if(!refreshAiConnection() || !owner)return reject("");
        if(!aiConnectionMatches(plan))
            return reject(plan.chatgpt_account ? qsTr("Check the ChatGPT connection, then Preview and Send again.")
                : qsTr("The AI connection settings changed. Preview the request again."));
        if(plan.kind==="reading_summary" && plan.summary_review && !summaryWorkflow.approve(owner,plan))
            return reject(qsTr("The task changed. Prepare it again before sending."));
        if(plan.chatgpt_account) {
            const readingToken=purpose==="document-reading" ? token || "" : "";
            if(!session || purpose==="document-reading" && !readingToken
                    || !session.chatGptAccounts.send(owner,plan,readingToken))
                return reject(qsTr("Check the ChatGPT connection, then Preview and Send again."));
            return true;
        }
        if(plan.is_local) {
            if(!startPreparedAi(owner,"local",plan,purpose,token || ""))
                return reject(qsTr("The request changed or the document is busy. Preview and Send again."));
        } else {
            pendingAiReader=owner;
            pendingAiPlan=plan;
            pendingAiPurpose=purpose || "assistant";pendingAiToken=token || "";
            credentialReadId=session ? session.credentials.read(plan.base_url) : -1;
            if(!session)dialogs.credentialDialog.open();
        }
        return true;
    }

    Connections {
        target: root.session ? root.session.chatGptAccounts : null
        function onConnectionModeChanged() {
            root.credentialReadId=-1;root.pendingAiReader=null;root.pendingAiPlan=null;root.pendingAiToken="";
            if(dialogs.credentialDialog.visible)dialogs.credentialDialog.reject();
            if(!root.session)return;
            root.session.credentials.clearSession();
            for(const tab of root.session.tabs) {
                const reader=tab.reader;
                reader.readingTerm.cancel();reader.cancelAi();reader.invalidateAiPlan();
                if(["preparing","preview","starting","reading"].indexOf(reader.documentReading.phase)>=0)
                    reader.stopDocumentReading();
            }
        }
        function onChatRequestFailed(reader, message) {
            if (reader === root.currentReader) root.operationStatus = message;
        }
        function onProfileChanged() {
            if (!root.session) return;
            const accounts = root.session.chatGptAccounts;
            for (const tab of root.session.tabs) {
                const reader = tab.reader;
                reader.readingTerm.cancel();
                const state = reader.aiState;
                if (state.running && state.responsePlan && state.responsePlan.chatgpt_account
                        && state.responsePlan.kind !== "inplace_translation" && state.responseView !== "summary_batch")
                    reader.cancelAi();
                const selection = (state.previewView === "summary" || state.previewView === "translation") && state.previewSelection;
                const layered = state.previewView === "summary" && state.previewLayeredSummary;
                if (state.previewChatGptAccount || (state.previewView === "chat" && accounts.useForChat)
                        || (selection && accounts.useForSelection) || (layered && accounts.useForLayeredSummaries)
                        || (state.previewWholeDocument && accounts.useForWholeDocument))
                    reader.invalidateAiPlan();
                const reading = reader.documentReading;
                if (reading.chatgpt_account && ["preparing","preview","starting","reading"].includes(reading.phase))
                    reader.stopDocumentReading();
            }
        }
    }
    onAiSettingsChanged: {
        const base=aiSettings.baseUrl || "";
        if(base!==credentialSessionBaseUrl){
            credentialSessionBaseUrl=base;
            if(session)session.credentials.clearSession();
        }
        credentialReadId=-1;pendingAiReader=null;pendingAiPlan=null;
        if (session)
            for (const tab of session.tabs) {
                tab.reader.readingTerm.cancel();
                tab.reader.invalidateAiPlan();
                tab.reader.invalidateDocumentReadingPreview();
            }
        else if (currentReader) {
            currentReader.readingTerm.cancel();
            currentReader.invalidateAiPlan();
            currentReader.invalidateDocumentReadingPreview();
        }
    }
    property int requestedPage: -1
    property real requestedY: 0
    property double credentialReadId: -1
    property string credentialSessionBaseUrl: ""
    property var pendingAiReader: null
    property var pendingAiPlan: null
    property string pendingAiPurpose:"assistant"
    property string pendingAiToken:""

    Action {
        objectName:"documentReadingAction"
        text:qsTr("Document Reading…")
        shortcut:root.readerKeyboardEnabled ? "Ctrl+Shift+K" : ""
        enabled:currentReader.pageCount>0 && !currentReader.snapshotReadOnly
        onTriggered:root.openDocumentReading()
    }

    Action {
        objectName: "toggleAiPanelAction"
        text: qsTr("AI Assistant")
        shortcut: root.commandActive ? (root.readerKeyboardEnabled ? "Ctrl+Shift+A" : "") : ""
        enabled: currentReader.pageCount > 0
        onTriggered: root.showAiPanel(!root.aiPanelVisible)
    }
    Action {
        id: openAction
        text: qsTr("Open PDF…")
        shortcut: root.commandActive ? (root.readerKeyboardEnabled ? StandardKey.Open : "") : ""
        onTriggered: fileDialog.open()
    }
    Action {
        id: saveDocumentAction
        objectName: "saveDocumentAction"
        text: qsTr("Save")
        shortcut: root.commandActive ? (root.readerKeyboardEnabled ? StandardKey.Save : "") : ""
        enabled: currentReader.pageCount > 0 && currentReader.pendingCommands === 0 && !root.positionRestoring && !root.xfaReadOnly && !root.closeOperation && !root.pendingDocumentSave && (currentReader.hasUnsavedChanges || root.originalReadOnly)
        onTriggered: root.saveDocument()
    }
    Action {
        id: saveDocumentAsAction
        objectName: "saveDocumentAsAction"
        text: qsTr("Save As…")
        shortcut: root.commandActive ? (root.readerKeyboardEnabled ? StandardKey.SaveAs : "") : ""
        enabled: currentReader.pageCount > 0 && currentReader.pendingCommands === 0 && !root.positionRestoring && !root.xfaReadOnly && !root.closeOperation && !root.pendingDocumentSave
        onTriggered: root.saveDocument(true)
    }
    Action {
        id: quitAction
        text: qsTr("Quit")
        shortcut: root.commandActive ? (StandardKey.Quit) : ""
        onTriggered: if (root.session)
            root.session.requestQuit()
        else
            root.close()
    }
    Action {
        id: focusModeAction
        objectName: "focusModeAction"
        text: root.focusReadingMode ? qsTr("Exit Focus Mode") : qsTr("Enter Focus Mode")
        shortcut: root.commandActive ? (root.readerKeyboardEnabled ? "Ctrl+Shift+F" : "") : ""
        enabled: root.currentReader.pageCount > 0
        onTriggered: root.toggleFocusReadingMode()
    }
    Action {
        id: performanceAction
        objectName: "performanceAction"
        text: root.performancePanelVisible ? qsTr("Hide Performance Panel") : qsTr("Show Performance Panel")
        shortcut: root.readerKeyboardEnabled ? "Ctrl+Alt+P" : ""
        enabled: root.currentReader.pageCount > 0
        onTriggered: {
            root.setFocusReadingMode(false);
            if (root.performancePanelVisible) root.hidePerformancePanel();
            else root.showPerformancePanel();
        }
    }
    Action {
        id: focusModeBorderAction
        objectName: "focusModeBorderAction"
        text: qsTr("Show Focus Mode Border")
        checkable: true
        checked: root.showFocusModeBorder
        onTriggered: root.setFocusModeBorder(checked)
    }
    Action {
        id: settingsAction
        objectName: "settingsAction"
        text: qsTr("Settings…")
        // Some Linux themes map Preferences to a dedicated hardware Settings key.
        shortcut: root.commandActive ? (root.readerKeyboardEnabled ? "Ctrl+," : "") : ""
        onTriggered: root.showSettings()
    }
    Action {
        id: detachTabAction
        objectName: "moveTabToNewWindowAction"
        text: qsTr("Move Tab to New Window")
        enabled: !!root.session && currentReader.pageCount>0 && !root.session.tabTransferInProgress
        onTriggered: root.session.detachActiveTab()
    }
    Action {
        id: zoomIn
        text: qsTr("Zoom In")
        enabled: currentReader.pageCount > 0
        onTriggered: root.zoomBy(1.2)
    }
    Action {
        id: zoomOut
        text: qsTr("Zoom Out")
        enabled: currentReader.pageCount > 0
        onTriggered: root.zoomBy(1 / 1.2)
    }
    Action {
        id: fitAction
        text: qsTr("Fit Width")
        enabled: currentReader.pageCount > 0 && !root.textViewVisible
        onTriggered: root.fitWidth()
    }
    Action {
        id: fitPageAction
        text: qsTr("Fit Page")
        enabled: fitAction.enabled
        onTriggered: root.fitPage()
    }
    Action {
        id: actualAction
        text: qsTr("Actual Size")
        enabled: currentReader.pageCount > 0 && !root.textViewVisible
        onTriggered: {
            root.actualSize();
        }
    }
    Action {
        id: readPageTextAction
        objectName: "readPageTextAction"
        text: qsTr("Read Page Text")
        shortcut: root.commandActive ? (root.readerKeyboardEnabled ? "Ctrl+Shift+R" : "") : ""
        enabled: currentReader.pageCount > 0
        checkable: true
        checked: root.textViewVisible
        onTriggered: root.setTextViewEnabled(!root.textViewVisible)
    }
    // Qt 6.8 can hang resolving Action shortcuts inside a third-level submenu.
    // Keep these shortcuts on the pane and dispatch the same menu actions.
    Shortcut {
        sequences: [StandardKey.ZoomIn]
        enabled: root.commandActive && root.readerKeyboardEnabled && zoomIn.enabled
        onActivated: zoomIn.trigger()
    }
    Shortcut {
        sequences: [StandardKey.ZoomOut]
        enabled: root.commandActive && root.readerKeyboardEnabled && zoomOut.enabled
        onActivated: zoomOut.trigger()
    }
    Shortcut {
        sequence: "Ctrl+9"
        enabled: root.readerAccelerators && fitAction.enabled
        onActivated: fitAction.trigger()
    }
    Shortcut {
        sequence: "Ctrl+Shift+9"
        enabled: root.readerAccelerators && fitPageAction.enabled
        onActivated: fitPageAction.trigger()
    }
    Shortcut {
        sequence: "Ctrl+0"
        enabled: root.commandActive && root.readerKeyboardEnabled && actualAction.enabled
        onActivated: actualAction.trigger()
    }
    Shortcut {
        sequence: "Ctrl+1"
        enabled: root.readerAccelerators && continuousAction.enabled
        onActivated: continuousAction.trigger()
    }
    Shortcut {
        sequence: "Ctrl+3"
        enabled: root.readerAccelerators && facingAction.enabled
        onActivated: facingAction.trigger()
    }
    Shortcut {
        sequences: root.continuousScrolling ? ["PgDown", "Ctrl+Right"] : ["Ctrl+Right"]
        enabled: root.readerPageNavigationEnabled
        onActivated: root.turnPage(true)
    }
    Shortcut {
        sequences: root.continuousScrolling ? ["PgUp", "Ctrl+Left"] : ["Ctrl+Left"]
        enabled: root.readerPageNavigationEnabled
        onActivated: root.turnPage(false)
    }
    Shortcut {
        sequence: "PgDown"
        enabled: root.readerPageNavigationEnabled && !root.continuousScrolling && !root.effectiveOverviewVisible
        onActivated: canvas.turnScreen(true)
    }
    Shortcut {
        sequence: "PgUp"
        enabled: root.readerPageNavigationEnabled && !root.continuousScrolling && !root.effectiveOverviewVisible
        onActivated: canvas.turnScreen(false)
    }
    Shortcut {
        sequence: "Ctrl+Home"
        enabled: root.readerPageNavigationEnabled
        onActivated: root.navigate(0)
    }
    Shortcut {
        sequence: "Ctrl+End"
        enabled: root.readerPageNavigationEnabled
        onActivated: root.navigate(currentReader.pageCount - 1)
    }
    Shortcut {
        enabled: root.documentKeysEnabled
        sequence: "Ctrl+L"
        onActivated: root.focusPageNumber()
    }
    Shortcut {
        enabled: root.documentKeysEnabled && root.readerAccelerators
        sequences: ["Ctrl+B", "Ctrl+Alt+S"]
        onActivated: root.toggleSidebar()
    }
    Shortcut {
        enabled: root.matchKeysEnabled
        sequence: "Ctrl+G"
        onActivated: root.stepSearch(1)
    }
    Shortcut {
        enabled: root.matchKeysEnabled
        sequence: "Ctrl+Shift+G"
        onActivated: root.stepSearch(-1)
    }
    function toggleFullScreen() {
        nativeWindow.visibility = nativeWindow.visibility === Window.FullScreen ? Window.Windowed : Window.FullScreen;
    }
    Shortcut {
        enabled: root.documentKeysEnabled
        sequence: "F11"
        onActivated: root.toggleFullScreen()
    }
    Shortcut {
        sequences: [StandardKey.Copy]
        // A pane tab keeps keyboard focus for tab navigation without losing Copy.
        enabled: root.documentKeysEnabled && ((!!root.selection || root.movableObject(root.selectedAnnotation)) && root.activeFocusItem
            && (["pdfPointer","documentSelectionPointer"].indexOf(root.activeFocusItem.objectName)>=0 || root.activeFocusItem.tabReader === root.currentReader))
        onActivated: {
            if (root.selection) root.copySelection();
            else root.copyObject(root.selectedAnnotation);
        }
    }
    Shortcut {
        sequences: [StandardKey.Paste]
        enabled: root.documentKeysEnabled && !root.readingTextInputActive && root.canPasteObject
                 && !root.effectiveOverviewVisible && !root.textViewVisible && !dialogs.selectionMenu.visible
        onActivated: root.pasteObject(canvas.objectPastePoint(),true)
    }
    Shortcut {
        enabled: root.documentKeysEnabled
        sequences: [StandardKey.Find]
        onActivated: root.focusSearch()
    }
    Shortcut {
        enabled: root.documentKeysEnabled
        sequence: "Ctrl+D"
        onActivated: root.addBookmark()
    }
    Shortcut {
        enabled: root.documentKeysEnabled
        sequence: "Ctrl+W"
        autoRepeat:false
        onActivated:root.closeCurrentTabOrWindow()
    }
    Shortcut {
        enabled: root.documentKeysEnabled
        sequence: "Ctrl+Tab"
        onActivated: if (root.session && root.session.tabs.length)
            if (root.splitHost && root.splitHost.sharedDocumentChrome) root.splitHost.cycleSplitTabs();
            else root.selectReaderTab((root.session.activeIndex + 1) % root.session.tabs.length)
    }
    function readerHasDocument(owner) {
        return !!owner && (owner.fileUrl.toString().length>0 || owner.pageCount>0 || owner.loading
            || owner.hasUnsavedChanges || owner.hasUnsavedReadingNotes || owner.chatDraftPending);
    }
    function lastDocumentTab(workspace) {
        for(let i=workspace.tabs.length-1;i>=0;--i)if(readerHasDocument(workspace.tabs[i].reader))return i;
        return -1;
    }
    function closeCurrentTabOrWindow() {
        if(!session || session.tabTransferInProgress)return;
        // Qt keeps one empty ReaderController after the final document closes.
        // It is a homepage placeholder, rather than another document to replace.
        if(session.activeIndex>=0 && (readerHasDocument(currentReader) || session.tabs.length>1)) {
            requestCloseTab(session.activeIndex);return;
        }
        const parked=lastDocumentTab(session);
        if(parked>=0){selectReaderTab(parked);return;}
        if(splitHost && splitHost.splitMode==="document") {
            const other=root===splitHost.readerPane?splitHost.secondaryPane:splitHost.readerPane;
            if(other && lastDocumentTab(other.session)>=0){splitHost.activatePane(other);other.focusReadingView();return;}
        }
        nativeWindow.close();
    }
    function focusSearch() {
        if(currentReader.pageCount===0)return;
        if (secondaryRow==="edit" && contentController.deferAction({kind:"search"})) return;
        setFocusReadingMode(false);overviewVisible=false;
        if (editInspectorVisible || fillInspectorVisible) setSecondaryRow("",true);
        searchVisible=true;
        Qt.callLater(function(){const field=findSearchField();if(field && field.visible){field.forceActiveFocus();if(!field.inputMethodComposing)field.selectAll();}});
    }
    function findSearchField() {
        return chromeSearchField && chromeSearchField.visible ? chromeSearchField : searchPane.field;
    }
    property var chromeSearchField: null

    Shortcut {
        sequences: [StandardKey.Undo]
        enabled: root.documentKeysEnabled && (!root.readingTextInputActive)
        onActivated: root.undo()
    }
    Shortcut {
        sequences: [StandardKey.Redo]
        enabled: root.documentKeysEnabled && (!root.readingTextInputActive)
        onActivated: root.redo()
    }
    function cancelReadingInteraction() {
        if(aiContent.dismissHistory())return;
        if (focusReadingMode) {
            // Text editors own Escape; leaving the mode must not clear tools or selection.
            if (readingTextInputActive) return;
            setFocusReadingMode(false);
            return;
        }
        if(readerChrome.tabDragActive){cancelTabReorder();return;}
        if(activeFocusItem && activeFocusItem.inputMethodComposing)return;
        if(documentCanvas.dragPreview.active){documentCanvas.dragPreview.cancel();cancelContentGesture();return;}
        if(placedTextController.waitingForCreation)placedTextController.cancelPendingCreation();
        if(placedTextController.current){placedTextController.finish(true);return;}
        if(contentController.inlineEditing && contentController.textDraft){contentController.discard();return;}
        if(aiRegionCard.visible){aiRegionCard.close();return;}
        if(regionNotes.active){regionNotes.close();return;}
        if(previewController && previewController.visible){previewController.close();return;}
        if(regionSelecting){cancelRegionSelection();return;}
        const input=activeFocusItem;
        if(readingTextInputActive && input!==findSearchField() && (!input || input.objectName!=="aiQuestion"))return;
        if(dismissLatestReaderLayer())return;
        root.cancelTabReorder();
        root.cancelRegionSelection();
        if (root.previewController && root.previewController.visible)
            root.previewController.close();
        root.cancelErase();
        root.clearFillTool();
        root.annotationDraft = null;
        root.redactionDraft = null;
        root.selectedAnnotation = null;
        root.selection = null;
        root.overviewVisible = false;
    }
    Shortcut {
        objectName: "readingCancelShortcut"
        enabled: root.documentKeysEnabled && (!root.focusReadingMode
            || !root.readingTextInputActive)
        sequence: "Escape"
        autoRepeat:false
        onActivated: root.cancelReadingInteraction()
    }
    readonly property alias tabInfoAction: infoAction
    readonly property alias tabSplitAction: splitDocumentAction
    readonly property alias tabSaveAction: saveDocumentAction
    readonly property alias tabCopyAction: saveDocumentAsAction
    readonly property alias tabReduceAction: reduceAction

    function toggleApplicationMenu() {
        if (lyraMenu.visible) lyraMenu.dismiss();
        else showApplicationMenu(null);
    }
    onCommandActiveChanged: if (!commandActive && lyraMenu && lyraMenu.visible) lyraMenu.dismiss()
    readonly property bool appMenuOpen: lyraMenu.visible || mainFileMenu.visible || mainViewMenu.visible
    function showApplicationMenu(section) {
        if (!commandActive || windowInputBlocked || readerDialogVisible) return;
        if (focusReadingMode) setFocusReadingMode(false);
        const anchor = nativeWindow.lyraMenuAnchor;
        anchor.forceActiveFocus(Qt.MenuBarFocusReason);
        lyraMenu.popup(anchor, 0, anchor.height + 4);
        if (section && lyraMenu.visible) {
            for (let i = 0; i < lyraMenu.count; ++i) {
                if (lyraMenu.menuAt(i) !== section) continue;
                lyraMenu.select(i);
                section.open();
                break;
            }
        }
    }
    Shortcut {
        sequence: "F10"
        enabled: root.documentKeysEnabled && !root.readerDialogVisible
        onActivated: root.showApplicationMenu(null)
    }
    Shortcut {
        sequence: "Alt+F"
        enabled: root.documentKeysEnabled && !root.readerDialogVisible
        onActivated: root.showApplicationMenu(mainFileMenu)
    }
    Shortcut {
        sequence: "Alt+V"
        enabled: root.documentKeysEnabled && !root.readerDialogVisible
        onActivated: root.showApplicationMenu(mainViewMenu)
    }
    Dialog {
        id: aboutLyra
        implicitWidth: 300
        objectName: "aboutLyraReader"
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("About LyraReader")
        standardButtons: Dialog.Ok
        contentItem: Label {
            text: qsTr("LyraReader\nNative PDF reader for Linux")
            color: theme.textPrimary
            font.pixelSize: 14
        }
        background: Rectangle { color: theme.raisedBg; radius: 10; border.color: theme.border }
    }
    LyraMenu {
        id: lyraMenu
        objectName: "lyraMenu"
        title: qsTr("Lyra menu")
        parent: root.nativeWindow.lyraMenuAnchor
        theme: root.colors
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
        LyraMenuItem {
            action: openAction
            text: qsTr("Open File…")
            shortcutLabel: "Ctrl+O"
            icon.source: "qrc:/icons/folder.svg"
        }
        LyraMenu {
            id: recentMenu
            objectName: "openRecentMenu"
            title: qsTr("Open Recent")
            icon.source: "qrc:/icons/history.svg"
            icon.width: 14; icon.height: 14
            enabled: !!root.session && root.session.recentDocuments.length > 0
            width: Math.min(320, root.nativeWindow.width - 20)
            // Keep the item under the pointer stable if another window publishes recents.
            property var entries: []
            onAboutToShow: {
                const urls = root.session.recentDocuments.slice(0, 15).map(entry => String(entry.url));
                const names = urls.map(url => url.split("/").pop());
                entries = urls.map(function(url, index) {
                    const path = url.split("/");
                    const name = names.indexOf(names[index]) === names.lastIndexOf(names[index])
                        ? names[index] : path.slice(-2).join("/");
                    // URL components may include non-UTF-8 filesystem bytes.
                    try { return { url: url, name: decodeURIComponent(name) }; }
                    catch (error) { return { url: url, name: name }; }
                });
            }
            Instantiator {
                model: recentMenu.entries
                delegate: LyraMenuItem {
                    required property var modelData
                    objectName: "recentFileMenuItem"
                    text: modelData.name
                    contentItem: Text {
                        text: parent.text
                        textFormat: Text.PlainText
                        color: parent.foreground
                        font: parent.font
                        elide: Text.ElideMiddle
                        verticalAlignment: Text.AlignVCenter
                    }
                    ToolTip.visible: hovered
                    ToolTip.text: modelData.url
                    onTriggered: root.session.openFile(modelData.url)
                }
                onObjectAdded: function(index, object) { recentMenu.insertItem(index, object); }
                onObjectRemoved: function(index, object) { recentMenu.removeItem(object); }
            }
        }
        LyraMenuSeparator {}
        LyraMenu {
            id: mainFileMenu
            objectName: "fileMenu"
            title: qsTr("File")
            icon.source: "qrc:/icons/document.svg"
            icon.width: 14; icon.height: 14
            LyraMenuItem { action: saveDocumentAction; shortcutLabel: "Ctrl+S"; icon.source: "qrc:/icons/arrow-down.svg" }
            LyraMenuItem { action: saveDocumentAsAction; shortcutLabel: "Ctrl+Shift+S"; icon.source: "qrc:/icons/copy.svg" }
            LyraMenuItem {
                icon.source: "qrc:/icons/export.svg"
                action: Action {
                    text: qsTr("Export Annotations…")
                    shortcut: root.readerAccelerators ? "Ctrl+E" : ""
                    enabled: !root.exportActionReason("annotations").length
                    onTriggered: root.performExportAction("annotations")
                }
            }
            LyraMenuItem {
                icon.source: "qrc:/icons/print.svg"
                action: Action {
                    text: qsTr("Print…")
                    shortcut: root.readerAccelerators ? "Ctrl+P" : ""
                    enabled: !root.exportActionReason("print").length
                    onTriggered: root.performExportAction("print")
                }
            }
            LyraMenuItem {
                icon.source: "qrc:/icons/info.svg"
                action: Action {
                    id: infoAction
                    text: qsTr("Document Information…")
                    shortcut: root.readerAccelerators ? "Ctrl+Alt+I" : ""
                    enabled: root.currentReader.pageCount > 0
                    onTriggered: root.showDocumentInformation()
                }
            }
            LyraMenuItem {
                icon.source: "qrc:/icons/copy.svg"
                action: Action {
                    text: qsTr("Copy BibTeX")
                    shortcut: root.readerAccelerators ? "Ctrl+Shift+B" : ""
                    enabled: !!root.session && !!root.bibtex
                    onTriggered: root.session.copyText(root.bibtex)
                }
            }
            LyraMenuItem {
                objectName: "reduceFileSizeMenuItem"
                icon.source: "qrc:/icons/actual-size.svg"
                action: Action {
                    id: reduceAction
                    text: qsTr("Reduce File Size…")
                    enabled: currentReader.pageCount > 0 && !currentReader.loading && !root.originalReadOnly
                             && !root.xfaReadOnly && !root.infoData.is_encrypted && !root.pageEditBusy
                             && !root.pendingDocumentSave && !currentReader.pendingCommands
                    onTriggered: dialogs.reduceFileSize()
                }
            }
            LyraMenuItem { objectName:"reloadDocumentMenuItem";icon.source: "qrc:/icons/history.svg";text:qsTr("Reload from Disk…");enabled:currentReader.pageCount>0 && !currentReader.pendingCommands && !externalReload.ticket;onTriggered:externalReload.check(true) }
            LyraMenuSeparator {}
            LyraMenuItem { action: detachTabAction; icon.source: "qrc:/icons/window.svg" }
            LyraMenu {
                id: moveWindowMenu
                objectName: "moveTabToWindowMenu"
                title: qsTr("Move Tab to Window")
                icon.source: "qrc:/icons/window.svg"
                icon.width: 14; icon.height: 14
                enabled: !!root.session && currentReader.pageCount>0 && !root.session.tabTransferInProgress
                width: Math.min(420,Math.max(220,root.width-32))
                property var destinations: []
                property var sourceReader: null
                property var sourceGeneration: null
                onAboutToShow: {sourceReader=root.currentReader;sourceGeneration=sourceReader.documentGeneration;destinations=root.session.tabTransferTargets();}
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
                        onTriggered: root.session.moveActiveTabToWindow(modelData.windowId,moveWindowMenu.sourceReader,moveWindowMenu.sourceGeneration)
                    }
                    onObjectAdded: function(index,object) {moveWindowMenu.insertItem(index,object);}
                    onObjectRemoved: function(index,object) {moveWindowMenu.removeItem(object);}
                }
                LyraMenuItem {text:qsTr("No other reader windows");enabled:false;visible:moveWindowMenu.destinations.length===0;height:visible ? implicitHeight : 0}
            }
        }
        LyraMenu {
            id: mainViewMenu
            objectName: "viewMenu"
            rowSpacing: root.nativeWindow.height < 500 ? 0 : 2
            title: qsTr("View")
            icon.source: "qrc:/icons/view.svg"
            icon.width: 14; icon.height: 14
            LyraMenuItem {
                text: qsTr("Go to Page… (Ctrl+L)")
                icon.source: "qrc:/icons/pages.svg"
                enabled: root.currentReader.pageCount > 0
                onTriggered: root.focusPageNumber()
            }
            LyraMenuItem {
                text: qsTr("Previous Page")
                icon.source: "qrc:/icons/back.svg"
                enabled: root.continuousScrolling ? root.currentPage > 0 : canvas.pageRows[root.currentPage] > 0
                onTriggered: root.turnPage(false)
            }
            LyraMenuItem {
                text: qsTr("Next Page")
                icon.source: "qrc:/icons/next.svg"
                enabled: root.continuousScrolling ? root.currentPage + 1 < root.currentReader.pageCount
                        : canvas.pageRows[root.currentPage] + 1 < canvas.rows.length
                onTriggered: root.turnPage(true)
            }
            LyraMenuItem {
                text: root.nativeWindow.visibility === Window.FullScreen ? qsTr("Exit Full Screen (F11)") : qsTr("Full Screen (F11)")
                icon.source: "qrc:/icons/window.svg"
                onTriggered: root.toggleFullScreen()
            }
            LyraMenuItem {
                text: qsTr("Last Message")
                icon.source: "qrc:/icons/info.svg"
                enabled: !!pageHud.message
                onTriggered: pageHud.showMessage()
            }
            LyraMenuSeparator {}
            LyraMenuItem { objectName: "focusModeMenuItem"; action: focusModeAction; icon.source: "qrc:/icons/focus-enter.svg" }
            LyraMenuItem { action: focusModeBorderAction; icon.source: "qrc:/icons/square.svg" }
            LyraMenuItem { action: performanceAction; icon.source: "qrc:/icons/overview.svg" }
            LyraMenuItem {
                objectName: "splitDocumentMenuItem"
                visible: !root.splitHost || !root.splitHost.splitOpen
                height: !root.splitHost || !root.splitHost.splitOpen ? implicitHeight : 0
                icon.source: "qrc:/icons/pages.svg"
                action: Action {
                    id: splitDocumentAction
                    text: qsTr("Split with Another Document")
                    shortcut: root.readerAccelerators ? "Ctrl+\\" : ""
                    enabled: !!root.session && !!root.splitHost && !root.splitHost.splitOpen && root.currentReader.pageCount > 0
                    onTriggered: root.splitHost.chooseSplitDocument()
                }
            }
            LyraMenuItem {
                objectName: "splitLyraMenuItem"
                visible: !root.splitHost || !root.splitHost.splitOpen
                height: !root.splitHost || !root.splitHost.splitOpen ? implicitHeight : 0
                icon.source: "qrc:/icons/glasses.svg"
                action: Action {
                    text: qsTr("Split with Lyra")
                    shortcut: root.readerAccelerators ? "Ctrl+Alt+\\" : ""
                    enabled: splitDocumentAction.enabled
                    onTriggered: root.splitHost.openSplit("lyra")
                }
            }
            LyraMenuItem {
                visible: swapAction.enabled
                height: swapAction.enabled ? implicitHeight : 0
                icon.source: "qrc:/icons/swap-panes.svg"
                action: Action {
                    id: swapAction
                    text: qsTr("Swap Split Panes")
                    shortcut: root.readerAccelerators ? "Ctrl+Alt+Shift+\\" : ""
                    enabled: !!root.splitHost && root.splitHost.splitMode === "document"
                    onTriggered: root.splitHost.swapSplitPanes()
                }
            }
            LyraMenuItem {
                objectName: "closeReaderSplitMenuItem"
                visible: closeSplitAction.enabled
                height: closeSplitAction.enabled ? implicitHeight : 0
                icon.source: "qrc:/icons/close.svg"
                action: Action {
                    id: closeSplitAction
                    text: root.splitHost && root.splitHost.sharedDocumentChrome ? qsTr("Unsplit") : qsTr("Close Split")
                    shortcut: root.readerAccelerators ? "Ctrl+Shift+\\" : ""
                    enabled: !!root.splitHost && root.splitHost.splitOpen
                    onTriggered: root.splitHost.unsplit()
                }
            }
            LyraMenuSeparator {}
            LyraMenuItem {
                action: readPageTextAction
                icon.source: "qrc:/icons/free-text.svg"
            }
            LyraMenu {
                title: qsTr("Zoom and Layout")
                icon.source: "qrc:/icons/fit-page.svg"
                icon.width: 14; icon.height: 14
                LyraMenuItem {
                    action: zoomIn
                    icon.source: "qrc:/icons/plus.svg"
                }
                LyraMenuItem {
                    action: zoomOut
                    icon.source: "qrc:/icons/minus.svg"
                }
                LyraMenuItem {
                    action: fitAction
                    icon.source: "qrc:/icons/fit-width.svg"
                }
                LyraMenuItem { action: fitPageAction; icon.source: "qrc:/icons/fit-page.svg" }
                LyraMenuItem {
                    action: actualAction
                    icon.source: "qrc:/icons/actual-size.svg"
                }
                LyraMenuItem {
                    icon.source: "qrc:/icons/pages.svg"
                    action: Action {
                        id: continuousAction
                        text: qsTr("Single Page")
                        enabled: fitAction.enabled
                        checkable: true
                        checked: root.layoutMode === "Continuous"
                        onTriggered: root.setPageLayout("Continuous")
                    }
                }
                LyraMenuItem {
                    icon.source: "qrc:/icons/view.svg"
                    action: Action {
                        id: facingAction
                        text: qsTr("Facing Pages")
                        enabled: fitAction.enabled
                        checkable: true
                        checked: root.layoutMode === "Facing"
                        onTriggered: root.setPageLayout("Facing")
                    }
                }
                LyraMenuItem {
                    text: qsTr("Continuous Scrolling")
                    icon.source: "qrc:/icons/pages.svg"
                    enabled: fitAction.enabled
                    checkable: true
                    checked: root.continuousScrolling
                    onTriggered: root.setContinuousScrolling(!root.continuousScrolling)
                }
                LyraMenuSeparator {}
                LyraMenuItem {
                    text: qsTr("Pages Sidebar")
                    icon.source: "qrc:/icons/sidebar.svg"
                    checkable: true
                    checked: root.sidebarVisible
                    onTriggered: root.toggleSidebar()
                }
            }
            LyraMenu {
                id: readingAppearanceMenu
                objectName: "paperAppearanceMenu"
                title: qsTr("Paper Appearance")
                icon.source: "qrc:/icons/document.svg"
                icon.width: 14; icon.height: 14
                ActionGroup { id: readingPresetGroup }
                Instantiator {
                    model: root.readingPresets
                    delegate: LyraMenuItem {
                        id: presetItem
                        required property var modelData
                        objectName: "paperPreset_" + modelData.id
                        action: Action {
                            text: presetItem.modelData.title
                            checkable: true
                            checked: root.paperAppearance===presetItem.modelData.id && root.appearance===presetItem.modelData.appearance
                            ActionGroup.group: readingPresetGroup
                            onTriggered: root.applyReadingPreset(presetItem.modelData.id)
                        }
                    }
                    onObjectAdded: function(index,object) {readingAppearanceMenu.insertItem(index,object);}
                    onObjectRemoved: function(index,object) {readingAppearanceMenu.removeItem(object);}
                }
            }
            LyraMenu {
                title: qsTr("Appearance")
                icon.source: "qrc:/icons/settings.svg"
                icon.width: 14; icon.height: 14
                ActionGroup {
                    id: appearanceGroup
                }
                LyraMenuItem {
                    action: Action {
                        text: qsTr("Light")
                        checkable: true
                        checked: root.appearance === "light"
                        ActionGroup.group: appearanceGroup
                        onTriggered: root.appearance = "light"
                    }
                }
                LyraMenuItem {
                    action: Action {
                        text: qsTr("Dark")
                        checkable: true
                        checked: root.appearance === "dark"
                        ActionGroup.group: appearanceGroup
                        onTriggered: root.appearance = "dark"
                    }
                }
                LyraMenuItem {
                    action: Action {
                        text: qsTr("Follow System")
                        checkable: true
                        checked: root.appearance === "system"
                        ActionGroup.group: appearanceGroup
                        onTriggered: root.appearance = "system"
                    }
                }
            }
        }
        LyraMenuSeparator {}
        LyraMenuItem {
            objectName: "settingsMenuItem"
            action: settingsAction
            shortcutLabel: "Ctrl+,"
            icon.source: "qrc:/icons/settings.svg"
        }
        LyraMenuItem {
            text: qsTr("About LyraReader")
            icon.source: "qrc:/icons/info.svg"
            onTriggered: aboutLyra.open()
        }
        LyraMenuSeparator {}
        LyraMenuItem {
            action: quitAction
            text: qsTr("Quit LyraReader")
            shortcutLabel: "Ctrl+Q"
            icon.source: "qrc:/icons/power.svg"
        }
    }
    header: ReaderChrome {
        id: readerChrome
        app: root
    }

    ColumnLayout {
        id: readerBody
        anchors.fill: parent
        spacing: 0
        Frame {
            visible: (currentReader.error.length > 0 || !!root.markState.error) && !currentReader.passwordRequired
            Layout.fillWidth: true
            background: Rectangle {
                color: theme.errorBg
            }
            RowLayout {
                anchors.fill: parent
                Label {
                    textFormat: Text.PlainText
                    text: qsTr("Error: %1").arg(currentReader.error || root.markState.error)
                    color: theme.errorFg
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                    Accessible.role: Accessible.AlertMessage
                }
                ToolButton {
                    objectName: "recoverAnnotationDrafts"
                    text: qsTr("Back Up && Start Fresh…")
                    visible: !!root.markState.can_recover
                    enabled: !currentReader.pendingCommands && !currentReader.loading && !currentReader.documentRevisionPending
                    onClicked: dialogs.recoverDrafts()
                }
                ToolButton {
                    text: qsTr("Dismiss")
                    onClicked: currentReader.dismissError()
                }
            }
        }
        Loader {
            id: backupNotice
            Layout.fillWidth: true
            property string dismissedPath: ""
            readonly property string backup: root.markState.recovery_backup || ""
            active: !!backup && dismissedPath !== backup
            visible: active
            sourceComponent: ReadingNotice {
                objectName: "annotationBackupNotice"
                app: root
                message: qsTr("Annotation drafts backed up to %1").arg(backupNotice.backup)
                onDismissed: backupNotice.dismissedPath = backupNotice.backup
            }
        }
        DocumentDraftBar {
            app: root
            Layout.fillWidth: true
        }
        RowLayout {
            id: readerColumns
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0
            SlidingPanel {
                id: leftDrawer
                objectName: "leftSidebarDrawer"
                leading: true
                reduceMotion: root.immediatePanelLayout
                expanded: !root.focusReadingMode && root.sidebarVisible && currentReader.pageCount > 0 && !(root.searchVisible && root.width < 950) && !((root.rightDrawerVisible || root.editInspectorVisible || root.fillInspectorVisible) && root.width < 1100)
                panelWidth: root.width < 850 ? 211 : 251
                ReaderSidebar {
                    objectName: "readerSidebar"
                    app: root
                    anchors.fill: parent
                    anchors.rightMargin: 1
                }
                Rectangle { x: parent.width - 1; width: 1; height: parent.height; color: theme.separator }
            }
            Item {
                id: readingArea
                // Cover both drawers in overview without resizing the hidden document.
                z: root.effectiveOverviewVisible ? 1 : 0
                objectName: "readingArea"
                Layout.fillWidth: true
                Layout.fillHeight: true
                Rectangle {
                    anchors.fill: parent
                    color: currentReader.pageCount > 0 ? theme.canvasBg : theme.emptyBg
                }
                DocumentCanvas {
                    id: canvas
                    anchors.fill: parent
                    app: root
                    visible: !root.effectiveOverviewVisible && !root.textViewVisible
                }
                PageTextView {
                    id: accessibleTextView
                    objectName: "pageTextView"
                    anchors.fill: parent
                    app: root
                    visible: root.textViewVisible && currentReader.pageCount > 0
                }
                PageOverview {
                    id: overviewContent
                    x: -readingArea.x
                    width: readerColumns.width
                    height: readingArea.height
                    app: root
                    visible: root.effectiveOverviewVisible && currentReader.pageCount > 0
                }
                WelcomeView {
                    id: welcomePage
                    anchors.fill: parent
                    visible: currentReader.pageCount === 0
                    app: root
                }
                DropArea {
                    anchors.fill: parent
                    onDropped: function (drop) {
                        if (drop.hasUrls && drop.urls.length > 0) {
                            if (root.session)
                                root.session.openFiles(drop.urls);
                            else
                                currentReader.openFile(drop.urls[0]);
                            drop.accepted = true;
                        }
                    }
                }
                SecondaryTools {
                    id:secondaryTools
                    objectName:"secondaryTools"
                    visible: !root.focusReadingMode
                    app:root
                    anchors.top:parent.top
                    x: presentedRow === "overview" ? -readingArea.x : 0
                    width: presentedRow === "overview" ? readerColumns.width : parent.width
                }
            }
            SlidingPanel {
                id: editDrawer
                objectName: "editSidebarDrawer"
                reduceMotion: root.immediatePanelLayout
                expanded: !root.focusReadingMode && root.editInspectorVisible
                panelWidth: Math.min(310, root.width * .4)
                ContentInspector { objectName: "contentInspector"; app: root; anchors.fill: parent }
            }
            SlidingPanel {
                id: fillDrawer
                objectName: "fillSidebarDrawer"
                reduceMotion: root.immediatePanelLayout
                expanded: !root.focusReadingMode && root.fillInspectorVisible
                panelWidth: Math.min(310, root.width * .4)
                FillSignInspector { objectName: "fillSignInspector"; app: root; anchors.fill: parent }
            }
            SlidingPanel {
                id: searchDrawer
                objectName: "searchSidebarDrawer"
                reduceMotion: root.immediatePanelLayout
                expanded: !root.focusReadingMode && root.searchVisible && currentReader.pageCount > 0 && !root.editInspectorVisible && !root.fillInspectorVisible
                panelWidth: Math.min(280, root.width / 3)
                SearchPanel { id: searchPane; objectName: "searchPanel"; app: root; anchors.fill: parent }
            }
            SlidingPanel {
                id: aiDrawer
                objectName: "aiSidebarDrawer"
                reduceMotion: root.immediatePanelLayout || root.assistantRelocating
                // Retain the outgoing surface while the drawer slides closed.
                property bool showPerformance: false
                expanded: !root.focusReadingMode && root.rightDrawerVisible && currentReader.pageCount > 0
                panelWidth: Math.min(root.aiPanelWidth, Math.min(520, Math.max(280, root.width - 360)))
                Pane {
                    id: aiDock
                    objectName: "aiDock"
                    anchors.fill: parent
                    onVisibleChanged: if (!visible) root.returnFocusFromAiPanel()
                    padding: 0
                    background: Rectangle { color: theme.sidebarBg }
                    ColumnLayout {
                        id: aiPanelContents
                        visible: root.assistantDetached || !aiDrawer.showPerformance
                        objectName: "assistantSurface"
                        anchors.fill: parent
                        spacing: 0
                        RowLayout {
                            objectName: "aiPanelHeader"
                            Layout.fillWidth: true; Layout.preferredHeight: 46; Layout.minimumHeight: 46; Layout.maximumHeight: 46
                            Layout.leftMargin: 16; Layout.rightMargin: 16
                            spacing: 8
                            LyraToolButton {
                                symbol: root.aiPanelMode === "notes" || root.aiPanelMode === "regions" ? "note" : aiContent.workspace === "chat" ? "chat" : aiContent.workspace === "translation" ? "translation-panel" : "document"
                                implicitWidth: 18; implicitHeight: 18; padding: 0; focusPolicy: Qt.NoFocus; hoverEnabled: false
                                icon.color: theme.accent; Accessible.ignored: true; background: null
                            }
                            Label {
                                objectName: "aiPanelHeaderTitle"
                                text: root.aiPanelMode === "notes" ? qsTr("Reading notes") : root.aiPanelMode === "regions" ? qsTr("Interleaf discussions") : aiContent.workspaceTitle
                                color: theme.textPrimary; font.pixelSize: 14; font.weight: Font.DemiBold; Layout.fillWidth: true; Layout.minimumWidth: 0; elide: Text.ElideRight
                            }
                            LyraToolButton {
                                objectName:"openLayeredSummaryHistory"
                                symbol:"history";text:qsTr("Task history")
                                visible:root.aiPanelMode==="assistant" && aiContent.workspace==="summary" && !aiContent.referenceSummary
                                enabled:!aiContent.running && !root.currentReader.pendingCommands
                                onClicked:aiContent.openHistory()
                            }
                            LyraToolButton {
                                id: taskMoreButton
                                objectName: "aiTaskMore"
                                symbol: "more"; text: aiContent.workspace === "translation" ? qsTr("More translation actions") : qsTr("More summary actions")
                                visible: root.aiPanelMode === "assistant" && (aiContent.referenceSummary || aiContent.referenceTranslation) && !aiContent.taskHistoryShown
                                onClicked: aiContent.openTaskMore(taskMoreButton)
                            }
                            LyraToolButton {
                                objectName: "copyAiReadingNotes"
                                symbol: "copy"; text: qsTr("Copy reading notes")
                                visible: root.aiPanelMode === "notes"
                                enabled: !!savedNotes.entries.length && !savedNotes.command
                                onClicked: savedNotes.copyAll()
                            }
                            LyraToolButton { visible:root.aiPanelMode!=="assistant" || aiContent.workspace==="translation"; symbol: "settings"; text: qsTr("Lyra AI settings"); onClicked: root.showSettingsPage("ai") }
                            LyraToolButton {
                                objectName: "moveLyraToSplit"
                                symbol: "split-view"
                                text: qsTr("Move to Split View")
                                visible: !!root.splitHost && !root.splitHost.splitOpen && root.currentReader.pageCount > 0
                                enabled: visible && !root.splitHost.splitIntent && !root.windowInputBlocked
                                onClicked: root.splitHost.openSplit("lyra")
                            }
                            LyraToolButton {
                                objectName: "closeAiPanel"; symbol: "close"
                                text: qsTr("Close AI panel (Ctrl+Shift+A)")
                                onClicked: root.showAiPanel(false)
                            }
                        }
                        Rectangle { Layout.fillWidth: true; height: 1; color: theme.separator }
                        AiPanel { id: aiContent; app: root; visible:root.aiPanelMode==="assistant"; Layout.fillWidth: true; Layout.fillHeight: true }
                        ReadingNotesSidebar {
                            id: savedNotes
                            app: root; Layout.fillWidth: true; Layout.fillHeight: true
                            onRequestUpdate: function(noteId) { aiContent.prepareReadingNoteUpdate(noteId); }
                        }
                        RegionNotes {id:regionNotes;app:root;Layout.fillWidth:true;Layout.fillHeight:true}
                        ReadingNotice {
                            app: root
                            message: aiContent.notice
                            Layout.fillWidth: true
                            onDismissed: aiContent.dismissNotice()
                        }
                    }
                    Loader {
                        anchors.fill: parent
                        active: aiDrawer.showPerformance && aiDrawer.visible
                        sourceComponent: PerformancePanel { app: root }
                    }
                    Rectangle {
                        width: 1; height: parent.height; color: theme.separator
                    }
                    MouseArea {
                        objectName: "aiPanelResizeHandle"
                        anchors.left: parent.left
                        width: 6; height: parent.height
                        cursorShape: Qt.SizeHorCursor
                        activeFocusOnTab: true
                        Accessible.name: aiDrawer.showPerformance
                            ? qsTr("Resize performance panel; Left widens, Right narrows")
                            : qsTr("Resize AI panel; Left widens, Right narrows")
                        property real pressedX: 0
                        property real initialWidth: 0
                        onPressed: function(mouse) {
                            pressedX = mapToItem(root.contentItem, mouse.x, mouse.y).x;
                            initialWidth = aiDock.width;
                        }
                        onPositionChanged: function(mouse) {
                            if (pressed) root.resizeAiPanel(initialWidth + pressedX - mapToItem(root.contentItem, mouse.x, mouse.y).x, false);
                        }
                        onReleased: root.resizeAiPanel(root.aiPanelWidth, true)
                        Keys.onLeftPressed: root.resizeAiPanel(root.aiPanelWidth + 20, true)
                        Keys.onRightPressed: root.resizeAiPanel(root.aiPanelWidth - 20, true)
                    }
                }
            }
        }
    }
    // Keep the page editor after the drawers in keyboard order, without
    // reserving a footer or covering a sidebar in either pane.
    ReaderPageHud {
        id: pageHud
        app: root
        x: readerColumns.x + readingArea.x
        y: readerColumns.y + readingArea.y
        width: readingArea.width
        height: readingArea.height
    }
    FileDialogNavigation {id:fileDialogNavigation}
    FileDialog {
        id: fileDialog
        objectName: "documentOpenDialog"
        title: qsTr("Open a PDF")
        nameFilters: [qsTr("PDF documents (*.pdf)"), qsTr("All files (*)")]
        fileMode: FileDialog.OpenFiles
        onCurrentFolderChanged: fileDialogNavigation.track(fileDialog,root.nativeWindow)
        onVisibleChanged: fileDialogNavigation.track(visible ? fileDialog : null,root.nativeWindow)
        onAccepted: {
            if (root.session)
                root.session.openFiles(selectedFiles);
            else if (selectedFiles.length)
                currentReader.openFile(selectedFiles[0]);
        }
    }
    PDFPasswordScreen {
        id: passwordDialog
        app: root
    }
    ReaderDialogs {
        id: dialogs
        app: root
    }
    Timer {
        id: searchTimer
        interval: 250
        onTriggered: root.runSearch()
    }
    Timer {
        id: positionTimer
        interval: 500
        onTriggered: root.saveReadingPosition()
    }
    Connections {
        target: root.session ? root.session.credentials : null
        function onFinished(id, operation, secret, error) {
            if (operation === "read" && id === root.credentialReadId && root.pendingAiReader) {
                if (secret.length) {
                    if (!root.startPreparedAi(root.pendingAiReader,secret,root.pendingAiPlan,root.pendingAiPurpose,root.pendingAiToken)) {
                        root.operationStatus = qsTr("The request changed or the document is busy. Preview and Send again.");
                        root.abandonSummaryApproval(root.pendingAiReader,root.pendingAiPlan);
                    }
                    root.pendingAiPlan = null;
                    root.pendingAiReader = null;
                } else {
                    root.operationStatus = error;
                    if(error.length){root.abandonSummaryApproval(root.pendingAiReader,root.pendingAiPlan);root.pendingAiReader=null;root.pendingAiPlan=null;}
                    else dialogs.credentialDialog.open();
                }
            } else if (operation === "write" || operation === "remove")
                root.operationStatus = error || qsTr("System keychain updated.");
        }
    }
    Connections {
        target: root.session
        function onAiReviewBeforeSendingChanged() {
            ++root.aiReviewRevision;
            root.credentialReadId=-1;
            if(dialogs.credentialDialog.visible)dialogs.credentialDialog.reject();
            root.pendingAiReader=null;root.pendingAiPlan=null;root.pendingAiToken="";
        }
        function onAiPrereadingPolicyChanged(){++root.prereadingPolicyRevision;}
        function onAiOutputLanguageChanged() {
            const owner=root.pendingAiReader;
            if(!owner)return;
            const view=owner.aiState.previewView;
            const affected=root.pendingAiPurpose==="document-reading"
                || (["assistant","region","note-update"].indexOf(root.pendingAiPurpose)>=0 && ["summary","note","region_note"].indexOf(view)>=0);
            if(!affected)return;
            const currentPlan=root.pendingAiPurpose==="document-reading" ? owner.documentReading.plan : owner.aiState.plan;
            if(currentPlan && Object.keys(currentPlan).length>0)return;
            root.credentialReadId=-1;
            if(dialogs.credentialDialog.visible)dialogs.credentialDialog.reject();
            root.pendingAiReader=null;root.pendingAiPlan=null;root.pendingAiToken="";
        }
        function onPrintFinished(error) {
            root.operationStatus = error || qsTr("Print job completed.");
        }
        function onCloseTabRequested(index) {
            root.requestCloseTab(index);
        }
        function onFileManagerFailed(reason) {
            if (welcomePage.visible) welcomePage.fileNotice = reason;
            else root.operationStatus = reason;
        }
        function onTabTransferFailed(reason) {root.operationStatus=reason;}
        function onActiveReaderAboutToChange() {
            root.storeFocusZoom();
            root.finishReadingNoteInput();root.currentReader.flushReadingNoteThoughts();
            root.currentReader.cancelIndexQueries();root.currentReader.flushAiRegionNote();
            if(!root.session.tabTransferInProgress)root.currentReader.flushAiChatDraft();
            regionNotes.close();aiRegionCard.close();root.currentReader.cancelAiRegionCapture();root.cancelRegionSelection();
            if(placedTextController.waitingForCreation)placedTextController.suppressPendingEditor();
            dialogs.flushAnnotation();
            dialogs.annotationDialog.close();
            root.saveReadingPosition();
        }
    }
    Connections {
        target: root.currentReader
        function onDocumentChanged() {
            if (!root.currentReader.pageCount) root.performancePanelVisible = false;
            if (!root.currentReader.loading && root.currentReader.pageCount === 0) root.setFocusReadingMode(false);
        }
        function onLoadingChanged() {
            if (!root.currentReader.loading && root.currentReader.pageCount === 0) root.setFocusReadingMode(false);
        }
        function onTranslationsChanged() {
            const warning=root.currentReader.translationState.cache_warning;
            if(warning)root.operationStatus=String(warning);
        }

        function onDocumentReset() {
            root.clearNavigation();
            root.pendingLayoutPosition=null;
            root.cancelRegionSelection();aiRegionCard.closeCard(false);
            if(root.aiPanelMode==="notes" || root.aiPanelMode==="regions")root.aiPanelVisible=false;
            documentReadingPopup.close();
            root.cancelErase();
            ++root.positionRestoreEpoch;
            root.positionRestoring = true;
            root.selection = null;
            root.selectedPages = [];root.pageSelectionAnchor=null;
            root.selectedAnnotation = null;
            root.selectedSidebarAnnotationID = "";
            root.annotationDraft = null;
            root.redactionDraft = null;
            if(dialogs.informationDialog.visible && !currentReader.loading && currentReader.pageCount>0)
                currentReader.submit("document_info");
        }
        function onOpenFinished(success) {
            if (success) {
                if(dialogs.informationDialog.visible)currentReader.submit("document_info");
                root.restorePosition();
                if (root.formToolActive)
                    currentReader.submit("forms");
            }
        }
        function onCommandFinished(id, op, result, error) {
            if (op==="annotation_copy") {
                const task=root.copyingObject;
                if (!task || task.owner!==root.currentReader || task.generation!==root.currentReader.documentGeneration || id!==task.id) return;
                root.copyingObject=null;
                if (!error.length) root.operationStatus=root.session.copyAnnotationObject(result)
                    ? qsTr("Copied annotation") : qsTr("The clipboard is unavailable.");
                return;
            }
            if(op==="marks" && !error.length && result.cache_notice)root.operationStatus=result.cache_notice;
            const artworkPlacement=id===root.pendingArtworkRequest;
            const textMarkup=root.pendingTextMarkup && id===root.pendingTextMarkup.request ? root.pendingTextMarkup : null;
            if (textMarkup) {
                root.pendingTextMarkup=null;
                if (!error.length && textMarkup.editNote && !root.selection && root.currentReader.documentGeneration===textMarkup.generation) {
                    const mark=root.annotations.find(a=>a.id===result.selected_id);
                    if (mark) root.editSelectionNote(mark);
                }
                if (error.length && !root.selection && (textMarkup.editNote || root.annotationTool===textMarkup.kind))
                    root.selection=textMarkup.range || {page:textMarkup.page,start:textMarkup.start,end:textMarkup.end};
            }
            if (op.indexOf("ink_erase_") === 0) {
                if (id !== root.eraserPending || !root.eraserToken.length)
                    return;
                root.eraserPending = -1;
                if (error.length || result.cancelled) {
                    root.cancelErase();
                    if (error.length) root.operationStatus = error;
                    return;
                }
                if (op === "ink_erase_commit") {
                    const changed = result.erase_changed || 0;
                    const refused = (result.erase_refused || []).length;
                    root.cancelErase();
                    root.operationStatus = changed ? qsTr("Cut %1 ink strokes into %2 pieces.").arg(changed).arg(result.erase_pieces || 0) : qsTr("No ink was changed.");
                    if (changed) root.operationStatus += " " + (result.erase_requires_pdf_save ? qsTr("PDF ink cuts are staged. Save to PDF to keep them; Discard and Close restores the original ink.") : qsTr("Saved in the application cache; the PDF on disk is unchanged."));
                    if (refused) root.operationStatus += " " + qsTr("Left %1 protected PDF ink strokes unchanged. Comments and reply threads are preserved.").arg(refused);
                } else {
                    root.eraseDraft = result.hidden || [];
                    root.erasePreview = result.annotations || [];
                    if ((result.refused || []).length)
                        root.operationStatus = qsTr("Protected PDF ink remains unchanged to preserve comments and reply threads.");
                    root.flushErase();
                }
                return;
            }
            if (id === root.pendingArtworkRequest) {
                root.pendingArtworkRequest = -1;
                if (!error.length) {
                    root.clearFillTool();
                    root.operationStatus = qsTr("Placement cached. Save writes it into the PDF.");
                }
            }
            if ((op.indexOf("page_") === 0 && op !== "page_operation") || op === "content_stage" || op === "document_save" || op === "document_discard") {
                root.pageEditBusy = false;
                if (!error.length) {
                    const map = result.report ? result.report.page_map : null;
                    const location = result.marks ? result.marks.page_location : null;
                    const page = location ? location.page : (map && map[root.pendingPage] !== null && map[root.pendingPage] !== undefined ? map[root.pendingPage] : Math.min(root.pendingPage, currentReader.pageCount - 1));
                    root.selection = null;
                    root.selectedAnnotation = null;
                    root.searchResults = [];
                    root.selectedPages = location ? location.selection : (map ? root.pendingPageSelection.map(function (p) {
                        return map[p];
                    }).filter(function (p) {
                        return p !== null && p !== undefined;
                    }) : [page]);
                    const editAnchor = currentReader.pageSelectionEditAnchor(root.selectedPages);
                    root.pageSelectionAnchor=editAnchor >= 0 ? editAnchor : null;
                    root.pendingPosition = op === "document_discard" && root.externalReloadPosition && root.externalReloadPosition.reader === currentReader ? root.externalReloadPosition.position : op === "document_save" && root.pendingSavePosition && root.pendingSavePosition.reader === currentReader ? root.pendingSavePosition.position : {
                        page: result.report && result.report.inserted_page !== null && result.report.inserted_page !== undefined ? result.report.inserted_page : page,
                        zoom: root.zoom,
                        fitting: root.fitting
                    };
                    currentReader.setLayout(root.layoutMode, root.pageGap);
                    root.pendingSavePosition = null;
                    root.operationStatus = op === "document_save" ? qsTr("Document saved. Verified backup: %1").arg(result.report.backup_path || "") : (op === "page_apply" ? qsTr("Page changes applied. Backup: %1").arg(result.report.backup_path || "") : qsTr("Page session updated; original unchanged."));
                    const warning = result.report ? (result.report.recovery_warning || result.report.cache_cleanup_error || result.report.sidecar_error) : null;
                    if (warning) root.operationStatus += " " + warning;
                }
            }
            if (id === root.pendingDraftRequestId)
                root.annotationDraft = null;
            if (op === "marks_erase")
                root.eraseDraft = [];
            if (error.length) {
                if(op==="layout")root.pendingLayoutPosition=null;
                if (op === "file_adopt" && !root.annotationNotePaper.handlesAdoption(root.currentReader,id))
                    dialogs.showAnnotation();
                return;
            }
            if (op === "mark_create" || op === "file_adopt") {
                if (result.selected_id) {
                    const created = root.annotations.find(function (a) {
                        return a.id === result.selected_id;
                    }) || null;
                    // A drag that has just become markup should look like its preview.
                    // Users can still select it deliberately for note and property editing.
                    if (op === "mark_create" && created && root.isTextMarkup(created.kind))
                        return;
                    root.selectedAnnotation = created;
                    const inlineText=placedTextController.owner===root.currentReader && (placedTextController.creationRequest===id || (placedTextController.active && placedTextController.entry.id===result.selected_id));
                    // A first click adopts/selects FreeText. Opening the legacy property
                    // dialog here would intercept the second click of a real double-click.
                    const selectedFreeText=op==="file_adopt" && root.selectedAnnotation && root.selectedAnnotation.kind==="textBox";
                    if (result.recolored && created) root.selectedSidebarAnnotationID = created.id;
                    if (!result.recolored && !root.annotationNotePaper.handlesAdoption(root.currentReader,id) && !selectedFreeText && !inlineText && !artworkPlacement && root.secondaryRow!=="fill" && root.selectedAnnotation && (root.selectedAnnotation.kind === "stickyNote" || root.selectedAnnotation.kind === "textBox"))
                        dialogs.showAnnotation();
                }
            } else if (op.indexOf("mark_") === 0 || op.indexOf("marks_") === 0) {
                if (root.selectedAnnotation)
                    root.selectedAnnotation = root.annotations.find(function (a) {
                        return a.id === root.selectedAnnotation.id;
                    }) || null;
            }

            if (op === "layout") {
                if (root.pendingPosition) {
                    root.positionRestoring = true;
                    positionTimer.stop();
                    const state = root.pendingPosition;
                    const epoch = root.positionRestoreEpoch;
                    root.pendingPosition = null;
                    const restoreZoom = !!state.zoom && !state.fitting;
                    if (restoreZoom) {
                        root.fitting = false;
                        root.zoom = state.zoomPercent ? state.zoomPercent / 100 * root.calibrationFactor : state.zoom;
                    } else {
                        root.currentPage = Math.max(0, Math.min(currentReader.pageCount - 1, state.page || 0));
                        root.fitPreset = state.fitPreset === "page" ? "page" : "width";
                        root.refit();
                    }
                    const fittedWidth = root.width;
                    const interaction = canvas.interactionEpoch;
                    Qt.callLater(function () {
                        if (epoch !== root.positionRestoreEpoch)
                            return;
                        // A tiling compositor can configure the actual viewport between
                        // the layout reply and anchor restoration. Resolve width once
                        // more here, without following later resizes or replacing a zoom.
                        if (!restoreZoom && root.fitPreset === "width" && interaction === canvas.interactionEpoch
                                && fittedWidth !== root.width)
                            root.fitWidth();
                        root.navigate(state.page || 0, state.y || 0);
                        if (state.viewportAnchor)
                            canvas.restoreViewportAnchor(state.viewportAnchor,0);
                        else if (state.offset !== undefined)
                            canvas.restoreDocumentOffset(state.offset);
                        if (state.documentX !== undefined)
                            canvas.restoreDocumentX(state.documentX);
                        else
                            canvas.revealPage(state.page || 0);
                        root.currentPage = state.page || 0;
                        root.positionRestoring = false;
                        if (root.focusReadingMode) root.enterFocusZoom();
                        root.schedulePositionSave();
                    });
                } else if (root.pendingLayoutPosition) {
                    const position=root.pendingLayoutPosition;
                    root.pendingLayoutPosition=null;
                    if(position.reader===currentReader && position.epoch===root.positionRestoreEpoch
                            && position.revision===currentReader.data.document_revision) {
                        canvas.navigate(position.page,position.y);
                        canvas.revealPage(position.page);
                        root.currentPage=position.page;
                        root.schedulePositionSave();
                    }
                } else if (root.fitting)
                    root.refit();
            } else if (op === "search" && id === root.searchRequestId) {
                root.searchResults = result;
                root.searchIndex = result.length ? 0 : -1;
                root.searchVisible = true;
                if (root.activeSearchHit)
                    root.navigate(root.activeSearchHit.page);
            } else if (op === "save_merge")
                root.operationStatus = qsTr("Merged %1 pages into %2. Appended outline entries not imported: %3.").arg(result.page_count).arg(result.destination_path).arg(result.dropped_outline_entries);
            else if (op === "save_split")
                root.operationStatus = qsTr("Wrote %1 verified split PDFs with their application caches.").arg(result.parts.length);
            else if (op === "save_redactions") {
                root.annotationTool = "select";
                root.operationStatus = qsTr("Verified redacted copy saved: %1 · %2 characters removed.").arg(result.destination_path).arg(result.removed_characters);
            } else if (op === "save_content_image") {
                root.operationStatus=qsTr("Image exported to %1").arg(result.destination_path);
                if(result.publication_warning)root.operationStatus+=" · "+result.publication_warning;
            } else if (op==="save_flattened_copy") {
                root.operationStatus=qsTr("Flattened copy saved: %1 · %2 annotations and %3 fields painted; %4 annotations and %5 fields kept. Original unchanged.").arg(result.destination_path).arg(result.flattened_annotations).arg(result.flattened_fields).arg(result.kept_annotations.length).arg(result.kept_fields.length);
                if(result.comments_not_carried)root.operationStatus+=" "+qsTr("Comments not carried: %1.").arg(result.comments_not_carried);
                if(result.signature_fields_removed)root.operationStatus+=" "+qsTr("Signature fields removed: %1.").arg(result.signature_fields_removed);
            } else if (op.indexOf("save_") === 0) {
                root.operationStatus = qsTr("Saved to %1").arg(result.destination_path || "");
                if (result.cache_cleanup_error) root.operationStatus += " " + result.cache_cleanup_error;
            } else if (op.indexOf("replace_") === 0) {
                root.operationStatus = qsTr("Saved. Verified backup: %1").arg(result.backup_path || "");
                currentReader.openFile(currentReader.fileUrl);
            }
        }
        function onPasswordRequiredChanged() {
            if (currentReader.passwordRequired)
                passwordDialog.showForCurrent();
        }
    }
}
