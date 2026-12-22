#include "ReaderChecks.h"
#include "ReaderChecksSupport.h"

void ReaderChecks::documentQuestionUsesRetrievedSourcesAndRejectsUnsentCitations() {
        MockChatServer server;QVERIFY(server.listen());server.responses.append({{MockChatServer::delta({{"content","Document answer [p.1], invented [p.99], invalid [p.0]."}}),MockChatServer::usage(),QByteArray("data: [DONE]\n\n")},20,200});
        QTemporaryDir scratch;const auto path=scratch.path()+"/question.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",path));
        WorkspaceController workspace;auto *reader=workspace.activeReader();QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",reader);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
        reader->openFile(QUrl::fromLocalFile(path));QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),3,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","fixture"}});reader->setAiInput("action",4);reader->setAiInput("question",QStringLiteral("Which page contains body text and caching?"));
        auto *panel=window->findChild<QObject *>("aiPanel");QVERIFY(panel);QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_VERIFY2_WITH_TIMEOUT(!reader->aiState().value("plan").toMap().isEmpty(),qPrintable(reader->aiState().value("status").toString()),10000);const auto plan=reader->aiState().value("plan").toMap();QCOMPARE(plan.value("action").toString(),QStringLiteral("DocumentChat"));const auto sources=plan.value("sources").toList();QVERIFY(!sources.isEmpty());QCOMPARE(server.requests.size(),0);
        const auto wireBody=plan.value("parts").toList().first().toMap().value("wire_body").toString().toUtf8();QVERIFY(!wireBody.isEmpty());
        auto *payload=window->findChild<QObject *>("aiWirePayload");QVERIFY(payload);QCOMPARE(payload->property("text").toString().toUtf8(),wireBody);
        QVERIFY(QMetaObject::invokeMethod(panel,"inspectPayload"));auto *requestDialog=window->findChild<QObject *>("aiPayloadDialog");QVERIFY(requestDialog);QTRY_VERIFY(requestDialog->property("visible").toBool());verifyReadOnlyKeyboard(window,qobject_cast<QQuickItem *>(payload));QVERIFY(!QTest::currentTestFailed());QCOMPARE(server.requests.size(),0);QCOMPARE(reader->aiState().value("plan").toMap(),plan);QTest::keyClick(window,Qt::Key_Escape);QTRY_VERIFY(!requestDialog->property("visible").toBool());
        QVERIFY(reader->startAi("local",plan));QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("running").toBool(),10000);QVERIFY(reader->aiState().value("output").toString().contains("Document answer"));QTRY_VERIFY(window->findChild<QObject *>("aiAnswerText"));QVERIFY(!window->findChild<QObject *>("aiAnswerText")->property("text").toString().contains("href=\"p.99"));
        QCOMPARE(server.requests.size(),1);const auto sent=server.requests.first();const auto headerEnd=sent.indexOf("\r\n\r\n");QVERIFY(headerEnd>=0);QCOMPARE(sent.mid(headerEnd+4),wireBody);
        reader->setAiInput("question",QStringLiteral("A changed question"));QVERIFY(!reader->aiState().contains("plan"));
        const int page=sources.first().toMap().value("page").toInt();QVERIFY(QMetaObject::invokeMethod(panel,"followLink",Q_ARG(QVariant,QString("p.%1").arg(page))));QTRY_COMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),page-1);
        QVERIFY(QMetaObject::invokeMethod(panel,"followLink",Q_ARG(QVariant,QStringLiteral("p.99"))));QVERIFY(readerSurfaceForTest(window)->property("operationStatus").toString().contains("cannot be verified"));QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),page-1);
        QVERIFY(QMetaObject::invokeMethod(panel,"followLink",Q_ARG(QVariant,QStringLiteral("p.0"))));QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),page-1);
    }

void ReaderChecks::documentChatKeepsBoundedCompletedAndCancelledHistoryButExcludesFailures() {
        MockChatServer server;QVERIFY(server.listen());
        for(int i=0;i<7;++i)server.responses.append({{MockChatServer::delta({{"content",QString("Synthetic answer %1 [p.1]").arg(i)}}),i==6?MockChatServer::usage(0):MockChatServer::usage(),QByteArray("data: [DONE]\n\n")},0,200});
        MockChatServer::Response partial;partial.holdLast=true;partial.chunks={MockChatServer::delta({{"content","Synthetic cancelled partial"}}),QByteArray("data: [DONE]\n\n")};server.responses.append(partial);
        server.responses.append({{QByteArray("{\"error\":{\"message\":\"synthetic failure\"}}")},0,400});
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/chat-history.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),3,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        const int limit=reader->data().value("ai_history_limit").toInt();QVERIFY(limit>0);
        readerSurfaceForTest(view.window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","fixture"}});reader->setAiInput("action",4);auto *panel=view.window->findChild<QObject *>("aiPanel");QVERIFY(panel);
        const auto prepare=[&](const QString &question){reader->setAiInput("question",question);return QMetaObject::invokeMethod(panel,"prepare");};
        for(int i=0;i<7;++i) {
            QVERIFY(prepare(QString("Which page contains body text and caching? turn%1").arg(i)));QTRY_VERIFY_WITH_TIMEOUT(reader->aiState().contains("plan"),10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
            const auto plan=reader->aiState().value("plan").toMap();QCOMPARE(plan.value("history_turns").toInt(),qMin(i,limit));QCOMPARE(server.requests.size(),i);
            const auto body=plan.value("parts").toList().first().toMap().value("wire_body").toString().toUtf8();QVERIFY(reader->startAi("local",plan));QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("running").toBool(),10000);
            QCOMPARE(reader->aiState().value("chatTurns").toList().size(),qMin(i+1,limit));QCOMPARE(reader->aiState().value("chatTurns").toList().last().toMap().value("state").toString(),QString("finished"));
            QCOMPARE(server.requests[i].mid(server.requests[i].indexOf("\r\n\r\n")+4),body);if(i)QVERIFY(body.contains("Synthetic answer"));
        }
        const auto currentTurns=reader->aiState().value("chatTurns").toList();
        const auto lastUsage=currentTurns.last().toMap().value("usage").toMap();
        QVERIFY(!lastUsage.value("cached_tokens").isNull());QCOMPARE(lastUsage.value("cached_tokens").toInt(),0);
        const auto usageName=QString("aiHistoryAnswer%1Usage").arg(currentTurns.size()-1);
        QQuickItem *usageLabel=nullptr;
        QTRY_VERIFY((usageLabel=visualItem(view.window->contentItem(),usageName)));
        QTRY_COMPARE(usageLabel->property("text").toString(),QString("Tokens: 10 (0 cached input)"));
        QVERIFY(prepare("Which page contains body text? CANCEL_QUESTION"));QTRY_VERIFY(reader->aiState().contains("plan"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(reader->startAi("local",reader->aiState().value("plan").toMap()));QTRY_VERIFY(reader->aiState().value("output").toString().contains("cancelled partial"));reader->cancelAi();QTRY_VERIFY(!reader->aiState().value("running").toBool());QCOMPARE(reader->aiState().value("chatTurns").toList().last().toMap().value("state").toString(),QString("cancelled"));
        QVERIFY(prepare("Which page contains body text? FAIL_QUESTION_ONLY"));QTRY_VERIFY(reader->aiState().contains("plan"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);auto plan=reader->aiState().value("plan").toMap();QVERIFY(plan.value("parts").toList().first().toMap().value("wire_body").toString().contains("Synthetic cancelled partial"));QVERIFY(reader->startAi("local",plan));QTRY_VERIFY(!reader->aiState().value("running").toBool());QCOMPARE(reader->aiState().value("chatTurns").toList().last().toMap().value("state").toString(),QString("failed"));
        QVERIFY(prepare("Which page contains body text? NEXT_QUESTION"));QTRY_VERIFY(reader->aiState().contains("plan"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);plan=reader->aiState().value("plan").toMap();QVERIFY(!plan.value("parts").toList().first().toMap().value("wire_body").toString().contains("FAIL_QUESTION_ONLY"));QCOMPARE(server.requests.size(),9);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"showAiPanel",Q_ARG(QVariant,true)));QTRY_VERIFY(visualItem(view.window->contentItem(),"aiConversationHistory")->isVisible());
        const auto lastTurn=reader->aiState().value("chatTurns").toList().size()-1;
        auto *retry=visualItem(view.window->contentItem(),QString("retryAiChatTurn%1").arg(lastTurn));QVERIFY(retry);
        QVERIFY(!retry->property("enabled").toBool()); // A newer preview cannot replay an older failed exchange.
        auto *answer=visualItem(view.window->contentItem(),"aiHistoryAnswer0");QVERIFY(answer);QVERIFY(answer->property("text").toString().contains("Synthetic answer"));
        const auto capture=qEnvironmentVariable("LYRA_READER_AI_HISTORY_SNAPSHOT");if(!capture.isEmpty()){QTest::qWait(80);QVERIFY(view.window->grabWindow().save(capture));}
        const auto oldest=reader->aiState().value("chatTurns").toList().first().toMap();const auto source=oldest.value("sources").toList().first().toMap();
        const QVariant historicalPlan=QVariantMap{{"action","DocumentChat"},{"sources",oldest.value("sources")},{"generation",oldest.value("generation")}};
        QVERIFY(QMetaObject::invokeMethod(panel,"followHistoryLink",Q_ARG(QVariant,QString("p.%1").arg(source.value("page").toInt())),Q_ARG(QVariant,historicalPlan)));QTRY_COMPARE(readerSurfaceForTest(view.window)->property("currentPage").toInt(),source.value("page").toInt()-1);
        const auto turns=reader->aiState().value("chatTurns").toList();view.workspace.newTab();QVERIFY(view.workspace.activeReader()->aiState().value("chatTurns").toList().isEmpty());view.workspace.selectTab(0);QCOMPARE(reader->aiState().value("chatTurns").toList(),turns);
        reader->submit("page_stage",{{"operation",QVariantMap{{"Rotate",QVariantMap{{"pages",QVariantList{0}},{"quarter_turns",1}}}}}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));QVERIFY(reader->aiState().value("chatTurns").toList().isEmpty());QCOMPARE(reader->data().value("ai_history_limit").toInt(),limit);
        const auto currentPage=readerSurfaceForTest(view.window)->property("currentPage").toInt();QVERIFY(QMetaObject::invokeMethod(panel,"followHistoryLink",Q_ARG(QVariant,QString("p.2")),Q_ARG(QVariant,historicalPlan)));QCOMPARE(readerSurfaceForTest(view.window)->property("currentPage").toInt(),currentPage);QVERIFY(readerSurfaceForTest(view.window)->property("operationStatus").toString().contains("document changed"));
    }

void ReaderChecks::aiToolbarViewsUseOneHeaderAndKeepReviewDrafts_data() {
        QTest::addColumn<bool>("reduceMotion");
        QTest::newRow("light-motion") << false;
        QTest::newRow("dark-reduced-motion") << true;
    }

void ReaderChecks::aiToolbarViewsUseOneHeaderAndKeepReviewDrafts() {
        QFETCH(bool,reduceMotion);
        QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:).*"));
        MockChatServer server;QVERIFY(server.listen());
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);
        readerSurfaceForTest(window)->setProperty("appearance",reduceMotion?"dark":"light");readerSurfaceForTest(window)->setProperty("reduceMotion",reduceMotion);window->resize(700,600);
        view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/multipage.pdf"));
        auto *reader=view.workspace.activeReader();QTRY_COMPARE(reader->pageCount(),3);QTRY_COMPARE(reader->pendingCommands(),0);
        readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","fixture"}});
        reader->setAiInput("view","chat");reader->setAiInput("question","Retain this local draft");reader->setAiInput("view","summary");
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"resizeAiPanel",Q_ARG(QVariant,280),Q_ARG(QVariant,false)));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"toggleSecondaryRow",Q_ARG(QVariant,"lyra")));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,"summary")));
        QTRY_VERIFY(!readerSurfaceForTest(window)->property("sidePanelMotionActive").toBool());
        auto *area=visualItem(window->contentItem(),"readingArea"),*dock=visualItem(window->contentItem(),"aiDock");QVERIFY(area && dock);
        QTRY_VERIFY(area->width()+dock->width()<=window->width()+.5);
        QVERIFY(!visualItem(window->contentItem(),"aiWorkspacePicker"));
        auto *header=visualItem(window->contentItem(),"aiPanelHeader");auto *title=visualItem(header,"aiPanelHeaderTitle");QVERIFY(header && title);QCOMPARE(header->height(),46.0);
        const QStringList keys{"summary","translation","chat","notes"},titles{"Summary","Translate","Chat","Reading notes"};
        QList<QQuickItem *> buttons;for(const auto &key:keys){auto *button=visualItem(window->contentItem(),key=="notes"?"lyraReadingNotes":"lyraWorkspace"+key);QVERIFY(button);buttons.append(button);}
        // Native surface rounding can settle the reader's global origin by half a pixel.
        // Check control geometry in its stable toolbar row, independently of that origin.
        auto *row=buttons.first()->parentItem();QVERIFY(row);
        const auto bounds=[&]{QList<QRectF> result;for(auto *button:buttons)result.append(button->mapRectToItem(row,button->boundingRect()));return result;};
        const auto original=bounds();const auto generation=reader->documentGeneration();
        for(int i=1;i<=4;++i) {
            const int index=i%4;buttons[index]->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(window,Qt::Key_Space);
            QTRY_VERIFY(readerSurfaceForTest(window)->property("aiPanelVisible").toBool());QTRY_COMPARE(title->property("text").toString(),titles[index]);
            QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(header->height(),46.0);QCOMPARE(bounds(),original);
            QCOMPARE(visualItem(window->contentItem(),"readingNotesSidebar")->isVisible(),index==3);
            QVERIFY(!visualItem(window->contentItem(),"regionNotes")->isVisible());
            if(index==2)QCOMPARE(reader->aiState().value("input").toMap().value("question").toString(),QString("Retain this local draft"));
        }
        QTest::keyClick(window,Qt::Key_Space);QTRY_VERIFY(!readerSurfaceForTest(window)->property("aiPanelVisible").toBool());
        QCOMPARE(reader->documentGeneration(),generation);QCOMPARE(server.requests.size(),0);QVERIFY(reader->aiState().value("plan").toMap().isEmpty());
    }

void ReaderChecks::readingSourceSegmentsKeepLabelsStillAndFollowOnlyTheCandidate_data() {
        QTest::addColumn<bool>("reduceMotion");
        QTest::newRow("light-motion") << false;
        QTest::newRow("dark-reduced-motion") << true;
    }

