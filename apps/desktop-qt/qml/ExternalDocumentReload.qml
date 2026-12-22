import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: flow
    objectName: "externalDocumentReload"
    required property var app
    required property var dialogs
    property var ticket: null
    property string phase: ""
    property double checkId: -1
    property var checkOwner: null
    property double sequence: 0
    readonly property bool busy: phase === "reload"
    function valid() {
        return ticket && ticket.reader && ticket.reader === app.currentReader
            && ticket.generation === ticket.reader.documentGeneration;
    }
    function cancel(message) {
        const closeSave=app.exportContext && app.exportContext.externalReload;
        app.exportContext=closeSave ? null : app.exportContext;
        ticket=null; phase="";
        checkId=-1;checkOwner=null;
        app.externalReloadPosition=null;
        choice.close(); progress.close();
        if(closeSave && dialogs.saveDialog.visible)dialogs.saveDialog.reject();
        if(message)app.operationStatus=message;
    }
    function blocked() {
        const reader=app.currentReader;
        return !reader || !reader.pageCount || reader.loading || reader.snapshotReadOnly
            || reader.pendingCommands || app.closeOperation || app.pendingDocumentSave || app.pageEditBusy
            || dialogs.tabTransferDialogVisible || ticket || checkId>=0;
    }
    function check(force) {
        if(blocked())return;
        if(!force && localDrafts())return;
        checkOwner=app.currentReader;
        if(checkOwner.checkExternalDocument(!!force))checkId=0;else checkOwner=null;
    }
    function localDrafts() {
        const reader=app.currentReader;
        return reader.hasUnsavedReadingNotes || reader.regionPersistencePending || reader.chatDraftPending
            || Object.keys(reader.metadataDraft).length || Object.keys(reader.documentPropertiesDraft).length;
    }
    function dirty(reader) {
        return reader.hasUnsavedChanges || reader.hasUnsavedReadingNotes || reader.chatDraftPending
            || app.placedTextEditor.active || Object.keys(reader.metadataDraft).length
            || Object.keys(reader.documentPropertiesDraft).length;
    }
    function found(owner,result) {
        if(owner!==app.currentReader || !result.changed)return;
        owner.submit("external_document_ack",{identity:result.identity});
        ticket={id:++sequence,reader:owner,generation:owner.documentGeneration,
            opened:owner.data.document_id,identity:result.identity,keepCache:!dirty(owner)};
        if(dirty(owner))choice.open(); else reload();
    }
    function chooseSave() {
        if(!valid()) { cancel(qsTr("The document changed. Review the external change from the tab menu.")); return; }
        phase="editing";
        app.saveExternalDocumentVersion();
    }
    function prepareCopy() {
        if(!valid()) { cancel(qsTr("The document changed. Review the external change from the tab menu.")); return; }
        if(Object.keys(ticket.reader.metadataDraft).length || Object.keys(ticket.reader.documentPropertiesDraft).length) {
            cancel(qsTr("Review or apply the document information draft before saving the current version."));return;
        }
        if(app.currentReader.editDrafts.redactions && app.currentReader.editDrafts.redactions.length) {
            cancel(qsTr("Apply or clear the redaction draft before saving the current version.")); return;
        }
        phase="flush";dialogs.flushAnnotation();Qt.callLater(finishFlush);
    }
    function finishFlush() {
        if(phase!=="flush")return;
        if(!valid()) {cancel(qsTr("The document changed; the current edits were kept."));return;}
        if(ticket.reader.pendingCommands)return;
        if(Object.keys(ticket.reader.noteDrafts).length || ticket.reader.hasUnsavedReadingNotes) {
            cancel(qsTr("Save or review the pending note before saving the current version."));return;
        }
        phase="destination";
        app.exportKind="document";
        app.exportContext={reader:ticket.reader,revision:ticket.reader.data.document_revision,
            kind:"document",forms:app.formPayload(),externalReload:ticket.id};
        app.prepareExportDialog();
    }
    function saveTo(context,url) {
        if(!valid() || context.externalReload!==ticket.id) {cancel(qsTr("The document changed; nothing was reloaded."));return;}
        ticket.drafts=JSON.stringify(ticket.reader.editDrafts);
        ticket.notes=JSON.stringify(ticket.reader.noteDrafts);
        ticket.metadata=JSON.stringify(ticket.reader.metadataDraft);
        ticket.properties=JSON.stringify(ticket.reader.documentPropertiesDraft);
        phase="copy";
        ticket.command=ticket.reader.submit("save_document_copy",{destination:app.session.localPath(url),
            forms:context.forms,expected_revision:context.revision});
        ticket.editRevision=ticket.reader.editRevision;
    }
    function reload() {
        if(!valid()) {cancel(qsTr("The document changed; nothing was reloaded."));return;}
        if(ticket.reader.hasUnsavedReadingNotes) {
            cancel(qsTr("Save or discard the reading-note draft before reloading."));return;
        }
        app.saveReadingPosition();
        app.externalReloadPosition={reader:ticket.reader,position:app.session.viewState(ticket.reader)};
        app.pendingPage=app.currentPage;app.pendingPageSelection=app.selectedPages.slice();
        phase="reload";progress.open();
        ticket.command=ticket.reader.submit("document_discard",{external_identity:ticket.identity,keep_clean_cache:ticket.keepCache});
    }
    function reset() {
        checkId=-1;checkOwner=null;
        if(!ticket)return;
        if(phase==="reload")return;
        // A deferred inline commit intentionally advances the same opened document.
        // openFile clears its identity before documentReset, so a same-URL reopen is rejected.
        if(phase==="editing" && ticket.reader===app.currentReader && ticket.reader.data.document_id===ticket.opened) {
            ticket.generation=ticket.reader.documentGeneration;return;
        }
        cancel(qsTr("The document changed; the pending reload was cancelled."));
    }
    Timer {interval:500;repeat:true;running:flow.enabled && app.visible && !flow.busy;onTriggered:flow.check(false)}
    Connections {
        target:app.currentReader
        function onExternalDocumentChecked(result,error,manual) {
            const owner=flow.checkOwner;flow.checkId=-1;flow.checkOwner=null;
            if(owner!==app.currentReader || flow.blocked())return;
            if(error.length) {if(manual)app.operationStatus=error;return;}
            if(!manual && flow.localDrafts())return;
            if(manual && !result.changed)app.operationStatus=result.missing ? qsTr("The PDF is temporarily missing; keeping the opened version.") : qsTr("The PDF on disk is already loaded.");
            flow.found(owner,result);
        }
        function onDocumentReset() { flow.reset(); }
        function onCommandsChanged() { if(flow.phase==="flush")Qt.callLater(flow.finishFlush); }
        function onCommandFinished(id,op,result,error) {
            if(!flow.ticket || id!==flow.ticket.command)return;
            if(flow.phase==="copy") {
                if(error.length) {flow.cancel(error);return;}
                if(!flow.valid() || flow.ticket.editRevision!==flow.ticket.reader.editRevision
                    || flow.ticket.drafts!==JSON.stringify(flow.ticket.reader.editDrafts)
                    || flow.ticket.notes!==JSON.stringify(flow.ticket.reader.noteDrafts)
                    || flow.ticket.metadata!==JSON.stringify(flow.ticket.reader.metadataDraft)
                    || flow.ticket.properties!==JSON.stringify(flow.ticket.reader.documentPropertiesDraft)) {
                    flow.cancel(qsTr("The copy was saved, but newer edits were kept. Review the external change from the tab menu."));return;
                }
                flow.reload();
            } else if(flow.phase==="reload") {
                const finishing=flow.ticket;
                Qt.callLater(function() {
                    if(flow.ticket!==finishing)return;
                    app.externalReloadPosition=null;
                    flow.cancel(error.length ? qsTr("Could not load the updated PDF; the current version and edits were kept. %1").arg(error) : qsTr("Loaded the updated PDF.")+(result.marks && result.marks.cache_notice ? " "+result.marks.cache_notice : ""));
                });
            }
        }
    }
    Dialog {
        id:choice
        objectName:"externalDocumentChangeDialog"
        parent:Overlay.overlay;anchors.centerIn:parent
        width:Math.min(600,Math.max(280,app.width-48));modal:true
        title:qsTr("PDF changed outside LyraReader")
        standardButtons:Dialog.Save|Dialog.Discard|Dialog.Cancel
        implicitHeight: topPadding + bottomPadding + changeDescription.implicitHeight
            + (header ? header.implicitHeight + spacing : 0)
            + (footer ? footer.implicitHeight + spacing : 0)
        onOpened: {
            standardButton(Dialog.Save).text=qsTr("Save Current Version As…");
            standardButton(Dialog.Discard).text=qsTr("Discard Changes and Reload");
        }
        Label {
            id:changeDescription
            width:choice.availableWidth
            textFormat:Text.PlainText
            wrapMode:Text.Wrap
            text:qsTr("Save the opened version and unsaved changes as another PDF, or discard the changes and load the updated file. Cancel keeps the current version and edits.")
        }
        onAccepted:flow.chooseSave()
        onDiscarded:flow.reload()
        onRejected:flow.cancel(qsTr("Keeping the current version and unsaved changes."))
    }
    Dialog {
        id:progress
        objectName:"externalDocumentReloadProgress"
        parent:Overlay.overlay;anchors.centerIn:parent
        modal:true;closePolicy:Popup.NoAutoClose
        title:qsTr("Loading updated PDF")
        RowLayout {BusyIndicator {running:progress.visible} Label {text:qsTr("Keeping the current version until the update is ready…")}}
    }
}
