import QtQuick

Item {
    id: workflow
    objectName: "aiSummaryWorkflow"
    visible: false
    required property var app
    property var pending: null
    readonly property var owner: pending ? pending.reader : null
    Component.onDestruction: cancel()

    function owns(reader) {
        const ticket=pending;
        return !!ticket && !!reader && reader===ticket.reader
            && reader.documentGeneration===ticket.generation
            && reader.documentReading.summary_owner===ticket.scope;
    }
    function current(ticket) {
        return !!ticket && !!ticket.reader && ticket.reader===app.currentReader
            && ticket.reader.documentGeneration===ticket.generation && app.aiTaskUiAvailable() && app.aiPanelVisible
            && ticket.review===app.aiReviewRevision && ticket.language===app.defaultAiOutputLanguage
            && ticket.connection===(app.session ? app.session.chatGptAccounts.profileRevision : 0);
    }
    function approve(reader, plan) {
        if(!reader || !plan || plan.kind!=="reading_summary" || !plan.summary_review
                || !reader.ownsDocumentSummary(plan))return false;
        if(pending && pending.reader===reader && pending.scope===plan.summary_review)return current(pending);
        cancel();
        const ticket={reader:reader,generation:reader.documentGeneration,scope:plan.summary_review,
            review:app.aiReviewRevision,language:app.defaultAiOutputLanguage,
            connection:app.session ? app.session.chatGptAccounts.profileRevision : 0,continued:false};
        if(!current(ticket))return false;
        pending=ticket;
        Qt.callLater(advance);
        return true;
    }
    function cancel(reader, scope) {
        const ticket=pending;
        if(!ticket || reader && ticket.reader!==reader || scope && ticket.scope!==scope)return;
        pending=null;
        // A late completion or another task can already own this reader. Retire
        // only the native scope which received the explicit initial approval.
        if(ticket.reader && ticket.reader.documentGeneration===ticket.generation
                && ticket.reader.documentReading.summary_owner===ticket.scope)
            ticket.reader.cancelDocumentSummaryReview();
    }
    function accepts(reader, plan) {
        return owns(reader) && current(pending) && pending.continued && !!plan
            && plan.kind==="summary_synthesis" && plan.summary_review===pending.scope
            && reader.ownsDocumentSummary(plan);
    }
    function advance() {
        const ticket=pending;
        if(!ticket)return;
        if(!current(ticket)){cancel();return;}
        if(!owns(ticket.reader)){pending=null;return;}
        const reader=ticket.reader,state=reader.aiState;
        if(state.cancelRequested){cancel();return;}
        if(state.running || reader.pendingCommands)return;
        const plan=state.plan;
        if(!plan || !reader.ownsDocumentSummary(plan)){cancel();return;}
        if(ticket.continued || plan.kind!=="summary_synthesis" || state.planSent)return;
        if(state.chatOutcome!=="finished"){cancel();return;}
        // The shared backend produced and source-validated this exact plan for
        // the same owned task. Consume the continuation before credential IO.
        ticket.continued=true;
        if(!app.sendAi(reader,plan,"summary-continuation"))cancel(reader,ticket.scope);
    }
    Connections {
        target: workflow.owner
        function onAiStateChanged(){Qt.callLater(workflow.advance);}
        function onCommandsChanged(){Qt.callLater(workflow.advance);}
        function onDocumentReadingChanged(){Qt.callLater(workflow.advance);}
        function onDocumentChanged(){Qt.callLater(workflow.advance);}
    }
    Connections {
        target: workflow.app
        function onCurrentReaderChanged(){workflow.cancel();}
        function onVisibleChanged(){if(workflow.pending && !workflow.current(workflow.pending))workflow.cancel();}
        function onAiPanelVisibleChanged(){if(workflow.pending && !workflow.current(workflow.pending))workflow.cancel();}
        function onDefaultAiOutputLanguageChanged(){workflow.cancel();}
        function onCloseApprovedChanged(){if(workflow.pending && !workflow.current(workflow.pending))workflow.cancel();}
        function onCloseOperationChanged(){if(workflow.pending && !workflow.current(workflow.pending))workflow.cancel();}
        function onClosingTabChanged(){if(workflow.pending && !workflow.current(workflow.pending))workflow.cancel();}
        function onAiSettingsChanged(){workflow.cancel();}
        function onAiReviewRevisionChanged(){workflow.cancel();}
    }
    Connections {
        target: workflow.app.session ? workflow.app.session.chatGptAccounts : null
        function onProfileChanged(){if(workflow.pending && !workflow.current(workflow.pending))workflow.cancel();}
    }
}