void ReaderChecks::readingSourceSegmentsKeepLabelsStillAndFollowOnlyTheCandidate() {
        QFETCH(bool,reduceMotion);
        QTest::failOnWarning(QRegularExpression(".*(TypeError:|ReferenceError:|Binding loop|Required property).*"));
        MockChatServer server;QVERIFY(server.listen());
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);
        readerSurfaceForTest(window)->setProperty("appearance",reduceMotion?"dark":"light");readerSurfaceForTest(window)->setProperty("reduceMotion",reduceMotion);
        window->setMaximumSize(QSize(700,760));window->resize(700,760);
        view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/two-column-line-numbers.pdf"));
        auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()>0);QTRY_COMPARE(reader->pendingCommands(),0);
        reader->requestText(0);QTRY_VERIFY(reader->textPages().contains("0"));
        readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","fixture"}});
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showAiPanel",Q_ARG(QVariant,true)));
        QTRY_VERIFY(!readerSurfaceForTest(window)->property("sidePanelMotionActive").toBool());
        auto *picker=visualItem(window->contentItem(),"aiSummaryScope");QVERIFY(picker && picker->isVisible());
        QVERIFY(reader->submit("ai_reading_tasks",{{"kind","summary"}}));QVERIFY(reader->pendingCommands()>0);QVERIFY(picker->isEnabled());QTRY_COMPARE(reader->pendingCommands(),0);
        auto *first=visualItem(picker,"aiSummaryScopeSegment0"),*second=visualItem(picker,"aiSummaryScopeSegment1"),*indicator=visualItem(picker,"aiSummaryScopeIndicator");
        QVERIFY(first && second && indicator);
        const auto bounds=[&](QQuickItem *item){return item->mapRectToItem(picker,item->boundingRect());};
        QTRY_COMPARE(bounds(indicator),bounds(first));const auto firstRect=bounds(first),secondRect=bounds(second);
        first->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(window,Qt::Key_Right);
        QTRY_COMPARE(reader->aiState().value("input").toMap().value("summaryAction").toInt(),5);
        QTRY_VERIFY(second->hasActiveFocus());
        if(reduceMotion)QCOMPARE(bounds(indicator),secondRect);
        QTRY_COMPARE(bounds(indicator),secondRect);QCOMPARE(bounds(first),firstRect);QCOMPARE(bounds(second),secondRect);
        const auto end=reader->textPages().value("0").toMap().value("chars").toList().size()-1;
        QVERIFY(readerSurfaceForTest(window)->setProperty("selection",QVariantMap{{"page",0},{"start",0},{"end",end}}));
        QPointer<QQuickItem> live=visualItem(window->contentItem(),"aiLiveSelection");QVERIFY(live);
        const auto exact=reader->selectionText(0,0,int(end)).value("text").toString();
        QTRY_COMPARE(live->property("text").toString(),reader->selectionText(0,0,int(qMin<qsizetype>(end,2047))).value("text").toString());
        auto *more=visualItem(window->contentItem(),"aiLiveSelectionMore");QVERIFY(more);QTRY_VERIFY(more->isVisible());
        QVERIFY(QMetaObject::invokeMethod(more,"clicked"));QTRY_COMPARE(live->property("text").toString(),exact);QCOMPARE(more->property("text").toString(),QString("Less"));
        QVERIFY(readerSurfaceForTest(window)->setProperty("selection",QVariantMap{{"page",0},{"start",30},{"end",90}}));
        QTRY_COMPARE(live->property("text").toString(),reader->selectionText(0,30,90).value("text").toString());
        reader->setAiInput("view","translation");
        QTRY_VERIFY((live=visualItem(window->contentItem(),"aiLiveSelection")));
        auto *translation=visualItem(window->contentItem(),"aiTranslationScope");QVERIFY(translation);QTRY_VERIFY(translation->isVisible());
        auto *document=visualItem(translation,"aiTranslationScopeSegment0"),*selection=visualItem(translation,"aiTranslationScopeSegment1");QVERIFY(document && selection);
        window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);
        selection->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(selection->hasActiveFocus());QTest::keyClick(window,Qt::Key_Right);
        QTRY_COMPARE(reader->aiState().value("input").toMap().value("translationScope").toString(),QString("selection"));QTest::keyClick(window,Qt::Key_Left);
        QTRY_COMPARE(reader->aiState().value("input").toMap().value("translationScope").toString(),QString("document"));QTRY_VERIFY(!live->isVisible());
        QTest::keyClick(window,Qt::Key_Right);QTRY_VERIFY(live->isVisible());
        QTRY_COMPARE(live->property("text").toString(),reader->selectionText(0,30,90).value("text").toString());
        QCOMPARE(server.requests.size(),0);QVERIFY(reader->aiState().value("plan").toMap().isEmpty());
        const auto evidence=qEnvironmentVariable("LYRA_READER_AI_REFERENCE_EVIDENCE");
        if(!evidence.isEmpty())QVERIFY(window->grabWindow().save(evidence+"-"+QString::fromLatin1(QTest::currentDataTag())+".png"));
    }

void ReaderChecks::selectedSummaryFreezesFilteredTextAndRequiresExplicitSend() {
        QTest::failOnWarning(QRegularExpression(QStringLiteral(".*(TypeError:|Binding loop|ReferenceError:).*")));
        MockChatServer server;QVERIFY(server.listen());
        server.responses.append({{MockChatServer::delta({{"content","Synthetic selected summary"}}),
                                  QByteArray("data: [DONE]\n\n")},0,200});
        QTemporaryDir scratch;QVERIFY(scratch.isValid());
        const auto cache=scratch.filePath("cache");
        const auto previous=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");
        const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",previous);});
        qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",cache.toUtf8());
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);
        view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/two-column-line-numbers.pdf"));
        auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()>0);QTRY_COMPARE(reader->pendingCommands(),0);
        reader->requestText(0);QTRY_VERIFY(reader->textPages().contains("0"));
        const auto page=reader->textPages().value("0").toMap();
        const auto excluded=page.value("selection_excluded_indices").toList();QVERIFY(!excluded.isEmpty());
        const auto end=page.value("chars").toList().size()-1;QVERIFY(end>excluded.first().toInt());
        const auto text=reader->selectionText(0,0,int(end));QVERIFY(text.value("ready").toBool());
        const auto exact=text.value("text").toString();QVERIFY(!exact.trimmed().isEmpty());

        readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","fixture"}});
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showAiPanel",Q_ARG(QVariant,true)));
        reader->setAiInput("action",5);reader->setAiInput("summaryDetail","Brief");
        QVERIFY(readerSurfaceForTest(window)->setProperty("selection",QVariantMap{{"page",0},{"start",0},{"end",end}}));
        auto *panel=window->findChild<QObject *>("aiPanel");QVERIFY(panel);
        QPointer<QQuickItem> live=visualItem(window->contentItem(),"aiLiveSelection");QVERIFY(live);
        const auto excerpt=reader->selectionText(0,0,int(qMin<qsizetype>(end,2047))).value("text").toString();
        QTRY_COMPARE(live->property("text").toString(),excerpt);QVERIFY(live->isVisible());
        const QVariantMap fullRange{{"page",0},{"start",0},{"end",end}};
        const auto prefix=exact.left(40);QString sourceError;
        const auto fullGeometry=reader->renderSource()->query({{"op","ai_reading_source"},{"page",0},{"text",exact}},&sourceError).toList();QVERIFY(sourceError.isEmpty());
        const auto prefixGeometry=reader->renderSource()->query({{"op","ai_reading_source"},{"page",0},{"text",prefix}},&sourceError).toList();QVERIFY(sourceError.isEmpty());
        QVERIFY(fullGeometry.size()>prefixGeometry.size());
        QVERIFY(panel->setProperty("liveExcerpt",QVariantMap{{"owner",QVariant::fromValue(reader)},{"generation",reader->documentGeneration()},{"range",fullRange},{"text",prefix},{"partial",true}}));
        auto *liveLocate=visualItem(window->contentItem(),"aiLiveSelectionLocate");QVERIFY(liveLocate);QVERIFY(QMetaObject::invokeMethod(liveLocate,"clicked"));
        QTRY_COMPARE(readerSurfaceForTest(window)->property("aiSourceHighlight").toMap().value("rects").toList().size(),fullGeometry.size());
        QCOMPARE(readerSurfaceForTest(window)->property("selection").toMap(),fullRange);QCOMPARE(server.requests.size(),0);
        auto *sourceController=window->findChild<ReadingSourceHighlight *>("readingSourceHighlight");QVERIFY(sourceController);sourceController->clear();
        QSignalSpy sourceRevealed(sourceController,&ReadingSourceHighlight::revealed);
        {
            auto *pool=QThreadPool::globalInstance();const int maximum=pool->maxThreadCount();pool->setMaxThreadCount(1);
            QSemaphore started,gate;auto blocker=QtConcurrent::run([&]{started.release();gate.acquire();});
            const auto release=qScopeGuard([&]{gate.release();blocker.waitForFinished();pool->setMaxThreadCount(maximum);});QVERIFY(started.tryAcquire(1,1000));
            QVERIFY(QMetaObject::invokeMethod(panel,"locate",Q_ARG(QVariant,fullRange),Q_ARG(QVariant,false)));
            QVERIFY(readerSurfaceForTest(window)->setProperty("selection",QVariantMap{{"page",0},{"start",0},{"end",0}}));
            gate.release();QTRY_COMPARE(sourceController->findChildren<QFutureWatcherBase *>().size(),0);
            QCOMPARE(sourceRevealed.size(),0);QVERIFY(sourceController->state().isEmpty());
        }
        QVERIFY(readerSurfaceForTest(window)->setProperty("selection",fullRange));
        // The other reading tools must not retain a live excerpt behind their UI.
        reader->setAiInput("view","chat");QTRY_VERIFY(!live || !live->isVisible());
        reader->setAiInput("view","translation");reader->setAiInput("translationScope","selection");QTRY_VERIFY((live=visualItem(window->contentItem(),"aiLiveSelection")) && live->isVisible());
        reader->setAiInput("view","summary");QTRY_VERIFY((live=visualItem(window->contentItem(),"aiLiveSelection")) && live->isVisible());
        QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));
        // Moving the canvas selection while planning must not substitute a different passage.
        QVERIFY(readerSurfaceForTest(window)->setProperty("selection",QVariantMap{{"page",0},{"start",0},{"end",0}}));
        QTRY_COMPARE(reader->pendingCommands(),0);
        const auto plan=reader->aiState().value("plan").toMap();QVERIFY2(!plan.isEmpty(),qPrintable(reader->aiState().value("status").toString()));
        QCOMPARE(plan.value("source_pages").toList(),QVariantList{1});
        const auto sources=plan.value("sources").toList();QCOMPARE(sources.size(),1);
        QCOMPARE(sources.first().toMap().value("snippet").toString(),exact);
        const auto parts=plan.value("parts").toList();QCOMPARE(parts.size(),1);
        const auto part=parts.first().toMap();QVERIFY(part.value("user_prompt").toString().contains("Be brief"));
        QVERIFY(part.value("user_prompt").toString().contains(exact));
        const auto wire=part.value("wire_body").toString().toUtf8();QVERIFY(!wire.isEmpty());
        QTRY_VERIFY(visualItem(window->contentItem(),"aiSelectedSummarySource"));
        QCOMPARE(visualItem(window->contentItem(),"aiSelectedSummarySource")->property("text").toString(),exact);
        QCOMPARE(server.requests.size(),0);
        auto *locate=visualItem(window->contentItem(),"aiSelectedSummarySourceLocate");QVERIFY(locate && locate->isVisible());
        QTRY_VERIFY(!readerSurfaceForTest(window)->property("positionRestoring").toBool());
        QVERIFY(QMetaObject::invokeMethod(locate,"clicked"));
        // Mac Locate flashes the frozen excerpt without replacing the live canvas candidate.
        QCOMPARE(readerSurfaceForTest(window)->property("selection").toMap().value("end").toInt(),0);
        QTRY_VERIFY(live->isVisible());QVERIFY(locate->isVisible());
        QTRY_VERIFY(!readerSurfaceForTest(window)->property("aiSourceHighlight").toMap().value("rects").toList().isEmpty());
        QCOMPARE(server.requests.size(),0);
        QTRY_COMPARE(reader->pendingCommands(),0);

        QVERIFY(reader->startAi("local",plan));QTRY_COMPARE(server.requests.size(),1);
        QTRY_VERIFY(!reader->aiState().value("running").toBool());
        const auto request=server.requests.first();QCOMPARE(request.mid(request.indexOf("\r\n\r\n")+4),wire);
        QVERIFY(reader->aiState().value("output").toString().contains("Synthetic selected summary"));
        reader->setAiInput("summaryDetail","Detailed");QVERIFY(!reader->startAi("local",plan));
        auto *keep=window->findChild<QObject *>("keepAiSummaryNote"),*notes=window->findChild<QObject *>("aiReadingNotes");
        QVERIFY(keep && notes);
        // Locate does not reselect a frozen passage. Selecting its range explicitly
        // restores that scope's saved result, without another provider request.
        QVERIFY(!keep->property("visible").toBool());
        QVERIFY(readerSurfaceForTest(window)->setProperty("selection",QVariantMap{{"page",0},{"start",0},{"end",end}}));
        QTRY_VERIFY(keep->property("enabled").toBool() && keep->property("visible").toBool());
        QCOMPARE(server.requests.size(),1);
        const auto sourceId=reader->aiState().value("summaryNoteSource").toString();QVERIFY(!sourceId.isEmpty());
        QVERIFY(QMetaObject::invokeMethod(keep,"clicked"));QTRY_COMPARE(reader->pendingCommands(),0);
        QTRY_VERIFY(!panel->property("lastKeptNoteId").toString().isEmpty());QVERIFY(!notes->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openSavedReadingNote",Q_ARG(QVariant,panel->property("lastKeptNoteId"))));
        const auto note=[&]{return notes->property("note").toMap();};
        QTRY_COMPARE(note().value("content").toString(),QString("Synthetic selected summary"));
        QCOMPARE(note().value("source_pages").toList(),QVariantList{1});
        QDirIterator understanding(cache,{"document-understanding-v2.json"},QDir::Files,QDirIterator::Subdirectories);
        QVERIFY(!understanding.hasNext());
        QDirIterator files(cache,{"ai-reading-workspace.json"},QDir::Files,QDirIterator::Subdirectories);
        QVERIFY(files.hasNext());QFile archive(files.next());QVERIFY(archive.open(QIODevice::ReadOnly));
        const auto records=QJsonDocument::fromJson(archive.readAll()).object().value("records").toArray();
        const auto source=std::find_if(records.cbegin(),records.cend(),[&](const auto &record){return record.toObject().value("id").toString()==sourceId;});
        QVERIFY(source!=records.cend());
        QCOMPARE((*source).toObject().value("source_id").toString(),QString("selection:1:0:%1").arg(end));
        QCOMPARE((*source).toObject().value("originals").toArray(),QJsonArray{exact});
        QVERIFY(QMetaObject::invokeMethod(notes,"close"));
        QCOMPARE(server.requests.size(),1);
    }

void ReaderChecks::sidebarTranslationPairsOnlyApprovedParagraphs() {
        QTest::failOnWarning(QRegularExpression(QStringLiteral(".*(TypeError:|Binding loop|ReferenceError:).*")));
        MockChatServer server;QVERIFY(server.listen());
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("synthetic-translation.pdf");
        const auto previous=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");
        const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",previous);});
        qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",scratch.filePath("cache").toUtf8());
        {
            QPdfWriter pdf(path);pdf.setResolution(72);pdf.setPageSize(QPageSize(QPageSize::A4));
            QPainter painter(&pdf);QVERIFY(painter.isActive());painter.setFont(QFont("Sans Serif",9));
            for(int page=0;page<8;++page) {
                if(page)QVERIFY(pdf.newPage());
                for(int line=0;line<14;++line)
                    painter.drawText(QPointF(30,35+line*24),QString("Public synthetic translation page %1 line %2. A bounded source stays visible for review.").arg(page+1).arg(line+1));
            }
            QVERIFY(painter.end());
        }
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);
        view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_COMPARE(reader->pageCount(),8);QTRY_COMPARE(reader->pendingCommands(),0);
        reader->requestText(0);QTRY_VERIFY(reader->textPages().contains("0"));QTRY_COMPARE(reader->pendingCommands(),0);
        const auto selected=reader->selectionText(0,0,38).value("text").toString();QVERIFY(!selected.isEmpty());
        QVERIFY(readerSurfaceForTest(window)->setProperty("selection",QVariantMap{{"page",0},{"start",0},{"end",38}}));
        readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","fixture"}});
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,"translation")));
        reader->setAiInput("translationScope","selection");
        reader->setAiInput("language","Spanish");
        auto *panel=window->findChild<QObject *>("aiPanel");QVERIFY(panel);
        const auto plan=[&]{return reader->aiState().value("plan").toMap();};
        QList<QByteArray> expectedBodies;
        const auto script=[&](const QVariantMap &prepared,bool malformed) {
            const QRegularExpression paragraph(QStringLiteral("(?m)^\\[Paragraph (\\d+); Page (\\d+)\\]$"));
            for(const auto &partValue:prepared.value("parts").toList()) {
                const auto part=partValue.toMap();const auto body=part.value("wire_body").toString().toUtf8();QVERIFY(!body.isEmpty());
                expectedBodies.append(body);
                auto markers=paragraph.globalMatch(part.value("user_prompt").toString());QVERIFY(markers.hasNext());
                QString reply = "Preamble outside the approved paragraph markers.\n";
                while(markers.hasNext()) {
                    const auto match=markers.next();
                    reply+=QString("<!--lyra:%1--> Traducción %1 [p.999]\n\n").arg(match.captured(1));
                }
                if(malformed)reply+=QStringLiteral("<!--lyra:0--> Duplicado");
                server.responses.append({{MockChatServer::delta({{"content",reply.left(6)}}),
                                          MockChatServer::delta({{"content",reply.mid(6)}}),
                                          QByteArray("data: [DONE]\n\n")},5,200});
            }
        };
        const auto verifyWire=[&] {
            QCOMPARE(server.requests.size(),expectedBodies.size());
            for(qsizetype i=0;i<expectedBodies.size();++i) {
                const auto request=server.requests.at(i);
                QCOMPARE(request.mid(request.indexOf("\r\n\r\n")+4),expectedBodies.at(i));
            }
        };
        const auto verifyPairs=[&](const QVariantMap &prepared) {
            const auto rows=reader->aiState().value("translationBlocks").toList();
            const auto sources=prepared.value("sources").toList();
            QCOMPARE(rows.size(),sources.size());QVERIFY(!rows.isEmpty());
            for(qsizetype i=0;i<rows.size();++i) {
                const auto row=rows.at(i).toMap(),source=sources.at(i).toMap();
                QCOMPARE(row.value("original"),source.value("snippet"));
                QCOMPARE(row.value("page"),source.value("page"));
                QCOMPARE(row.value("translation").toString(),QString("Traducción %1 [p.999]").arg(i));
            }
            const auto loaded=[&]{auto *saved=visualItem(window->contentItem(),"aiSavedTranslationRow0");if(!saved)return QVariantMap{};const auto entry=saved->property("entry");return entry.metaType()==QMetaType::fromType<QJSValue>()?entry.value<QJSValue>().toVariant().toMap():entry.toMap();};
            QTRY_COMPARE(loaded().value("blocks").toList(),rows);
        };

        QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_VERIFY(!plan().isEmpty());QTRY_COMPARE(reader->pendingCommands(),0);
        const auto selectedPlan=plan();QCOMPARE(selectedPlan.value("kind").toString(),QString("reading_translation"));
        QCOMPARE(selectedPlan.value("source_pages").toList(),QVariantList{1});
        QCOMPARE(selectedPlan.value("sources").toList().first().toMap().value("snippet").toString(),selected);
        QCOMPARE(server.requests.size(),0);
        script(selectedPlan,false);QVERIFY(reader->startAi("local",selectedPlan));
        QTRY_VERIFY(!reader->aiState().value("running").toBool());QTRY_COMPARE(reader->pendingCommands(),0);verifyWire();verifyPairs(selectedPlan);

        reader->setAiInput("translationScope","document");
        QVERIFY(!reader->startAi("local",selectedPlan));
        QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_VERIFY(!plan().isEmpty());QTRY_COMPARE(reader->pendingCommands(),0);
        const auto wholePlan=plan();QVERIFY(wholePlan.value("parts").toList().size()>1);
        QCOMPARE(wholePlan.value("source_pages").toList().size(),8);
        QCOMPARE(panel->property("plan").toMap(),wholePlan);QCOMPARE(server.requests.size(),1);
        script(wholePlan,false);QVERIFY(reader->startAi("local",wholePlan));
        QTRY_VERIFY(!reader->aiState().value("running").toBool());QTRY_COMPARE(reader->pendingCommands(),0);verifyWire();verifyPairs(wholePlan);

        reader->setAiInput("translationScope","selection");
        QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_VERIFY(!plan().isEmpty());QTRY_COMPARE(reader->pendingCommands(),0);
        const auto malformed=plan();script(malformed,true);QVERIFY(reader->startAi("local",malformed));
        QTRY_VERIFY(!reader->aiState().value("running").toBool());QTRY_COMPARE(reader->pendingCommands(),0);verifyWire();
        QVERIFY(reader->aiState().value("translationBlocks").toList().isEmpty());
        QVERIFY(reader->aiState().value("translationWarning").toString().contains("duplicate"));
        QVERIFY(reader->aiState().value("output").toString().contains("Duplicado"));

        reader->setAiInput("translationScope","document");
        QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_VERIFY(!plan().isEmpty());QTRY_COMPARE(reader->pendingCommands(),0);
        const auto interrupted=plan();
        const auto parts=interrupted.value("parts").toList();QVERIFY(parts.size()>1);
        expectedBodies.append(parts.first().toMap().value("wire_body").toString().toUtf8());
        MockChatServer::Response held;held.holdLast=true;
        held.chunks={MockChatServer::delta({{"content","PARTIAL_RAW_FROM_FIRST_REQUEST"}}),QByteArray("data: [DONE]\n\n")};
        server.responses.append(held);
        QVERIFY(reader->startAi("local",interrupted));
        QTRY_VERIFY(reader->aiState().value("output").toString().contains("PARTIAL_RAW_FROM_FIRST_REQUEST"));
        reader->cancelAi();
        QTRY_VERIFY(!reader->aiState().value("running").toBool());QTRY_COMPARE(reader->pendingCommands(),0);verifyWire();
        QDirIterator files(scratch.filePath("cache"),{"ai-reading-workspace.json"},QDir::Files,QDirIterator::Subdirectories);
        QVERIFY(files.hasNext());QFile archive(files.next());QVERIFY(archive.open(QIODevice::ReadOnly));
        const auto rows=QJsonDocument::fromJson(archive.readAll()).object().value("records").toArray();
        QCOMPARE(rows.size(),4);
        QCOMPARE(rows.at(2).toObject().value("status").toString(),QString("partial"));
        QVERIFY(rows.at(2).toObject().value("content").toString().contains("Duplicado"));
        const auto saved=rows.last().toObject();
        QCOMPARE(saved.value("status").toString(),QString("partial"));
        QCOMPARE(saved.value("content").toString(),QString("PARTIAL_RAW_FROM_FIRST_REQUEST"));
        QCOMPARE(saved.value("pages").toArray().toVariantList(),parts.first().toMap().value("pages").toList());
        QVERIFY(saved.value("originals").toArray().isEmpty());

        // The saved scope, not the currently selected action or passage, controls dispatch.
        const auto wholeId = rows.at(1).toObject().value("id").toString();
        QVERIFY(!wholeId.isEmpty());
        reader->prepareAi({{"action", "TranslateSelection"}, {"current_page", 0}, {"base_url", server.baseUrl()},
                           {"model", "synthetic"}, {"chatgpt_account", "synthetic-history-registration"},
                           {"document_knowledge_pages", QVariantList{}}, {"reasoning_mode", "default"},
                           {"reasoning_encoding", "none"}, {"selection", QVariantMap{{"page", 0}, {"start", 0}, {"end", 38}}}},
                          {}, {{"kind", "translation"}, {"detail", "Standard"}, {"saved_translation", wholeId}});
        QTRY_COMPARE(reader->pendingCommands(), 0);
        QVERIFY(plan().isEmpty());
        QVERIFY(reader->aiState().value("status").toString().contains("requires a saved selection"));
        verifyWire();
    }

void ReaderChecks::sidebarTranslationHistoryReopensAndReplaysTheSavedRange() {
        QTest::failOnWarning(QRegularExpression(QStringLiteral(".*(TypeError:|Binding loop|ReferenceError:).*")));
        MockChatServer server;QVERIFY(server.listen());
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("synthetic-history.pdf");
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        const auto previous=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");
        const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",previous);});
        const auto cache=scratch.filePath("cache");qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",cache.toUtf8());
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);
        view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_COMPARE(reader->pageCount(),1);QTRY_COMPARE(reader->pendingCommands(),0);
        readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic"}});
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,"translation")));
        reader->setAiInput("translationScope","selection");
        reader->setAiInput("language","French");
        const QVariantMap savedRange{{"page",0},{"start",0},{"end",12}};
        QVERIFY(readerSurfaceForTest(window)->setProperty("selection",savedRange));
        auto *panel=window->findChild<QObject *>("aiPanel");QVERIFY(panel);
        const auto plan=[&]{return reader->aiState().value("plan").toMap();};
        const auto payload=[&]{return plan().value("parts").toList().first().toMap().value("wire_body").toString().toUtf8();};
        const auto script=[&] {
            server.responses.append({{MockChatServer::delta({{"content","<!--lyra:0--> Synthetic saved translation"}}),QByteArray("data: [DONE]\n\n")},5,200});
        };
        QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));
        QTRY_VERIFY(!plan().isEmpty());QTRY_COMPARE(reader->pendingCommands(),0);
        const auto original=plan();const auto originalBody=payload();QVERIFY(!originalBody.isEmpty());
        script();QVERIFY(reader->startAi("local",original));
        QTRY_VERIFY(!reader->aiState().value("running").toBool());QTRY_COMPARE(reader->pendingCommands(),0);
        QCOMPARE(server.requests.size(),1);QVERIFY(reader->aiState().value("translationHistoryWarning").toString().isEmpty());
        QDirIterator files(cache,{"ai-reading-workspace.json"},QDir::Files,QDirIterator::Subdirectories);
        QVERIFY(files.hasNext());const auto archivePath=files.next();QVERIFY(!files.hasNext());
        QFile archive(archivePath);QVERIFY(archive.open(QIODevice::ReadOnly));const auto archived=archive.readAll();archive.close();
        QVERIFY(archived.contains("Synthetic saved translation"));QVERIFY(archived.contains("selection:1:0:12"));

        const auto reopen=[&] {
            const auto generation=reader->documentGeneration();reader->openFile(QUrl::fromLocalFile(path));
            QTRY_VERIFY(reader->documentGeneration()!=generation);QTRY_COMPARE(reader->pageCount(),1);
            QTRY_COMPARE(reader->pendingCommands(),0);
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,"translation")));
        };
        auto *history=window->findChild<QObject *>("aiTranslationHistory");QVERIFY(history);
        auto *replay=history->findChild<QObject *>("previewSavedAiTranslation");QVERIFY(replay);
        auto *savedText=history->findChild<QObject *>("aiSavedTranslationText");QVERIFY(savedText);
        const auto browse=[&] {
            QVERIFY(QMetaObject::invokeMethod(panel,"openTranslationHistory"));
            QTRY_VERIFY(history->property("visible").toBool());QTRY_COMPARE(reader->pendingCommands(),0);
        };
        reopen();
        reader->setAiInput("translationScope","document");browse();
        QCOMPARE(history->property("entries").toList().size(),0);QVERIFY(QMetaObject::invokeMethod(history,"close"));
        reader->setAiInput("translationScope","selection");reader->setAiInput("language","Spanish");
        QVERIFY(readerSurfaceForTest(window)->setProperty("selection",QVariantMap{{"page",0},{"start",2},{"end",5}}));
        browse();QTRY_VERIFY(savedText->property("text").toString().contains("Synthetic saved translation"));
        const auto savedEntry = history->property("entry").toMap();
        QVERIFY(savedEntry.value("selection").toBool());
        QCOMPARE(server.requests.size(),1);QVERIFY(replay->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(replay,"clicked"));
        QTRY_VERIFY(!plan().isEmpty());QTRY_COMPARE(reader->pendingCommands(),0);
        const auto restored=plan();
        QCOMPARE(restored.value("reading_scope").toMap().value("selection").toMap(),savedRange);
        QCOMPARE(restored.value("reading_scope").toMap().value("language").toString(),QString("French"));
        QCOMPARE(payload(),originalBody);QCOMPARE(server.requests.size(),1);

        reader->prepareAi({{"action", "TranslateSelection"}, {"current_page", 0}, {"language", "Spanish"},
                           {"base_url", server.baseUrl()}, {"model", "synthetic"},
                           {"chatgpt_account", "synthetic-history-registration"}, {"document_knowledge_pages", QVariantList{}},
                           {"selection", QVariantMap{{"page", 0}, {"start", 2}, {"end", 5}}},
                           {"reasoning_mode", "default"}, {"reasoning_encoding", "none"}},
                          {}, {{"kind", "translation"}, {"detail", "Standard"}, {"saved_translation", savedEntry.value("id")}});
        QTRY_COMPARE(reader->pendingCommands(), 0);
        QVERIFY2(!plan().isEmpty(), qPrintable(reader->aiState().value("status").toString()));
        QCOMPARE(plan().value("endpoint").toString(), QString("https://api.openai.com/v1/responses"));
        QCOMPARE(plan().value("reading_scope").toMap().value("selection").toMap(), savedRange);
        QCOMPARE(plan().value("reading_scope").toMap().value("language").toString(), QString("French"));
        QCOMPARE(plan().value("sources"), original.value("sources"));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window), "sendAi", Q_ARG(QVariant, QVariant::fromValue(reader)),
                                         Q_ARG(QVariant, plan()), Q_ARG(QVariant, QString()), Q_ARG(QVariant, QString())));
        QVERIFY(readerSurfaceForTest(window)->property("operationStatus").toString().contains("Check the ChatGPT connection"));
        QCOMPARE(server.requests.size(), 1);

        QFile source(path);QVERIFY(source.open(QIODevice::ReadOnly));const auto originalPdf=source.readAll();source.close();
        QVERIFY(source.open(QIODevice::WriteOnly|QIODevice::Append));
        const QByteArray externalComment("\n% Local fixture revision\n");QCOMPARE(source.write(externalComment),externalComment.size());source.close();
        reopen();reader->setAiInput("translationScope","selection");browse();
        QCOMPARE(history->property("entries").toList().size(),0);QCOMPARE(server.requests.size(),1);
        QVERIFY(QMetaObject::invokeMethod(history,"close"));
        QVERIFY(archive.open(QIODevice::ReadOnly));QCOMPARE(archive.readAll(),archived);archive.close();
        QVERIFY(source.open(QIODevice::WriteOnly|QIODevice::Truncate));QCOMPARE(source.write(originalPdf),qint64(originalPdf.size()));source.close();
        reopen();reader->setAiInput("translationScope","selection");browse();
        QTRY_VERIFY(savedText->property("text").toString().contains("Synthetic saved translation"));
        QVERIFY(replay->property("enabled").toBool());QCOMPARE(server.requests.size(),1);
    }

void ReaderChecks::readingSourceHighlightUsesAbsoluteDeadlinesAndRejectsStaleWork() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("synthetic-source-flash.pdf");
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));QFile pdf(path);QVERIFY(pdf.open(QIODevice::ReadOnly));const auto original=pdf.readAll();pdf.close();
        ReaderController reader;reader.openFile(QUrl::fromLocalFile(path));QTRY_COMPARE(reader.pageCount(),1);QTRY_COMPARE(reader.pendingCommands(),0);
        const auto ai=reader.aiState();ReadingSourceHighlight highlight;highlight.setReader(&reader);
        QSignalSpy revealed(&highlight,&ReadingSourceHighlight::revealed),failed(&highlight,&ReadingSourceHighlight::failed);
        const QVariantList boxes{QVariantMap{{"x_pt",40.},{"y_pt",300.},{"width_pt",200.},{"height_pt",12.}}};
        highlight.show(0,boxes);QCOMPARE(highlight.state().value("phase").toString(),QString("full"));QCOMPARE(revealed.size(),1);QCOMPARE(revealed.last().at(1).toDouble(),260.);
        highlight.cancelLookup();QCOMPARE(highlight.state().value("phase").toString(),QString("full"));
        QTest::qWait(500);QVERIFY(highlight.state().value("phase").toString()!=QString("full"));
        highlight.show(0,boxes);QTest::qWait(100);highlight.show(0,boxes);QCOMPARE(highlight.state().value("phase").toString(),QString("full"));
        // Blocking the GUI must not extend later phases into a new 1.4s sequence.
        QThread::msleep(1000);QCoreApplication::processEvents();
        QVERIFY(highlight.state().isEmpty() || highlight.state().value("phase").toString()==QString("faint"));
        QTRY_VERIFY_WITH_TIMEOUT(highlight.state().isEmpty(),500);
        highlight.locate(0,"Line 1: The quick brown fox jumps over the lazy dog.");
        QTRY_VERIFY(!highlight.state().value("rects").toList().isEmpty());QCOMPARE(failed.size(),0);
        highlight.clear();QVERIFY(highlight.state().isEmpty());
        auto *pool=QThreadPool::globalInstance();const int maximum=pool->maxThreadCount();pool->setMaxThreadCount(1);
        QSemaphore started,gate;auto blocker=QtConcurrent::run([&]{started.release();gate.acquire();});
        const auto release=qScopeGuard([&]{gate.release();blocker.waitForFinished();pool->setMaxThreadCount(maximum);});QVERIFY(started.tryAcquire(1,1000));
        highlight.show(0,boxes);const auto shown=revealed.size();
        highlight.locate(0,"Line 1: The quick brown fox jumps over the lazy dog.");
        QCOMPARE(highlight.state().value("phase").toString(),QString("full"));
        QTRY_VERIFY_WITH_TIMEOUT(highlight.state().isEmpty(),1700);
        gate.release();QTRY_COMPARE(revealed.size(),shown+1);QVERIFY(!highlight.state().isEmpty());highlight.clear();
        QSemaphore replacementStarted,replacementGate;auto replacementBlocker=QtConcurrent::run([&]{replacementStarted.release();replacementGate.acquire();});
        const auto releaseReplacement=qScopeGuard([&]{replacementGate.release();replacementBlocker.waitForFinished();});QVERIFY(replacementStarted.tryAcquire(1,1000));
        const int beforeReplacement=revealed.size();
        highlight.locate(0,"Line 1: The quick brown fox jumps over the lazy dog.");
        highlight.locate(0,"ABSENT_SYNTHETIC_READING_SOURCE_ZZZ");
        replacementGate.release();QTRY_COMPARE(revealed.size(),beforeReplacement+1);QVERIFY(highlight.state().isEmpty());
        QCOMPARE(revealed.last().at(1).toDouble(),0.);QCOMPARE(failed.size(),0);
        QSemaphore staleStarted,staleGate;auto staleBlocker=QtConcurrent::run([&]{staleStarted.release();staleGate.acquire();});
        const auto releaseStale=qScopeGuard([&]{staleGate.release();staleBlocker.waitForFinished();});QVERIFY(staleStarted.tryAcquire(1,1000));
        highlight.locate(0,"Line 1: The quick brown fox jumps over the lazy dog.");
        const auto generation=reader.documentGeneration();reader.openFile(QUrl::fromLocalFile(path));
        QTRY_VERIFY(reader.documentGeneration()!=generation);staleGate.release();QTRY_COMPARE(reader.pendingCommands(),0);
        QTRY_COMPARE(highlight.findChildren<QFutureWatcherBase *>().size(),0);QCOMPARE(revealed.size(),beforeReplacement+1);QVERIFY(highlight.state().isEmpty());QCOMPARE(failed.size(),0);
        highlight.show(0,{QVariantMap{{"x_pt",1e308},{"y_pt",30.},{"width_pt",100.},{"height_pt",10.}}});
        QCOMPARE(failed.size(),1);QVERIFY(highlight.state().isEmpty());
        QCOMPARE(reader.aiState(),ai);QVERIFY(!reader.hasUnsavedChanges());QVERIFY(pdf.open(QIODevice::ReadOnly));QCOMPARE(pdf.readAll(),original);
        QPointer<ReadingSourceHighlight> transient=new ReadingSourceHighlight;transient->setReader(&reader);
        connect(transient.data(),&ReadingSourceHighlight::stateChanged,this,[&]{delete transient.data();});
        transient->show(0,boxes);QVERIFY(transient.isNull());
        bool replaced=false;
        connect(&highlight,&ReadingSourceHighlight::stateChanged,this,[&]{
            if(!replaced && highlight.state().isEmpty()){replaced=true;highlight.show(0,{QVariantMap{{"x_pt",40.},{"y_pt",500.},{"width_pt",100.},{"height_pt",12.}}});}
        });
        highlight.show(0,boxes);highlight.show(0,boxes);QVERIFY(replaced);
        QCOMPARE(highlight.state().value("rects").toList().first().toMap().value("y").toDouble(),500.);
    }

void ReaderChecks::readingSourceHighlightPaintsNativeTransientQuads_data() {
        QTest::addColumn<bool>("dark");QTest::newRow("light")<<false;QTest::newRow("dark-narrow")<<true;
    }

void ReaderChecks::readingSourceHighlightPaintsNativeTransientQuads() {
        QFETCH(bool,dark);QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign).*"));
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("synthetic-native-source-quad.pdf");
        {
            QPdfWriter pdf(path);pdf.setResolution(72);pdf.setPageSize(QPageSize(QSizeF(595,842),QPageSize::Point));pdf.setPageMargins(QMarginsF(0,0,0,0));
            QPainter painter(&pdf);QVERIFY(painter.isActive());painter.fillRect(QRectF(250,400,80,14),Qt::black);
        }
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);window->resize(dark?700:1100,dark?600:820);
        readerSurfaceForTest(window)->setProperty("appearance",dark?"dark":"light");readerSurfaceForTest(window)->setProperty("paperAppearance","original");
        view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_COMPARE(reader->pageCount(),1);QTRY_COMPARE(reader->pendingCommands(),0);
        QTRY_VERIFY(!readerSurfaceForTest(window)->property("positionRestoring").toBool());QVERIFY(settleReaderViewport(window));QVERIFY(settleRasterWork(reader));
        auto *flash=window->findChild<ReadingSourceHighlight *>("readingSourceHighlight");QVERIFY(flash);
        auto *overlay=visualItem(window->contentItem(),"paperAiSourceHighlight");QVERIFY(overlay);
        const auto ai=reader->aiState();
        const QVariantList boxes{QVariantMap{{"x_pt",250.},{"y_pt",400.},{"width_pt",80.},{"height_pt",14.}}};
        QVERIFY(readerSurfaceForTest(window)->setProperty("positionRestoring",true));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"locateReadingSource",Q_ARG(QVariant,0),Q_ARG(QVariant,"Synthetic source")));
        QVERIFY(readerSurfaceForTest(window)->property("operationStatus").toString().contains("still restoring"));QVERIFY(flash->state().isEmpty());
        QVERIFY(readerSurfaceForTest(window)->setProperty("operationStatus",""));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"revealReadingSource",Q_ARG(QVariant,0),Q_ARG(QVariant,boxes)));
        QVERIFY(readerSurfaceForTest(window)->property("operationStatus").toString().contains("still restoring"));QVERIFY(flash->state().isEmpty());
        QVERIFY(readerSurfaceForTest(window)->setProperty("positionRestoring",false));
        QSignalSpy frames(window,&QQuickWindow::frameSwapped);const auto count=frames.size();
        flash->show(0,boxes);window->requestUpdate();QTRY_VERIFY(frames.size()>count);
        QTRY_VERIFY(overlay->isVisible());QCOMPARE(readerSurfaceForTest(overlay)->property("annotations").toList().first().toMap().value("blend").toString(),QString("normal"));
        const auto colour=window->grabWindow();QVERIFY(!colour.isNull());
        QCOMPARE(flash->state().value("phase").toString(),QString("full"));
        const double zoom=readerSurfaceForTest(window)->property("zoom").toDouble();const auto point=overlay->mapToScene(QPointF(290*zoom,407*zoom));
        const QPoint pixel(qRound(point.x()*colour.width()/window->width()),qRound(point.y()*colour.height()/window->height()));
        QVERIFY(colour.rect().contains(pixel));const auto painted=colour.pixelColor(pixel);
        const auto completed=reader->completedRasters();flash->clear();const auto beforeClear=frames.size();window->requestUpdate();QTRY_VERIFY(frames.size()>beforeClear);
        const auto plain=window->grabWindow();QVERIFY(!plain.isNull());const auto base=plain.pixelColor(pixel);
        qInfo()<<"Source flash native pixels:"<<painted<<"base:"<<base;
        QVERIFY(base.red()<5 && base.green()<5 && base.blue()<5);
        // Normal source flash tints black; a Multiply selection would leave it black.
        QVERIFY(painted.red()>40 && painted.green()>20 && painted.blue()<20);
        QVERIFY(!overlay->isVisible());QCOMPARE(reader->completedRasters(),completed);QCOMPARE(reader->aiState(),ai);QVERIFY(!reader->hasUnsavedChanges());
        const auto evidence=qEnvironmentVariable("LYRA_READER_AI_REFERENCE_EVIDENCE");
        if(!evidence.isEmpty()){const auto name=evidence+"-source-flash-"+(dark?QString("dark"):QString("light"));QVERIFY(colour.save(name+".png"));QVERIFY(plain.save(name+"-cleared.png"));}
    }

void ReaderChecks::readingSourceCardsSelectAndCopyCanonicalNativeRanges_data() {
        QTest::addColumn<bool>("dark");QTest::newRow("light")<<false;QTest::newRow("dark")<<true;
    }

void ReaderChecks::readingSourceCardsSelectAndCopyCanonicalNativeRanges() {
        QFETCH(bool,dark);
        QTest::failOnWarning(QRegularExpression(QStringLiteral(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign).*")));
        RecordingClipboardWorkspace workspace;QQmlApplicationEngine engine;
        engine.addImageProvider("lyrapreview",new NativeImageProvider);
        engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());
        engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
        const auto close=qScopeGuard([&]{window->close();});window->resize(900,700);readerSurfaceForTest(window)->setProperty("appearance",dark?"dark":"light");
        const QString raw=QString::fromUtf8("A\r\n中文\rB\nemoji 👩‍🔬 é\u2028line\u2029paragraph\u00a0end");
        QQmlComponent component(&engine,QUrl("qrc:/qml/AiSelectionExcerpt.qml"));
        QScopedPointer<QObject> object(component.createWithInitialProperties({{"app",QVariant::fromValue(readerSurfaceForTest(window))},
            {"title","Synthetic selected passage"},{"text",raw},{"range",QVariantMap{{"page",0},{"start",0},{"end",1}}},
            {"prepared",true},{"labelName","nativeSourceFixture"}}));
        QVERIFY2(object,qPrintable(component.errorString()));auto *card=qobject_cast<QQuickItem *>(object.data());QVERIFY(card);
        card->setParentItem(window->contentItem());card->setX(40);card->setY(160);card->setWidth(320);card->setZ(100);
        auto *canonical=visualItem(card,"nativeSourceFixture"),*area=visualItem(card,"nativeSourceFixtureText");QVERIFY(canonical && area);
        QTRY_COMPARE(canonical->property("text").toString(),raw);
        auto *quick=area->property("textDocument").value<QQuickTextDocument *>();QVERIFY(quick && quick->textDocument());
        const auto native=quick->textDocument()->toRawText();QVERIFY(native!=raw);
        QVERIFY(area->property("readOnly").toBool() && area->property("selectByMouse").toBool() && area->property("selectByKeyboard").toBool());
        ReadingTextGeometry geometry;
        QCOMPARE(geometry.sourceSelection(quick,raw,0,int(native.size())).value("text").toString(),raw);
        QCOMPARE(geometry.sourceSelection(quick,raw,2,0).value("text").toString(),QString("A\r\n"));
        QVERIFY(geometry.sourceSelection(quick,raw+"changed",0,int(native.size())).contains("error"));
        QVERIFY(geometry.sourceSelection(quick,raw,-1,0).contains("error"));
        QVERIFY(geometry.sourceSelection(quick,raw,0,int(native.size())+1).contains("error"));
        const auto emoji=native.indexOf(QString::fromUtf8("👩"));QVERIFY(emoji>=0);
        QVERIFY(geometry.sourceSelection(quick,raw,int(emoji)+1,int(emoji)+2).contains("error"));
        window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);
        area->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(area->hasActiveFocus());
        QTest::keyClick(window,Qt::Key_A,Qt::ControlModifier);QTest::keyClick(window,Qt::Key_C,Qt::ControlModifier);
        QTRY_COMPARE(workspace.copies,1);QCOMPARE(workspace.copied,raw);
        QVERIFY(area->setProperty("cursorPosition",0));
        QTest::keyClick(window,Qt::Key_Right,Qt::ShiftModifier);QTest::keyClick(window,Qt::Key_Right,Qt::ShiftModifier);
        QTRY_COMPARE(area->property("selectionEnd").toInt(),2);
        QTest::keyClick(window,Qt::Key_C,Qt::ControlModifier);QTRY_COMPARE(workspace.copies,2);QCOMPARE(workspace.copied,QString("A\r\n"));
        auto *menu=card->findChild<QObject *>("nativeSourceFixtureMenu");QVERIFY(menu);
        QTest::keyClick(window,Qt::Key_Menu);QTRY_VERIFY(menu->property("opened").toBool());
        QVERIFY(menu->setProperty("currentIndex",0));
        auto *copy=qobject_cast<QQuickItem *>(card->findChild<QObject *>("nativeSourceFixtureCopy"));QVERIFY(copy && copy->window());
        auto *menuWindow=copy->window();menuWindow->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),menuWindow);
        copy->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(menuWindow,Qt::Key_Return);QTRY_COMPARE(workspace.copies,3);QCOMPARE(workspace.copied,QString("A\r\n"));
        QTRY_VERIFY(!menu->property("visible").toBool());
        // Recreated DTO objects for the same range must not clear a native selection.
        QVERIFY(card->setProperty("range",QVariant::fromValue(engine.evaluate("({page:0,start:0,end:1})"))));
        QCOMPARE(area->property("selectionEnd").toInt(),2);
        area->forceActiveFocus(Qt::TabFocusReason);
        QTest::mouseClick(window,Qt::RightButton,Qt::NoModifier,area->mapToScene(QPointF(8,8)).toPoint());
        QTRY_VERIFY(menu->property("opened").toBool());
        workspace.newTab();QTRY_VERIFY(!menu->property("visible").toBool());
        QTRY_COMPARE(area->property("selectionStart").toInt(),area->property("selectionEnd").toInt());
        QCOMPARE(workspace.copies,3);QCOMPARE(canonical->property("text").toString(),raw);
        const auto evidence=qEnvironmentVariable("LYRA_READER_AI_REFERENCE_EVIDENCE");
        if(!evidence.isEmpty())QVERIFY(window->grabWindow().save(evidence+"-source-copy-"+(dark?QString("dark"):QString("light"))+".png"));
    }

void ReaderChecks::inlineReadingDisclosuresUseNativeGlyphBoundariesAndLeaveAttachmentsIntact() {
        QTest::failOnWarning(QRegularExpression(QStringLiteral(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign).*")));
        NativeCorpus::Viewer view;QVERIFY(view.window);view.window->resize(700,600);
        QQmlComponent component(&view.engine);component.setData(R"QML(import QtQuick
import QtQuick.Controls
TextArea { width: 230; font.family: "serif"; font.pixelSize: 18; padding: 0; wrapMode: TextEdit.Wrap; textFormat: TextEdit.RichText; readOnly: true; selectByMouse: true; selectByKeyboard: true }
)QML",QUrl("qrc:/checks/InlineGeometry.qml"));
        QScopedPointer<QObject> object(component.create());QVERIFY2(object,qPrintable(component.errorString()));auto *area=qobject_cast<QQuickItem *>(object.data());QVERIFY(area);area->setParentItem(view.window->contentItem());
        ReadingTextGeometry geometry;
        const QStringList passages{QStringLiteral("Office affinity efficient ligatures remain whole. ").repeated(20),QString::fromUtf8("组合字 é 👩‍💻 与 emoji 必须保持完整。 ").repeated(20),QString::fromUtf8("تظل الحروف العربية متصلة وتبقى حدود النص صحيحة. ").repeated(20)};
        for(const auto &text:passages){
            area->setProperty("text",text);QTRY_VERIFY(area->property("contentHeight").toDouble()>200);
            auto *document=area->property("textDocument").value<QQuickTextDocument *>();QVERIFY(document && document->textDocument());
            const auto beforePlain=document->textDocument()->toPlainText(),beforeHtml=document->textDocument()->toHtml();
            const auto left=area->property("leftPadding").toDouble(),right=area->property("rightPadding").toDouble();
            const auto metrics=geometry.tail(document,180,3,60,area->width()-left-right);QVERIFY(metrics.value("measured").toBool());QVERIFY(metrics.value("hidden").toBool());QVERIFY(metrics.value("inline").toBool());
            const auto x=metrics.value("x").toDouble();QVERIFY(x>=0 && x+60<=area->width());QVERIFY(metrics.value("bottom").toDouble()<=180.5);
            const auto plain=document->textDocument()->toPlainText();const auto cut=metrics.value("cut_position").toInt();QVERIFY(cut>=0 && cut<plain.size());QTextBoundaryFinder boundary(QTextBoundaryFinder::Grapheme,plain);boundary.setPosition(cut);QVERIFY(boundary.isAtBoundary());
            QRectF cursor;QVERIFY(QMetaObject::invokeMethod(area,"positionToRectangle",Q_RETURN_ARG(QRectF,cursor),Q_ARG(int,cut)));
            // Document geometry excludes the style's actual padding. Compare in control coordinates.
            const auto edge=left+(metrics.value("rtl").toBool()?x+63:x-3);QVERIFY2(std::abs(cursor.x()-edge)<1.01,qPrintable(QString("Native cursor edge %1, suffix prefix %2").arg(cursor.x()).arg(edge)));
            QCOMPARE(document->textDocument()->toPlainText(),beforePlain);QCOMPARE(document->textDocument()->toHtml(),beforeHtml);
        }
        area->setProperty("text",QStringLiteral("x")+QString(QChar(0x0301)).repeated(8192));
        auto *combining=area->property("textDocument").value<QQuickTextDocument *>();QVERIFY(combining);QTRY_VERIFY(combining->textDocument()->toPlainText().size()>8000);
        const auto bounded=geometry.tail(combining,area->property("contentHeight").toDouble()+1,0,60,area->width());QVERIFY(bounded.value("measured").toBool());QVERIFY(!bounded.value("inline").toBool());
        area->setProperty("text",QStringLiteral("<p>Keep this figure visible.</p><p><img src='qrc:/icons/document.svg' width='100' height='50'/></p>"));
        QTRY_VERIFY(area->property("contentHeight").toDouble()>50);auto *document=area->property("textDocument").value<QQuickTextDocument *>();QVERIFY(document);
        const auto attachment=geometry.tail(document,area->property("contentHeight").toDouble()+1,0,60,area->width());QVERIFY(attachment.value("measured").toBool());QVERIFY(!attachment.value("inline").toBool());
        QVERIFY(!geometry.tail(nullptr,180,3,60,230).value("measured").toBool());QVERIFY(!geometry.tail(document,-1,3,60,230).value("measured").toBool());QVERIFY(!geometry.tail(document,180,3,60,std::numeric_limits<double>::quiet_NaN()).value("measured").toBool());
    }

void ReaderChecks::termControlPacketsRejectMalformedInputWithoutMutatingTheOwner() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("term-control.pdf");
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        const auto old=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",old);});
        qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",scratch.filePath("cache").toUtf8());
        ReaderController reader;reader.openFile(QUrl::fromLocalFile(path));QTRY_VERIFY(reader.pageCount()==1 && !reader.loading() && !reader.pendingCommands());
        const auto document=reader.documentHandle();
        auto future=QtConcurrent::run([document] {
            LyraReaderBuffer error{};auto *closed=lyra_reader_desktop_term_new(nullptr,&error);
            const bool rejected=!closed && error.len>0;lyra_reader_desktop_buffer_free(error);if(!rejected)return QString("Closed parent was accepted");
            error={};auto *term=lyra_reader_desktop_term_new(document.get(),&error);
            lyra_reader_desktop_buffer_free(error);if(!term)return QString("Synthetic source could not be captured");
            const auto cleanup=qScopeGuard([&]{lyra_reader_desktop_term_free(term);});
            const QList<QByteArray> packets{QByteArray("{"),QByteArray(1,char(0xff)),QByteArray("[]"),
                QByteArray("{\"op\":\"start\",\"plan\":{}}"),QByteArray(8*1024*1024+1,'x')};
            for(const auto &packet:packets) {
                LyraReaderBuffer output{},failure{};
                const bool ok=lyra_reader_desktop_term_command(term,reinterpret_cast<const std::uint8_t *>(packet.constData()),std::size_t(packet.size()),&output,&failure);
                const bool protectedOutput=!ok && !output.data && output.len==0 && failure.len>0;
                lyra_reader_desktop_buffer_free(output);lyra_reader_desktop_buffer_free(failure);
                if(!protectedOutput)return QString("Malformed control packet changed the output or hid its failure");
            }
            lyra_reader_desktop_term_free(nullptr);return QString{};
        });
        QTRY_VERIFY_WITH_TIMEOUT(future.isFinished(),10000);QVERIFY2(future.result().isEmpty(),qPrintable(future.result()));
        QVERIFY(reader.aiState().isEmpty() || !reader.aiState().value("running").toBool());QVERIFY(!reader.hasUnsavedChanges());
    }

void ReaderChecks::translationTermsUseAnIndependentReviewedPopover_data() {
        QTest::addColumn<bool>("dark");QTest::newRow("wide-light")<<false;QTest::newRow("narrow-dark")<<true;
    }

void ReaderChecks::translationTermsUseAnIndependentReviewedPopover() {
        QFETCH(bool,dark);
        QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign|Required property).*"));
        MockChatServer server;QVERIFY(server.listen());QTemporaryDir scratch;QVERIFY(scratch.isValid());
        const auto path=scratch.filePath("synthetic-term.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        const auto old=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",old);});
        qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",scratch.filePath("cache").toUtf8());
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);
        const auto size=dark?QSize(700,600):QSize(1200,820);window->setMaximumSize(size);window->resize(size);readerSurfaceForTest(window)->setProperty("appearance",dark?"dark":"light");
        readerSurfaceForTest(window)->setProperty("reduceMotion",false);
        readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic-term-ui"}});
        const auto oldWhole=view.workspace.chatGptAccounts()->useForWholeDocument();
        const auto restoreAccount=qScopeGuard([&]{view.workspace.chatGptAccounts()->setUseForWholeDocument(oldWhole);});
        view.workspace.chatGptAccounts()->setUseForWholeDocument(false);
        view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,"translation")));
        reader->setAiInput("translationShowOriginal",true);
        reader->prepareAi({{"action","SummarizeDocument"},{"current_page",0},{"base_url",server.baseUrl()},{"model","synthetic-term-ui"},
            {"language","English"},{"document_knowledge_pages",QVariantList{}},{"reasoning_mode","default"},{"reasoning_encoding","none"}},
            {},{{"kind","translation"},{"detail","Standard"}});
        QTRY_COMPARE(reader->pendingCommands(),0);const auto plan=reader->aiState().value("plan").toMap();QVERIFY(!plan.isEmpty());
        QCOMPARE(plan.value("parts").toList().size(),1);
        const auto part=plan.value("parts").toList().first().toMap();QString translated;
        const QRegularExpression marker(QStringLiteral("(?m)^\\[Paragraph (\\d+); Page (\\d+)\\]$"));
        auto markers=marker.globalMatch(part.value("user_prompt").toString());QVERIFY(markers.hasNext());
        while(markers.hasNext()){const auto item=markers.next();translated+=QString("<!--lyra:%1--> **Saved translation** %1 [p.%2].\n\n```text\nsynthetic_code\n```\n\n| Heading | Value |\n| --- | --- |\n| Cell | 1 |\n\n").arg(item.captured(1),item.captured(2));}
        server.responses.append({{MockChatServer::delta({{"content",translated}}),QByteArray("data: [DONE]\n\n")},5,200});
        QVERIFY(reader->startAi("local",plan));QTRY_VERIFY(!reader->aiState().value("running").toBool());QTRY_COMPARE(reader->pendingCommands(),0);
        QTRY_COMPARE(server.requests.size(),1);
        QQuickItem *row=nullptr;
        const auto entry=[&] {row=visualItem(window->contentItem(),"aiSavedTranslationRow0");if(!row)return QVariantMap{};const auto value=row->property("entry");return value.metaType()==QMetaType::fromType<QJSValue>()?value.value<QJSValue>().toVariant().toMap():value.toMap();};
        QTRY_VERIFY(entry().value("terms").toStringList().contains("LyraReader"));QVERIFY(row);
        auto *original=visualItem(row,"aiTranslationOriginal0");QVERIFY(original && original->isVisible());
        // Scene visibility alone does not mean this point is inside the animated
        // drawer and lazy paragraph clips. Inject the real context event only
        // after its intended text target is actually reachable.
        QVERIFY(settleReaderViewport(window));
        window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);original->forceActiveFocus();
        QTRY_VERIFY(original->hasActiveFocus());
        const auto targetVisible=[&] {
            const QPointF local(8,8);
            if(original->width()<=local.x() || original->height()<=local.y())return false;
            for(auto *item=original;item;item=item->parentItem())
                if(item->clip() && !item->boundingRect().contains(original->mapToItem(item,local)))return false;
            return QRectF(0,0,window->width(),window->height()).contains(original->mapToScene(local));
        };
        QTRY_VERIFY(targetVisible());
        const auto point=original->mapToScene(QPointF(8,8)).toPoint();
        QTest::mouseClick(window,Qt::RightButton,Qt::NoModifier,point);
        auto *menu=row->findChild<QObject *>("aiTranslationTermsMenu0");QVERIFY(menu);QTRY_VERIFY(menu->property("opened").toBool());
        QCOMPARE(menu->property("parent").value<QQuickItem *>(),original);
        QList<QQuickItem *> textControls;
        const std::function<void(QQuickItem *)> collectText=[&](QQuickItem *item){
            if(item->objectName().startsWith("aiTranslationAnswer0") && item->objectName()!="aiTranslationAnswer0Reasoning"
                    && item->property("textDocument").isValid())textControls.append(item);
            for(auto *child:item->childItems())collectText(child);
        };collectText(row);QVERIFY(textControls.size()>=6);
        for(auto *control:textControls){
            auto *handler=control->findChild<QObject *>("readingContextMenu",Qt::FindDirectChildrenOnly);
            QVERIFY2(handler,qPrintable(control->objectName()));
            const auto value=handler->property("menu");
            auto *bound=value.metaType()==QMetaType::fromType<QJSValue>()?value.value<QJSValue>().toQObject():value.value<QObject *>();
            QVERIFY2(bound==menu,qPrintable(control->objectName()+": "+value.toString()));
        }
        QQmlExpression selectAll(QQmlEngine::contextForObject(menu),menu,QStringLiteral("itemAt(1)"));
        auto *selectAction=selectAll.evaluate().value<QObject *>();QVERIFY(selectAction && selectAction->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(selectAction,"triggered"));QVERIFY(!original->property("selectedText").toString().isEmpty());
        QVERIFY(QMetaObject::invokeMethod(menu,"close"));QTRY_VERIFY(!menu->property("visible").toBool());
        int keyboardMenus=0;
        for(auto *control:textControls){
            const auto *quick=control->property("textDocument").value<QQuickTextDocument *>();QVERIFY(quick && quick->textDocument());
            const auto plain=quick->textDocument()->toPlainText();
            if(!plain.contains("Saved translation") && plain!="synthetic_code" && plain!="Heading")continue;
            window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);control->forceActiveFocus();QTRY_VERIFY(control->hasActiveFocus());
            QTest::keyClick(window,Qt::Key_F10,Qt::ShiftModifier);QTRY_VERIFY(menu->property("opened").toBool());
            QCOMPARE(menu->property("parent").value<QQuickItem *>(),control);++keyboardMenus;
            QVERIFY(QMetaObject::invokeMethod(menu,"close"));QTRY_VERIFY(!menu->property("visible").toBool());
        }
        QCOMPARE(keyboardMenus,3);window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);
        original->forceActiveFocus();QTest::keyClick(window,Qt::Key_Menu);QTRY_VERIFY(menu->property("opened").toBool());
        QObject *explain=nullptr;QTRY_VERIFY((explain=menu->findChild<QObject *>("explainAiTranslationTerm0")));QVERIFY(explain->property("text").toString().contains("LyraReader"));
        QTRY_VERIFY(explain->property("enabled").toBool());
        reader->setAiInput("question","Unsent main draft stays unchanged");const auto main=reader->aiState();
        QCOMPARE(main.value("input").toMap().value("question").toString(),QString("Unsent main draft stays unchanged"));
        QVERIFY(QMetaObject::invokeMethod(explain,"triggered"));QVERIFY(QMetaObject::invokeMethod(menu,"close"));
        auto *task=visualItem(window->contentItem(),"aiTranslationTask");QVERIFY(task);
        auto *popup=task->findChild<QObject *>("aiTermPopup");QVERIFY(popup);QTRY_VERIFY(popup->property("opened").toBool());
        auto *worker=reader->readingTerm();QVERIFY(worker);const auto state=[&]{return worker->property("state").toMap();};
        QTRY_COMPARE(state().value("phase").toString(),QString("preview"));QCOMPARE(server.requests.size(),1);QCOMPARE(reader->aiState(),main);
        QCOMPARE(qRound(popup->property("width").toDouble()),340);QCOMPARE(qRound(popup->property("height").toDouble()),300);
        const auto prepared=state().value("plan").toMap();QCOMPARE(prepared.value("kind").toString(),QString("reading_term"));
        auto *review=window->findChild<QQuickWindow *>("aiTaskReviewWindow");QVERIFY(review);
        QVERIFY(QMetaObject::invokeMethod(popup,"showReview"));QTRY_VERIFY(review->isVisible());
        auto *show=review->findChild<QObject *>("showAiReviewBody");QVERIFY(show);QVERIFY(QMetaObject::invokeMethod(show,"clicked"));
        auto *body=visualItem(review->contentItem(),"aiReviewWireBody");QVERIFY(body);
        QCOMPARE(body->property("text").toString(),prepared.value("parts").toList().first().toMap().value("wire_body").toString());
        review->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),review);QTest::keyClick(review,Qt::Key_Escape);QTRY_VERIFY(!review->isVisible());QVERIFY(popup->property("visible").toBool());QCOMPARE(server.requests.size(),1);
        QVERIFY(QMetaObject::invokeMethod(popup,"showReview"));QTRY_VERIFY(review->isVisible());
        server.responses.append({{MockChatServer::delta({{"content","A concise LyraReader explanation [p.1], unverified [p.99]."}}),QByteArray("data: [DONE]\n\n")},5,200});
        QVERIFY(QMetaObject::invokeMethod(show,"clicked"));const auto reviewedWire=body->property("text").toString().toUtf8();QVERIFY(!reviewedWire.isEmpty());
        auto *send=visualItem(review->contentItem(),"sendReviewedAiTask");QVERIFY(send && send->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(send,"clicked"));QTRY_COMPARE(server.requests.size(),2);
        QTRY_COMPARE(state().value("phase").toString(),QString("done"));
        const auto request=server.requests.last();QCOMPARE(request.mid(request.indexOf("\r\n\r\n")+4),reviewedWire);
        QCOMPARE(state().value("sent_pages").toList(),QVariantList{1});QCOMPARE(reader->aiState(),main);
        const auto evidence=qEnvironmentVariable("LYRA_READER_AI_REFERENCE_EVIDENCE");if(!evidence.isEmpty())QVERIFY(window->grabWindow().save(evidence+(dark?"-term-dark.png":"-term-light.png")));
        QVERIFY(QMetaObject::invokeMethod(popup,"close"));QTRY_VERIFY(!popup->property("visible").toBool());QTRY_VERIFY(state().isEmpty());
        QTRY_VERIFY(original->hasActiveFocus());
        QVERIFY(!reader->startAiTerm("local",prepared));QCOMPARE(server.requests.size(),2);QCOMPARE(reader->aiState(),main);
        // Reopen during the outgoing fade. The old close callback must not retire the new worker.
        QVERIFY(QMetaObject::invokeMethod(explain,"triggered"));QTRY_VERIFY(popup->property("opened").toBool());
        QTRY_COMPARE(state().value("phase").toString(),QString("preview"));const auto firstReplacement=state().value("plan").toMap();
        QVERIFY(QMetaObject::invokeMethod(popup,"close"));QVERIFY(QMetaObject::invokeMethod(explain,"triggered"));
        QTRY_VERIFY(popup->property("opened").toBool());QTRY_COMPARE(state().value("phase").toString(),QString("preview"));
        QVERIFY(state().value("plan").toMap().value("term_token")!=firstReplacement.value("term_token"));
        QVERIFY(!reader->startAiTerm("local",firstReplacement));QCOMPARE(server.requests.size(),2);
        const auto credentialPlan=state().value("plan").toMap();
        readerSurfaceForTest(window)->setProperty("pendingAiPurpose","term");readerSurfaceForTest(window)->setProperty("pendingAiReader",QVariant::fromValue(reader));
        readerSurfaceForTest(window)->setProperty("pendingAiPlan",credentialPlan);readerSurfaceForTest(window)->setProperty("credentialReadId",12345.0);
        auto *credential=window->findChild<QObject *>("aiCredentialDialog");QVERIFY(credential);
        QVERIFY(QMetaObject::invokeMethod(credential,"open"));QTRY_VERIFY(credential->property("opened").toBool());
        auto *key=visualItem(window->contentItem(),"requestAiCredential");QVERIFY(key);key->setProperty("text","synthetic-unsubmitted-key");
        QVERIFY(QMetaObject::invokeMethod(popup,"close"));QTRY_VERIFY(!credential->property("visible").toBool());
        QTRY_VERIFY(!popup->property("visible").toBool());QVERIFY(key->property("text").toString().isEmpty());
        QVERIFY(!readerSurfaceForTest(window)->property("pendingAiReader").value<QObject *>());QCOMPARE(readerSurfaceForTest(window)->property("credentialReadId").toDouble(),-1.0);
        QVERIFY(QMetaObject::invokeMethod(view.workspace.credentials(),"finished",Q_ARG(quint64,quint64(12345)),Q_ARG(QString,QString("read")),
            Q_ARG(QString,QString("synthetic-late-key")),Q_ARG(QString,QString())));
        QCOMPARE(server.requests.size(),2);QVERIFY(state().isEmpty());
        QVERIFY(QMetaObject::invokeMethod(explain,"triggered"));QTRY_VERIFY(popup->property("opened").toBool());
        QTRY_COMPARE(state().value("phase").toString(),QString("preview"));
        QVERIFY(QMetaObject::invokeMethod(popup,"showReview"));QTRY_VERIFY(review->isVisible());
        auto changedSettings=readerSurfaceForTest(window)->property("aiSettings").toMap();changedSettings.insert("model","another-synthetic-term-model");
        readerSurfaceForTest(window)->setProperty("aiSettings",changedSettings);QTRY_VERIFY(!popup->property("visible").toBool());
        QTRY_VERIFY(!review->property("visible").toBool());QTRY_VERIFY(state().isEmpty());QCOMPARE(server.requests.size(),2);
        QCOMPARE(reader->aiState().value("input").toMap().value("question"),main.value("input").toMap().value("question"));
        QCOMPARE(reader->aiState().value("output"),main.value("output"));
        readerSurfaceForTest(window)->setProperty("reduceMotion",true);
        QVERIFY(QMetaObject::invokeMethod(explain,"triggered"));QTRY_VERIFY(popup->property("opened").toBool());
        QTRY_COMPARE(state().value("phase").toString(),QString("preview"));
        QTRY_VERIFY(review->isVisible());QVERIFY(QMetaObject::invokeMethod(review,"cancel"));QVERIFY(QMetaObject::invokeMethod(popup,"close"));QTRY_VERIFY(!popup->property("visible").toBool());QTRY_VERIFY(state().isEmpty());
        QCOMPARE(server.requests.size(),2);
    }

void ReaderChecks::termCancellationAndLatePreparationNeverReplaceTheMainRequest() {
        MockChatServer server;QVERIFY(server.listen());QTemporaryDir scratch;QVERIFY(scratch.isValid());
        const auto path=scratch.filePath("synthetic-term-cancel.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        const auto old=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",old);});
        qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",scratch.filePath("cache").toUtf8());
        ReaderController reader;reader.openFile(QUrl::fromLocalFile(path));QTRY_VERIFY(reader.pageCount()==1 && !reader.loading() && !reader.pendingCommands());
        QVariantMap request{{"action","DocumentChat"},{"current_page",0},{"question","Synthetic main question"},
            {"base_url",server.baseUrl()},{"model","synthetic-term-cancel"},{"document_knowledge_pages",QVariantList{}},
            {"reasoning_mode","default"},{"reasoning_encoding","none"}};
        reader.prepareAi(request);QTRY_COMPARE(reader.pendingCommands(),0);const auto mainPlan=reader.aiState().value("plan").toMap();QVERIFY(!mainPlan.isEmpty());
        server.responses.append({{MockChatServer::delta({{"content","MAIN_PARTIAL_STAYS"}}),QByteArray("data: [DONE]\n\n")},5,200,true});
        QVERIFY(reader.startAi("local",mainPlan));QTRY_VERIFY(reader.aiState().value("output").toString().contains("MAIN_PARTIAL_STAYS"));
        auto *term=qobject_cast<ReadingTermController *>(reader.readingTerm());QVERIFY(term);
        request.insert("action","SummarizeDocument");request.insert("question","LyraReader");request.insert("language","English");
        QVERIFY(term->prepare(request));QTRY_COMPARE(term->state().value("phase").toString(),QString("preview"));
        const auto termPlan=term->state().value("plan").toMap();
        server.responses.append({{MockChatServer::delta({{"reasoning_content","Separate synthetic reasoning"}}),MockChatServer::delta({{"content","TERM_PARTIAL_ONLY"}}),MockChatServer::usage(),QByteArray("data: [DONE]\n\n")},5,200,true});
        QVERIFY(reader.startAiTerm("local",termPlan));QTRY_VERIFY(term->state().value("output").toString().contains("TERM_PARTIAL_ONLY"));
        QTRY_VERIFY(!term->state().value("reasoning").toString().isEmpty());QTRY_VERIFY(term->state().contains("usage"));
        QCOMPARE(term->state().value("phase").toString(),QString("running"));QTRY_COMPARE(server.activeConnections(),2);
        term->dismiss();QVERIFY(!reader.startAiTerm("local",termPlan));QCOMPARE(term->state().value("output").toString(),QString("TERM_PARTIAL_ONLY"));
        QTRY_COMPARE(server.activeConnections(),1);QVERIFY(reader.aiState().value("running").toBool());
        QVERIFY(reader.aiState().value("output").toString().contains("MAIN_PARTIAL_STAYS"));
        QVERIFY(term->prepare(request));term->cancel();QTest::qWait(150);QVERIFY(term->state().isEmpty());QCOMPARE(server.requests.size(),2);
        QVERIFY(reader.aiState().value("running").toBool());
        QVERIFY(term->prepare(request));reader.openFile(QUrl::fromLocalFile(path));
        QTRY_VERIFY(reader.pageCount()==1 && !reader.loading() && !reader.pendingCommands());QTest::qWait(150);
        QVERIFY(term->state().isEmpty());QVERIFY(!reader.startAiTerm("local",termPlan));QCOMPARE(server.requests.size(),2);
        QTRY_COMPARE(server.activeConnections(),0);
    }

void ReaderChecks::termChatGptAdmissionUsesItsOwnPreviewAndKeepsTheExistingGrant() {
        NativeCorpus::Viewer view;QVERIFY(view.window);QTemporaryDir scratch;QVERIFY(scratch.isValid());
        const auto path=scratch.filePath("synthetic-term-chatgpt.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());
        auto *accounts=view.workspace.chatGptAccounts();QSettings settings;
        const QString roster="chatGptPlan/accounts",selected="chatGptPlan/selected",whole="chatGptPlan/useForWholeDocument";
        const auto previousRoster=settings.value(roster),previousSelected=settings.value(selected),previousWhole=settings.value(whole);
        const auto restore=qScopeGuard([&]{
            for(const auto &entry:QList<QPair<QString,QVariant>>{{roster,previousRoster},{selected,previousSelected},{whole,previousWhole}})
                if(entry.second.isValid())settings.setValue(entry.first,entry.second);else settings.remove(entry.first);
            settings.sync();accounts->selectAccount(previousSelected.toString());
        });
        const QString id="synthetic-term-registration";
        settings.setValue(roster,QVariantList{QVariantMap{{"id",id},{"connected",true},{"model","synthetic-term-model"},
            {"models",QVariantList{QVariantMap{{"id","synthetic-term-model"}}}}}});settings.setValue(selected,id);settings.setValue(whole,true);settings.sync();
        accounts->selectAccount(id);QVERIFY(accounts->connected() && accounts->useForWholeDocument());
        auto *term=qobject_cast<ReadingTermController *>(reader->readingTerm());QVERIFY(term);
        QVariantMap request{{"action","SummarizeDocument"},{"current_page",0},{"question","LyraReader"},{"language","English"},
            {"base_url","http://127.0.0.1:1/v1"},{"model","synthetic-term-model"},{"chatgpt_account",id},
            {"document_knowledge_pages",QVariantList{}},{"reasoning_mode","default"},{"reasoning_encoding","none"}};
        QVERIFY(term->prepare(request));QTRY_COMPARE(term->state().value("phase").toString(),QString("preview"));
        const auto plan=term->state().value("plan").toMap();QCOMPARE(plan.value("endpoint").toString(),QString("https://api.openai.com/v1/responses"));
        const auto body=QJsonDocument::fromJson(plan.value("parts").toList().first().toMap().value("wire_body").toString().toUtf8()).object();
        QVERIFY(body.value("stream").toBool());QVERIFY(!body.value("store").toBool());QVERIFY(body.value("input").isArray());
        QVERIFY(!reader->startAiTerm("local",plan));QVERIFY(reader->aiState().value("plan").toMap().isEmpty());
        // Holding the synthetic account lock proves admission used the term preview,
        // and prevents any system vault access or external request in this check.
        const auto folder=QDir(QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation)).filePath("chatgpt-accounts");QVERIFY(QDir().mkpath(folder));
        const auto hash=QString::fromLatin1(QCryptographicHash::hash(id.toUtf8(),QCryptographicHash::Sha256).toHex());
        QLockFile lock(QDir(folder).filePath("chatgpt-"+hash+".lock"));lock.setStaleLockTime(0);QVERIFY(lock.tryLock(0));
        QVERIFY(!accounts->send(reader,plan,{}));QVERIFY(accounts->status().contains("being updated"));QVERIFY(!accounts->busy());
        // Dismiss preserves the outgoing presentation, but cannot admit another vault read.
        term->dismiss();QVERIFY(!term->state().value("plan").toMap().isEmpty());QVERIFY(!term->canStart(plan));
        QVERIFY(!accounts->send(reader,plan,{}));QVERIFY(!accounts->busy());
        accounts->setUseForWholeDocument(false);QVERIFY(!accounts->useForWholeDocument());QVERIFY(term->state().isEmpty());
        QVERIFY(!accounts->send(reader,plan,{}));QVERIFY(!reader->startChatGptRequest(id,"unused-synthetic-token",plan,{}));QVERIFY(!accounts->busy());
    }

void ReaderChecks::translationTimelineScrollsLazilyAndReplaysOnlyTheReviewedSource_data() {
        QTest::addColumn<QString>("theme");QTest::newRow("light")<<QString("light");QTest::newRow("dark")<<QString("dark");
    }

void ReaderChecks::translationTimelineScrollsLazilyAndReplaysOnlyTheReviewedSource() {
        QFETCH(QString,theme);
        QTest::failOnWarning(QRegularExpression(QStringLiteral(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign).*")));
        MockChatServer server;QVERIFY(server.listen());QTemporaryDir scratch;QVERIFY(scratch.isValid());
        const auto previous=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",previous);});qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",scratch.filePath("cache").toUtf8());
        const auto path=scratch.filePath("synthetic-lazy-translations.pdf");
        {
            QPdfWriter pdf(path);pdf.setResolution(72);pdf.setPageSize(QPageSize(QPageSize::A4));QPainter painter(&pdf);QVERIFY(painter.isActive());painter.setFont(QFont("Sans Serif",9));
            for(int page=0;page<48;++page){if(page)QVERIFY(pdf.newPage());for(int line=0;line<14;++line)painter.drawText(QPointF(30,35+line*36),QString("Synthetic timeline page %1 paragraph %2. The approved source remains local and visible.").arg(page+1).arg(line+1));}QVERIFY(painter.end());
        }
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);window->resize(1100,900);readerSurfaceForTest(window)->setProperty("appearance",theme);
        view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_COMPARE(reader->pageCount(),48);QTRY_COMPARE(reader->pendingCommands(),0);
        readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic-timeline"}});QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,"translation")));
        auto *panel=window->findChild<QObject *>("aiPanel");QVERIFY(panel);QVERIFY(panel->property("translateDocument").toBool());
        QPointer<QQuickItem> task;QTRY_VERIFY((task=visualItem(window->contentItem(),"aiTranslationTask")));QTRY_VERIFY(task->property("metadataLoaded").toBool());QTRY_COMPARE(reader->pendingCommands(),0);
        auto *timeline=visualItem(window->contentItem(),"aiTranslationTimeline"),*scope=visualItem(window->contentItem(),"aiTranslationScope"),*primary=visualItem(window->contentItem(),"prepareAiRequest");QVERIFY(timeline && scope && primary);
        QVERIFY(scope->mapRectToScene(scope->boundingRect()).top()<primary->mapRectToScene(primary->boundingRect()).top());reader->setAiInput("language","Simplified Chinese");
        auto *language=visualItem(window->contentItem(),"aiTranslationLanguage");QVERIFY(language);QCOMPARE(language->property("displayText").toString(),QString("SC"));
        window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);QTRY_VERIFY(primary->isEnabled());primary->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(primary->hasActiveFocus());QTest::keyClick(window,Qt::Key_Space);
        auto *dialog=window->findChild<QQuickWindow *>("aiTaskReviewWindow");QVERIFY(dialog);QTRY_VERIFY(dialog->property("visible").toBool());QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(server.requests.size(),0);
        const auto coveredCommand=task->property("metadataCommand").toDouble();QVERIFY(QMetaObject::invokeMethod(task,"reload"));QCOMPARE(task->property("metadataCommand").toDouble(),coveredCommand);QCOMPARE(reader->pendingCommands(),0);
        const auto original=reader->aiState().value("plan").toMap();QVERIFY(!original.isEmpty());const auto sources=original.value("sources").toList();QVERIFY2(sources.size()>30,qPrintable(QString("The synthetic fixture must exercise many source rows; got %1").arg(sources.size())));QCOMPARE(original.value("reading_scope").toMap().value("language").toString(),QString("Simplified Chinese"));
        QList<QByteArray> wires;const QRegularExpression marker(QStringLiteral("(?m)^\\[Paragraph (\\d+); Page (\\d+)\\]$"));
        for(const auto &value:original.value("parts").toList()){
            const auto part=value.toMap();wires.append(part.value("wire_body").toString().toUtf8());auto matches=marker.globalMatch(part.value("user_prompt").toString());QVERIFY(matches.hasNext());QString text;
            while(matches.hasNext()){const auto found=matches.next();text+=QString("<!--lyra:%1--> Synthetic translated paragraph %1 [p.%2] and untrusted [p.999].\n\n").arg(found.captured(1),found.captured(2));}
            server.responses.append({{MockChatServer::delta({{"content",text}}),QByteArray("data: [DONE]\n\n")},5,200});
        }
        auto *requestPicker=dialog->findChild<QObject *>("aiReviewRequestIndex");auto *showBody=dialog->findChild<QObject *>("showAiReviewBody");
        QVERIFY(requestPicker && showBody);QVERIFY(QMetaObject::invokeMethod(showBody,"clicked"));
        QCOMPARE(requestPicker->property("count").toInt(),wires.size());
        for(int index=0;index<wires.size();++index) {
            requestPicker->setProperty("currentIndex",index);
            QCOMPARE(dialog->findChild<QObject *>("aiReviewWireBody")->property("text").toString().toUtf8(),wires[index]);
        }
        QCOMPARE(server.requests.size(),0);
        reader->setAiInput("translationShowOriginal",false);QVERIFY(reader->aiState().value("input").toMap().contains("translationShowOriginal"));QCOMPARE(reader->aiState().value("plan").toMap(),original);reader->setAiInput("translationShowOriginal",true);QCOMPARE(reader->aiState().value("plan").toMap(),original);QCOMPARE(server.requests.size(),0);
        auto *send=visualItem(qobject_cast<QQuickWindow *>(dialog)->contentItem(),"sendReviewedAiTask");QVERIFY(send);auto *sendWindow=send->window();QVERIFY(sendWindow);sendWindow->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),sendWindow);QTRY_VERIFY(send->isEnabled());send->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(send->hasActiveFocus());QSignalSpy clicked(send,SIGNAL(clicked()));QTest::keyClick(sendWindow,Qt::Key_Space);QTRY_COMPARE(clicked.size(),1);
        QTRY_COMPARE_WITH_TIMEOUT(server.requests.size(),wires.size(),15000);QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("running").toBool(),15000);QTRY_COMPARE(reader->pendingCommands(),0);
        for(qsizetype i=0;i<wires.size();++i)QCOMPARE(server.requests[i].mid(server.requests[i].indexOf("\r\n\r\n")+4),wires[i]);
        QVERIFY2(reader->aiState().value("translationWarning").toString().isEmpty(),qPrintable(reader->aiState().value("translationWarning").toString()));
        QVERIFY2(reader->aiState().value("translationHistoryWarning").toString().isEmpty(),qPrintable(reader->aiState().value("translationHistoryWarning").toString()));
        const auto loaded=[&]{auto *row=visualItem(window->contentItem(),"aiSavedTranslationRow0");if(!row)return QVariantMap{};const auto value=row->property("entry");return value.metaType()==QMetaType::fromType<QJSValue>()?value.value<QJSValue>().toVariant().toMap():value.toMap();};
        const auto diagnostics=[&]{return QString("rows=%1, loaded-status=%2, loaded-warning=%3, metadata=%4, metadata-command=%5, history-error=%6, pending=%7, response-blocks=%8")
            .arg(timeline->property("count").toInt()).arg(loaded().value("status").toString(),loaded().value("warning").toString())
            .arg(task->property("metadataLoaded").toBool()).arg(task->property("metadataCommand").toDouble()).arg(task->property("failure").toString())
            .arg(reader->pendingCommands()).arg(reader->aiState().value("translationBlocks").toList().size());};
        QTRY_VERIFY2(loaded().value("blocks").toList().size()==sources.size(),qPrintable(diagnostics()));QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(timeline->property("count").toInt(),1);
        const auto after=reader->aiState().value("plan").toMap();auto *show=visualItem(window->contentItem(),"aiTranslationShowOriginal");QVERIFY(show && show->property("checked").toBool());show->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(window,Qt::Key_Space);QTRY_VERIFY(!task->property("showOriginal").toBool());QCOMPARE(reader->aiState().value("plan").toMap(),after);QCOMPARE(server.requests.size(),wires.size());
        show->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(window,Qt::Key_Space);QTRY_VERIFY(task->property("showOriginal").toBool());QCOMPARE(reader->aiState().value("plan").toMap(),after);
        auto *answer=visualItem(window->contentItem(),"aiTranslationAnswer0");QVERIFY(answer);QVERIFY(!answer->property("text").toString().contains("href=\"p.999\""));
        auto *originalText=visualItem(window->contentItem(),"aiTranslationOriginal0");QVERIFY(originalText);QVERIFY(std::abs(originalText->mapToScene(QPointF{}).x()-primary->mapToScene(QPointF{}).x())<1);
        auto *indicator=visualItem(window->contentItem(),"aiTranslationOriginalIndicator");QVERIFY(indicator);QCOMPARE(indicator->width(),qreal(14));QCOMPARE(indicator->height(),qreal(14));
        const auto evidence=qEnvironmentVariable("LYRA_READER_AI_REFERENCE_EVIDENCE");QVERIFY(settleReaderViewport(window));if(!evidence.isEmpty())QVERIFY(window->grabWindow().save(evidence+"-translation-collapsed-"+theme+".png"));
        auto *more=visualItem(window->contentItem(),"aiTranslationMore0");QVERIFY(more && more->isVisible());
        auto *inlinePreview=visualItem(window->contentItem(),"aiTranslationMore0Preview");QVERIFY(inlinePreview);QTRY_VERIFY(inlinePreview->property("inlineAction").toBool());QVERIFY(more->mapRectToItem(inlinePreview,more->boundingRect()).bottom()<=inlinePreview->height()+1);
        const auto measuredValue=inlinePreview->property("metrics");const auto lineMetrics=measuredValue.metaType()==QMetaType::fromType<QJSValue>()?measuredValue.value<QJSValue>().toVariant().toMap():measuredValue.toMap();QVERIFY(lineMetrics.contains("baseline"));
        const auto actionBaseline=more->mapToItem(inlinePreview,QPointF(0,more->baselineOffset())).y();QVERIFY2(std::abs(actionBaseline-lineMetrics.value("baseline").toDouble())<=1,qPrintable(QString("Action baseline %1, text baseline %2").arg(actionBaseline).arg(lineMetrics.value("baseline").toDouble())));
        auto *sourcePreview=visualItem(window->contentItem(),"aiTranslationOriginalMore0Preview");QVERIFY(sourcePreview);QTRY_VERIFY(sourcePreview->property("inlineAction").toBool());
        more->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(window,Qt::Key_Space);QTRY_COMPARE(timeline->property("count").toInt(),sources.size());
        const auto materialized=[&]{int count=0;auto *content=timeline->property("contentItem").value<QQuickItem *>();if(content)for(auto *item:content->childItems())if(item->objectName().startsWith("aiSavedTranslationRow"))++count;return count;};
        QTRY_VERIFY(materialized()>0);QVERIFY(materialized()<30);QVERIFY(materialized()<sources.size()/2);
        QVERIFY(QMetaObject::invokeMethod(timeline,"positionViewAtIndex",Q_ARG(int,int(sources.size()-1)),Q_ARG(int,0)));
        QQuickItem *less=nullptr;QTRY_VERIFY((less=visualItem(window->contentItem(),QString("aiTranslationMore%1").arg(sources.size()-1))) && less->isVisible());
        QTRY_VERIFY(scope->mapRectToScene(scope->boundingRect()).bottom()<task->mapRectToScene(task->boundingRect()).top());less->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(window,Qt::Key_Space);QTRY_COMPARE(timeline->property("count").toInt(),1);
        QTRY_VERIFY(window->activeFocusItem() && window->activeFocusItem()->objectName()=="aiTranslationMore0");QCOMPARE(server.requests.size(),wires.size());
        reader->setAiInput("language","German");QTRY_COMPARE(reader->pendingCommands(),0);auto *retry=visualItem(window->contentItem(),"aiTranslationRetry0");QVERIFY(retry);QTRY_VERIFY(retry->isEnabled());retry->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(window,Qt::Key_Space);QTRY_VERIFY(dialog->property("visible").toBool());QTRY_COMPARE(reader->pendingCommands(),0);
        const auto replay=reader->aiState().value("plan").toMap();QCOMPARE(replay.value("reading_scope").toMap().value("language").toString(),QString("Simplified Chinese"));QCOMPARE(replay.value("sources"),original.value("sources"));
        const auto repeated=replay.value("parts").toList();QCOMPARE(repeated.size(),wires.size());for(qsizetype i=0;i<repeated.size();++i)QCOMPARE(repeated[i].toMap().value("wire_body").toString().toUtf8(),wires[i]);QCOMPARE(server.requests.size(),wires.size());dialog->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),dialog);QTest::keyClick(dialog,Qt::Key_Escape);QTRY_VERIFY(!dialog->property("visible").toBool());
        window->resize(700,500);QVERIFY(settleReaderViewport(window));if(!evidence.isEmpty())QVERIFY(window->grabWindow().save(evidence+"-translation-narrow-"+theme+".png"));QCOMPARE(server.requests.size(),wires.size());
        QVERIFY(QMetaObject::invokeMethod(timeline,"positionViewAtEnd"));QTest::qWait(30);
        const auto rememberedOffset=timeline->property("contentY").toDouble()-timeline->property("originY").toDouble();
        qInfo()<<"scroll-memory actual translation timeline offset"<<rememberedOffset;
        QVERIFY2(rememberedOffset>0,"The narrow synthetic timeline must exercise a nonzero saved position");
        QPointer<QQuickItem> closing=task;QVERIFY(QMetaObject::invokeMethod(task,"wakeReads"));
        reader->setAiInput("view","chat");QTRY_VERIFY(closing.isNull());QTRY_COMPARE(reader->pendingCommands(),0);
        reader->setAiInput("view","translation");QTRY_VERIFY((task=visualItem(window->contentItem(),"aiTranslationTask")));QTRY_VERIFY(task->property("metadataLoaded").toBool());QTRY_COMPARE(reader->pendingCommands(),0);
        QTRY_COMPARE(loaded().value("blocks").toList().size(),sources.size());QCOMPARE(server.requests.size(),wires.size());
        timeline=visualItem(window->contentItem(),"aiTranslationTimeline");QVERIFY(timeline);
        QTRY_VERIFY(qAbs(timeline->property("contentY").toDouble()-timeline->property("originY").toDouble()-rememberedOffset)<1);
    }

void ReaderChecks::translationLanguagePickerPreservesReviewedValues_data() {
        QTest::addColumn<QString>("theme");QTest::newRow("light")<<QString("light");QTest::newRow("dark")<<QString("dark");
    }

void ReaderChecks::translationLanguagePickerPreservesReviewedValues() {
        QFETCH(QString,theme);
        QTest::failOnWarning(QRegularExpression(QStringLiteral(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign).*")));
        MockChatServer server;QVERIFY(server.listen());NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);window->resize(1050,820);readerSurfaceForTest(window)->setProperty("appearance",theme);
        view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));auto *reader=view.workspace.activeReader();QTRY_COMPARE(reader->pageCount(),1);QTRY_COMPARE(reader->pendingCommands(),0);
        reader->requestText(0);QTRY_VERIFY(reader->textPages().contains("0"));QTRY_COMPARE(reader->pendingCommands(),0);
        readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic-language"}});readerSurfaceForTest(window)->setProperty("selection",QVariantMap{{"page",0},{"start",0},{"end",20}});
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,"translation")));
        QQuickItem *picker=nullptr;QTRY_VERIFY((picker=visualItem(window->contentItem(),"aiTranslationLanguage")) && picker->isVisible());
        QCOMPARE(picker->width(),qreal(80));QCOMPARE(picker->height(),qreal(28));
        const QList<QPair<QString,QString>> labels{{"English","EN"},{"Simplified Chinese","SC"},{"Traditional Chinese","TC"},{"Japanese","JP"},{"Korean","KR"},{"French","FR"},{"Spanish","ES"},{"German","DE"},{"en-US","EN"},{"zh-Hant","TC"},{"zh-HK","TC"},{"zh-CN","SC"},{"Synthetic retained language","…"},{"","…"}};
        for(const auto &choice:labels){reader->setAiInput("language",choice.first);QTRY_COMPARE(picker->property("displayText").toString(),choice.second);QCOMPARE(reader->aiState().value("input").toMap().value("language").toString(),choice.first);}
        reader->setAiInput("language","zh-Hant");auto *panel=window->findChild<QObject *>("aiPanel");QVERIFY(panel);QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_COMPARE(reader->pendingCommands(),0);
        const auto plan=reader->aiState().value("plan").toMap();QVERIFY(!plan.isEmpty());QCOMPARE(plan.value("reading_scope").toMap().value("language").toString(),QString("zh-Hant"));
        const auto wire=plan.value("parts").toList().first().toMap().value("wire_body").toString();QVERIFY(wire.contains("zh-Hant"));
        for(const auto &choice:labels){QVariant code;QVERIFY(QMetaObject::invokeMethod(picker,"codeFor",Q_RETURN_ARG(QVariant,code),Q_ARG(QVariant,choice.first)));QCOMPARE(code.toString(),choice.second);}
        QCOMPARE(reader->aiState().value("plan").toMap(),plan);QCOMPARE(server.requests.size(),0);
        const auto openPicker=[&] {
            window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);picker->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(picker->hasActiveFocus());QTest::keyClick(window,Qt::Key_Space);QTRY_VERIFY(picker->property("popupVisible").toBool());QVERIFY(!readerSurfaceForTest(window)->property("documentKeysEnabled").toBool());
        };
        const auto choose=[&](int index) {
            auto *popup=picker->property("popup").value<QObject *>();QVERIFY(popup);QTRY_VERIFY(popup->property("opened").toBool());
            auto *list=popup->property("contentItem").value<QObject *>();QVERIFY(list);QVERIFY(QMetaObject::invokeMethod(list,"positionViewAtIndex",Q_ARG(int,index),Q_ARG(int,0)));
            QQuickItem *choice=nullptr;QTRY_VERIFY((choice=visualItem(window->contentItem(),QString("aiTranslationLanguageChoice%1").arg(index))));
            auto *target=choice->window();QVERIFY(target);target->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),target);choice->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(choice->hasActiveFocus());QTest::keyClick(target,Qt::Key_Space);
        };
        openPicker();choose(6);QTRY_COMPARE(reader->aiState().value("input").toMap().value("language").toString(),QString("French"));QTRY_VERIFY(!picker->property("popupVisible").toBool());QCOMPARE(picker->property("displayText").toString(),QString("FR"));QVERIFY(reader->aiState().value("plan").toMap().isEmpty());
        openPicker();choose(picker->property("count").toInt()-1);
        QPointer<QObject> custom=window->findChild<QObject *>("aiCustomTranslationLanguage");QPointer<QQuickItem> text=visualItem(window->contentItem(),"aiCustomTranslationLanguageText");QVERIFY(custom && text);QTRY_VERIFY(custom->property("opened").toBool());
        text->setProperty("text","Cancelled local language");QTest::keyClick(text->window(),Qt::Key_Escape);QTRY_VERIFY(!custom->property("visible").toBool());QCOMPARE(reader->aiState().value("input").toMap().value("language").toString(),QString("French"));
        QVERIFY(QMetaObject::invokeMethod(picker,"editCustom"));QTRY_VERIFY(custom->property("opened").toBool());text->setProperty("text","Synthetic preserved language");text->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(text->hasActiveFocus());QTest::keyClick(text->window(),Qt::Key_Return);
        QTRY_VERIFY(!custom->property("visible").toBool());QCOMPARE(reader->aiState().value("input").toMap().value("language").toString(),QString("Synthetic preserved language"));QCOMPARE(picker->property("displayText").toString(),QString("…"));
        QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_COMPARE(reader->pendingCommands(),0);const auto customPlan=reader->aiState().value("plan").toMap();QVERIFY(!customPlan.isEmpty());QCOMPARE(customPlan.value("reading_scope").toMap().value("language").toString(),QString("Synthetic preserved language"));QCOMPARE(server.requests.size(),0);
        const auto evidence=qEnvironmentVariable("LYRA_READER_AI_REFERENCE_EVIDENCE");QVERIFY(settleReaderViewport(window));if(!evidence.isEmpty())QVERIFY(window->grabWindow().save(evidence+"-language-"+theme+".png"));
        QVERIFY(QMetaObject::invokeMethod(picker,"editCustom"));QTRY_VERIFY(custom->property("opened").toBool());text->setProperty("text","Obsolete draft");reader->openFile(QUrl::fromLocalFile(root+"/tests/fixtures/multipage.pdf"));QTRY_COMPARE(reader->pageCount(),3);QTRY_VERIFY(!custom || !custom->property("visible").toBool());QCOMPARE(server.requests.size(),0);
    }

void ReaderChecks::summaryTaskMatchesReferenceOrderAndScopeCaches_data() {
        QTest::addColumn<QString>("theme");QTest::newRow("light")<<QString("light");QTest::newRow("dark")<<QString("dark");
    }

void ReaderChecks::summaryTaskMatchesReferenceOrderAndScopeCaches() {
        QFETCH(QString,theme);
        QTest::failOnWarning(QRegularExpression(QStringLiteral(".*(TypeError:|Binding loop|ReferenceError:).*")));
        MockChatServer server;QVERIFY(server.listen());
        const QString whole="## Overview\n\nWHOLE_SYNTHETIC finding [p.1].\n\n## Key ideas\n\nA source-preserving finding.";
        const QString selected="## Overview\n\nSELECTION_SYNTHETIC finding [p.1].";
        for(const auto &answer:{whole,selected})server.responses.append({{MockChatServer::delta({{"content",answer}}),MockChatServer::usage(),QByteArray("data: [DONE]\n\n")},10,200});
        QTemporaryDir scratch;const auto path=scratch.filePath("synthetic-summary-task.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        RecordingClipboardWorkspace workspace;QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);const auto close=qScopeGuard([&]{window->close();});window->resize(1050,900);readerSurfaceForTest(window)->setProperty("appearance",theme);
        workspace.openFile(QUrl::fromLocalFile(path));auto *reader=workspace.activeReader();QTRY_COMPARE(reader->pageCount(),1);QTRY_COMPARE(reader->pendingCommands(),0);
        readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic-task"}});QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,"summary")));
        auto *panel=window->findChild<QObject *>("aiPanel");auto *dialog=window->findChild<QQuickWindow *>("aiTaskReviewWindow");QVERIFY(panel && dialog);
        QPointer<QQuickItem> task;QQuickItem *scope=nullptr,*detail=nullptr,*allPages=nullptr;
        QTRY_VERIFY((task=visualItem(window->contentItem(),"aiSummaryTaskScroll")));
        const auto shown=[&]{if(!task)return QVariantMap{};const auto value=task->property("result");return value.metaType()==QMetaType::fromType<QJSValue>()?value.value<QJSValue>().toVariant().toMap():value.toMap();};
        QTRY_VERIFY((scope=visualItem(task,"aiSummaryScope")));QTRY_VERIFY((detail=visualItem(task,"aiSelectedSummaryDetail")));QTRY_VERIFY((allPages=visualItem(task,"aiSummaryAllPages")));
        QVERIFY(scope->mapRectToScene(scope->boundingRect()).top()<allPages->mapRectToScene(allPages->boundingRect()).top());
        QVERIFY(allPages->mapRectToScene(allPages->boundingRect()).top()<detail->mapRectToScene(detail->boundingRect()).top());QCOMPARE(detail->width(),qreal(98));
        const int savedDetail=detail->property("currentIndex").toInt();
        QVERIFY(savedDetail>=0);
        window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);
        detail->forceActiveFocus(Qt::TabFocusReason);
        QTest::keyClick(window,Qt::Key_Space);
        QTRY_VERIFY(task->property("popupVisible").toBool());
        QQuickItem *choice=nullptr;
        QTRY_VERIFY((choice=visualItem(window->contentItem(),QString("aiSelectedSummaryDetailChoice%1").arg(savedDetail))));
        QTRY_VERIFY(choice->property("checked").toBool());
        QTest::keyClick(window,savedDetail ? Qt::Key_Up : Qt::Key_Down);
        QTRY_VERIFY(detail->property("highlightedIndex").toInt()!=savedDetail);
        QVERIFY(choice->property("checked").toBool());
        QTest::keyClick(window,Qt::Key_Escape);
        QTRY_VERIFY(!task->property("popupVisible").toBool());
        QCOMPARE(detail->property("currentIndex").toInt(),savedDetail);
        QCOMPARE(server.requests.size(),0);
        const auto sendReviewed=[&](int count) {
            QQuickItem *primary=nullptr;QTRY_VERIFY((primary=visualItem(window->contentItem(),"prepareAiRequest")) && primary->property("enabled").toBool());
            window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);primary->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(primary->hasActiveFocus());QTest::keyClick(window,Qt::Key_Space);
            QTRY_VERIFY(dialog->property("visible").toBool());QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(server.requests.size(),count-1);
            QVERIFY(QMetaObject::invokeMethod(task,"refreshMetadata"));QCOMPARE(reader->pendingCommands(),0);
            auto *show=dialog->findChild<QObject *>("showAiReviewBody");QVERIFY(show);QVERIFY(QMetaObject::invokeMethod(show,"clicked"));
            const auto wire=dialog->findChild<QObject *>("aiReviewWireBody")->property("text").toString().toUtf8();QVERIFY(!wire.isEmpty());
            auto *send=visualItem(qobject_cast<QQuickWindow *>(dialog)->contentItem(),"sendReviewedAiTask");QVERIFY(send && send->isVisible() && send->property("enabled").toBool());
            QSignalSpy sentClick(send,SIGNAL(clicked()));QVERIFY(sentClick.isValid());
            auto *sendWindow=send->window();QVERIFY(sendWindow);sendWindow->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),sendWindow);
            send->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(send->hasActiveFocus());QTest::keyClick(sendWindow,Qt::Key_Space);
            QTRY_COMPARE(sentClick.size(),1);
            const auto admission=QString("pending=%1, status=%2, operation=%3").arg(reader->pendingCommands()).arg(reader->aiState().value("status").toString(),readerSurfaceForTest(window)->property("operationStatus").toString());
            QTRY_VERIFY2(reader->aiState().value("planSent").toBool(),qPrintable(admission));QTRY_COMPARE(server.requests.size(),count);
            QTRY_VERIFY(!reader->aiState().value("running").toBool());QTRY_COMPARE(reader->pendingCommands(),0);
            QCOMPARE(server.requests.last().mid(server.requests.last().indexOf("\r\n\r\n")+4),wire);
        };
        sendReviewed(1);QCOMPARE(reader->aiState().value("output").toString(),whole);
        QTRY_COMPARE(shown().value("output").toString(),whole);
        QQuickItem *copy=nullptr;QTRY_VERIFY((copy=visualItem(task,"aiAnswerTextCopy")) && copy->isVisible());QVERIFY(QMetaObject::invokeMethod(copy,"clicked"));QCOMPARE(workspace.copied,whole);
        const auto evidence=qEnvironmentVariable("LYRA_READER_AI_REFERENCE_EVIDENCE");QVERIFY(settleReaderViewport(window));QVERIFY(settleRasterWork(reader));
        if(!evidence.isEmpty())QVERIFY(window->grabWindow().save(evidence+"-task-whole-"+theme+".png"));
        reader->requestText(0);QTRY_VERIFY(reader->textPages().contains("0"));QTRY_COMPARE(reader->pendingCommands(),0);
        readerSurfaceForTest(window)->setProperty("selection",QVariantMap{{"page",0},{"start",0},{"end",20}});
        auto *selection=visualItem(window->contentItem(),"aiSummaryScopeSegment1");QVERIFY(selection);selection->forceActiveFocus();QTest::keyClick(window,Qt::Key_Space);
        QTRY_VERIFY(panel->property("selectedSummary").toBool());
        QVERIFY2(task,"Changing the source must retain the task and focused segmented controls");
        QCOMPARE(visualItem(window->contentItem(),"aiSummaryTaskScroll"),task.data());QTRY_COMPARE(reader->pendingCommands(),0);
        QTRY_VERIFY(shown().value("output").toString().isEmpty());QCOMPARE(server.requests.size(),1);
        auto *excerpt=visualItem(task,"aiLiveSelection");QVERIFY(excerpt);QTRY_VERIFY(excerpt->isVisible());QVERIFY(excerpt->mapRectToScene(excerpt->boundingRect()).top()<detail->mapRectToScene(detail->boundingRect()).top());
        sendReviewed(2);QCOMPARE(reader->aiState().value("output").toString(),selected);QTRY_COMPARE(shown().value("output").toString(),selected);
        readerSurfaceForTest(window)->setProperty("selection",QVariantMap{{"page",0},{"start",30},{"end",50}});QTRY_VERIFY(shown().value("output").toString().isEmpty());QCOMPARE(server.requests.size(),2);
        readerSurfaceForTest(window)->setProperty("selection",QVariantMap{{"page",0},{"start",0},{"end",20}});QTRY_COMPARE(shown().value("output").toString(),selected);QCOMPARE(server.requests.size(),2);
        auto *wholeScope=visualItem(window->contentItem(),"aiSummaryScopeSegment0");QVERIFY(wholeScope);wholeScope->forceActiveFocus();QTest::keyClick(window,Qt::Key_Space);
        QTRY_VERIFY(panel->property("wholeSummary").toBool());QTRY_COMPARE(shown().value("output").toString(),whole);QCOMPARE(server.requests.size(),2);
        auto *more=visualItem(window->contentItem(),"aiTaskMore");QVERIFY(more && more->isVisible());
        QVERIFY(QMetaObject::invokeMethod(more,"clicked"));QTRY_VERIFY(task->property("popupVisible").toBool());
        QVERIFY(!readerSurfaceForTest(window)->property("documentKeysEnabled").toBool());QTest::keyClick(window,Qt::Key_Escape);
        QTRY_VERIFY(!task->property("popupVisible").toBool());QCOMPARE(server.requests.size(),2);
        window->resize(700,600);QVERIFY(settleReaderViewport(window));auto *flick=task->property("contentItem").value<QQuickItem *>();QVERIFY(flick);QTRY_VERIFY(flick->property("contentHeight").toDouble()>flick->height());
        flick->setProperty("contentY",flick->property("contentHeight").toDouble()-flick->height());QTRY_VERIFY(flick->property("atYEnd").toBool());
        if(!evidence.isEmpty())QVERIFY(window->grabWindow().save(evidence+"-task-narrow-"+theme+".png"));
        QCOMPARE(server.requests.size(),2);
        const auto beforeReopen=reader->documentGeneration();reader->openFile(QUrl::fromLocalFile(path));
        QTRY_VERIFY(reader->documentGeneration()!=beforeReopen);QTRY_COMPARE(reader->pageCount(),1);QTRY_COMPARE(reader->pendingCommands(),0);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,"summary")));
        QTRY_VERIFY((task=visualItem(window->contentItem(),"aiSummaryTaskScroll")));
        QTRY_COMPARE(shown().value("output").toString(),whole);QCOMPARE(server.requests.size(),2);
        QQuickItem *restoredCopy=nullptr;QTRY_VERIFY((restoredCopy=visualItem(task,"aiAnswerTextCopy")) && restoredCopy->isVisible());
        QVERIFY(QMetaObject::invokeMethod(restoredCopy,"clicked"));QCOMPARE(workspace.copied,whole);
    }

void ReaderChecks::summarySectionsFollowMacHeadingAndLiteralBoundaries_data() {
        QTest::addColumn<QString>("theme");QTest::newRow("light")<<QString("light");QTest::newRow("dark")<<QString("dark");
    }

void ReaderChecks::summarySectionsFollowMacHeadingAndLiteralBoundaries() {
        QFETCH(QString,theme);
        const auto plainMap=[](const QVariant &value){return value.metaType()==QMetaType::fromType<QJSValue>()?value.value<QJSValue>().toVariant().toMap():value.toMap();};
        QTest::failOnWarning(QRegularExpression(QStringLiteral(".*(TypeError:|Binding loop|ReferenceError:).*")));
        MockChatServer server;QVERIFY(server.listen());
        const QString markdown="## Overview\n\n**Synthetic overview** [p.1] untrusted [p.99].\n\n## Key ideas\n\n~~~md\n## Literal heading\n[p.99] <img src=\"https://not-requested.invalid/image\">\n~~~\n\n## By section\n\nA collapsed synthetic section [p.1].\n\n## Math\n\n$$\n## Not a section\n$$\n";
        server.responses.append({{MockChatServer::delta({{"content",markdown}}),QByteArray("data: [DONE]\n\n")},10,200});
        QTemporaryDir scratch;const auto path=scratch.filePath("synthetic-summary-sections.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        RecordingClipboardWorkspace workspace;QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());engine.load(QUrl("qrc:/qml/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);const auto close=qScopeGuard([&]{window->close();});window->resize(1000,800);readerSurfaceForTest(window)->setProperty("appearance",theme);
        workspace.openFile(QUrl::fromLocalFile(path));auto *reader=workspace.activeReader();QTRY_COMPARE(reader->pageCount(),1);QTRY_COMPARE(reader->pendingCommands(),0);
        readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic-sections"}});QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,"summary")));
        reader->setAiInput("action",5);readerSurfaceForTest(window)->setProperty("selection",QVariantMap{{"page",0},{"start",0},{"end",20}});
        auto *panel=window->findChild<QObject *>("aiPanel");QVERIFY(panel);QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_COMPARE(reader->pendingCommands(),0);
        const auto plan=reader->aiState().value("plan").toMap();QVERIFY(!plan.isEmpty());const auto wire=plan.value("parts").toList().first().toMap().value("wire_body").toString().toUtf8();
        QVERIFY(reader->startAi("local",plan));QTRY_VERIFY(!reader->aiState().value("running").toBool());QTRY_COMPARE(reader->pendingCommands(),0);
        QQuickItem *taskRoot=nullptr;QTRY_VERIFY((taskRoot=visualItem(window->contentItem(),"aiSummaryTaskScroll")) && taskRoot->isVisible());
        QQuickItem *sections=nullptr;QTRY_VERIFY((sections=visualItem(taskRoot,"aiSummarySections")));
        const auto groups=plainMap(sections->property("parsed")).value("groups").toList();QVERIFY(groups.size()>=4);
        int bySection=-1,overview=-1,keyIdeas=-1,math=-1;
        for(int i=0;i<groups.size();++i){const auto title=groups[i].toMap().value("title").toString();if(title=="Overview")overview=i;else if(title=="Key ideas")keyIdeas=i;else if(title=="By section")bySection=i;else if(title=="Math")math=i;QVERIFY(title!="Literal heading" && title!="Not a section");}
        QVERIFY(overview>=0 && keyIdeas>=0 && bySection>=0 && math>=0);
        const auto heading=[&](int index){return visualItem(taskRoot,QString("aiSummaryHeading%1").arg(index));};
        QVERIFY(heading(overview) && heading(keyIdeas) && heading(bySection));
        QVERIFY(heading(overview)->parentItem()->property("open").toBool());QVERIFY(heading(keyIdeas)->parentItem()->property("open").toBool());QVERIFY(!heading(bySection)->parentItem()->property("open").toBool());
        auto *literal=visualItem(taskRoot,QString("aiSummaryCode%1_0").arg(keyIdeas));QVERIFY(literal);
        QVERIFY(literal->property("text").toString().contains("## Literal heading"));QCOMPARE(literal->property("textFormat").toInt(),0);
        const auto edge=qobject_cast<QQuickItem *>(panel)->mapRectToScene(qobject_cast<QQuickItem *>(panel)->boundingRect()).right();
        QTRY_VERIFY(sections->mapRectToScene(sections->boundingRect()).right()<=edge+.5);
        auto *copy=visualItem(taskRoot,"aiAnswerTextCopy");QVERIFY(copy);QVERIFY(QMetaObject::invokeMethod(copy,"clicked"));
        QCOMPARE(workspace.copied,reader->aiState().value("output").toString());QVERIFY(workspace.copied.contains(markdown));
        QVERIFY(settleReaderViewport(window));QVERIFY(settleRasterWork(reader));
        const auto evidence=qEnvironmentVariable("LYRA_READER_AI_REFERENCE_EVIDENCE");if(!evidence.isEmpty())QVERIFY(window->grabWindow().save(evidence+"-summary-folded-"+theme+".png"));
        window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);heading(bySection)->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(window,Qt::Key_Space);
        QTRY_VERIFY(heading(bySection)->parentItem()->property("open").toBool());
        QQuickItem *body=nullptr;QTRY_VERIFY((body=visualItem(taskRoot,QString("aiAnswerTextSection%1_0").arg(bySection))));
        QVERIFY(body->property("text").toString().contains("href=\"p.1\""));QVERIFY(!body->property("text").toString().contains("href=\"p.99\""));
        QVERIFY(QMetaObject::invokeMethod(body,"linkActivated",Q_ARG(QString,QString("p.1"))));QTRY_COMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),0);
        QVERIFY(!readerSurfaceForTest(window)->property("operationStatus").toString().contains("citation"));
        heading(bySection)->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(window,Qt::Key_Space);QTRY_VERIFY(!heading(bySection)->parentItem()->property("open").toBool());
        QCOMPARE(server.requests.size(),1);QCOMPARE(server.requests.first().mid(server.requests.first().indexOf("\r\n\r\n")+4),wire);
        QCOMPARE(reader->aiState().value("output").toString().contains(markdown),true);
        QCOMPARE(panel->property("result").toMap().value("output").toString(),reader->aiState().value("output").toString());
        QQmlComponent grammar(&engine);grammar.setData("import QtQuick\nimport \"qrc:/qml/SummaryPresentation.js\" as P\nQtObject { property var groups: P.sections(\"## Real\\n```md\\n## Not a heading\") }",QUrl("qrc:/summary-grammar-check.qml"));QScopedPointer<QObject> model(grammar.create());QVERIFY2(model,qPrintable(grammar.errorString()));
        const auto incomplete=plainMap(model->property("groups")).value("groups").toList();QCOMPARE(incomplete.size(),1);QCOMPARE(incomplete.first().toMap().value("blocks").toList().first().toMap().value("kind").toString(),QString("code"));
        QQmlComponent bounded(&engine);
        bounded.setData(R"QML(import QtQuick
import "qrc:/qml/SummaryPresentation.js" as P
QtObject { property var value: P.sections(Array(300).fill("## Heading\ntext").join("\n")) }
)QML",QUrl("qrc:/summary-bounded-check.qml"));
        QScopedPointer<QObject> limited(bounded.create());QVERIFY2(limited,qPrintable(bounded.errorString()));
        const auto overflow=plainMap(limited->property("value"));QVERIFY(overflow.value("limited").toBool());const auto retained=overflow.value("groups").toList();QVERIFY(retained.size()<=256);QVERIFY(retained.last().toMap().value("blocks").toList().last().toMap().value("text").toString().endsWith("text"));
    }
