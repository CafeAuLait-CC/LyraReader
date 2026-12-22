#include "ReaderChecks.h"
#include "ReaderChecksSupport.h"
#include <QMimeData>

void ReaderChecks::documentChatReferenceControlsReviewBeforeSending_data() {
        QTest::addColumn<QString>("theme");
        QTest::newRow("light")<<QString("light");QTest::newRow("dark")<<QString("dark");
    }

void ReaderChecks::documentChatReferenceControlsReviewBeforeSending() {
        QFETCH(QString,theme);
        QTest::failOnWarning(QRegularExpression(QStringLiteral(".*(TypeError:|Binding loop|ReferenceError:).*")));
        MockChatServer server;QVERIFY(server.listen());
        QTemporaryDir scratch;const auto path=scratch.filePath("synthetic-chat-layout.pdf");
        QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",path));
        RecordingClipboardWorkspace workspace;QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);
        engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());engine.load(QUrl("qrc:/qml/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
        const auto close=qScopeGuard([&]{window->close();});window->resize(900,700);readerSurfaceForTest(window)->setProperty("appearance",theme);
        workspace.openFile(QUrl::fromLocalFile(path));auto *reader=workspace.activeReader();
        QTRY_COMPARE(reader->pageCount(),3);QTRY_COMPARE(reader->pendingCommands(),0);
        readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic-chat-layout"}});
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,"chat")));
        auto *panel=window->findChild<QObject *>("aiPanel");auto *dialog=window->findChild<QQuickWindow *>("aiTaskReviewWindow");QVERIFY(panel && dialog);
        auto *composer=visualItem(window->contentItem(),"aiComposerScroll"),*question=visualItem(window->contentItem(),"aiQuestion"),*prepare=visualItem(window->contentItem(),"prepareAiRequest");QVERIFY(composer && question && prepare);
        auto *banner=visualItem(window->contentItem(),"aiChatDocumentBanner");QVERIFY(banner);
        QTRY_COMPARE(composer->height(),qreal(96));QCOMPARE(banner->property("text").toString(),QString("Current document · 3 pages"));
        window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);question->forceActiveFocus(Qt::TabFocusReason);
        QInputMethodEvent committed;committed.setCommitString("Which page contains body text and caching?");QCoreApplication::sendEvent(question,&committed);
        QTest::keyClick(window,Qt::Key_Return,Qt::ShiftModifier);
        QTRY_VERIFY(question->property("text").toString().contains('\n'));QVERIFY(reader->aiState().value("plan").toMap().isEmpty());QCOMPARE(server.requests.size(),0);
        QInputMethodEvent composing(QString::fromUtf8("中"),{});QCoreApplication::sendEvent(question,&composing);
        QVERIFY(question->property("inputMethodComposing").toBool());
        QTest::keyClick(window,Qt::Key_Return);QVERIFY(reader->aiState().value("plan").toMap().isEmpty());QCOMPARE(server.requests.size(),0);
        QInputMethodEvent ended;QCoreApplication::sendEvent(question,&ended);
        QTRY_VERIFY(!question->property("inputMethodComposing").toBool());
        QTest::keyClick(window,Qt::Key_Return);
        QTRY_VERIFY(dialog->property("visible").toBool());QTRY_COMPARE(reader->pendingCommands(),0);
        const auto plan=reader->aiState().value("plan").toMap();QVERIFY(!plan.isEmpty());
        const auto body=plan.value("parts").toList().first().toMap().value("wire_body").toString().toUtf8();QVERIFY(!body.isEmpty());
        auto *show=dialog->findChild<QObject *>("showAiReviewBody");QVERIFY(show);QVERIFY(QMetaObject::invokeMethod(show,"clicked"));
        QCOMPARE(dialog->findChild<QObject *>("aiReviewWireBody")->property("text").toString().toUtf8(),body);QCOMPARE(server.requests.size(),0);
        const auto evidence=qEnvironmentVariable("LYRA_READER_AI_REFERENCE_EVIDENCE");
        if(!evidence.isEmpty())QVERIFY(window->grabWindow().save(evidence+"-chat-review-"+theme+".png"));
        const QString answer="**Synthetic answer** [p.1] invented [p.99]. <script>untrusted</script>\n\n"+QString("A saved paragraph remains selectable.\n\n").repeated(18);
        server.responses.append({{MockChatServer::delta({{"reasoning_content","Separate synthetic reasoning"}}),MockChatServer::delta({{"content",answer}}),MockChatServer::usage(2),QByteArray("data: [DONE]\n\n")},20,200});
        auto *send=visualItem(qobject_cast<QQuickWindow *>(dialog)->contentItem(),"sendReviewedAiTask");QVERIFY(send && send->isVisible());auto *host=send->window();host->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),host);send->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(send->hasActiveFocus());QTRY_VERIFY(send->isEnabled());
        QSignalSpy sent(send,SIGNAL(clicked()));QVERIFY(sent.isValid());QTest::keyClick(host,Qt::Key_Space);QTRY_COMPARE(sent.size(),1);
        QTRY_VERIFY2(server.requests.size()==1,qPrintable(QString("pending=%1 status=%2 operation=%3 planSent=%4").arg(reader->pendingCommands()).arg(reader->aiState().value("status").toString(),readerSurfaceForTest(window)->property("operationStatus").toString()).arg(reader->aiState().value("planSent").toBool())));QTRY_VERIFY(!dialog->property("visible").toBool());
        QTRY_VERIFY(!reader->aiState().value("running").toBool());QTRY_COMPARE(reader->pendingCommands(),0);
        QCOMPARE(server.requests.first().mid(server.requests.first().indexOf("\r\n\r\n")+4),body);
        QQuickItem *response=nullptr,*bubbleText=nullptr;QTRY_VERIFY((response=visualItem(window->contentItem(),"aiHistoryAnswer0")));
        QTRY_VERIFY((bubbleText=visualItem(window->contentItem(),"aiChatQuestion0")));
        auto *bubble=bubbleText->parentItem();QVERIFY(bubble);
        auto *history=visualItem(window->contentItem(),"aiConversationHistory");QVERIFY(history);
        QTRY_VERIFY(bubble->width()>50 && bubble->width()<=history->property("availableWidth").toDouble()+.5);
        QVERIFY(bubbleText->property("readOnly").toBool());QVERIFY(bubbleText->property("selectByMouse").toBool());
        const auto markup=response->property("text").toString();QVERIFY(markup.contains("href=\"p.1\""));QVERIFY(!markup.contains("href=\"p.99\""));QVERIFY(!markup.contains("<script>"));QVERIFY(markup.contains("&lt;script&gt;"));
        auto *sources=visualItem(window->contentItem(),"aiHistoryAnswer0Sources");QVERIFY(sources);
        QVERIFY(sources->mapRectToScene(sources->boundingRect()).top()>=response->mapRectToScene(response->boundingRect()).bottom()-.5);
        auto *copy=visualItem(window->contentItem(),"copyAiChatAnswer0");QVERIFY(copy);QVERIFY(QMetaObject::invokeMethod(copy,"clicked"));QCOMPARE(workspace.copied,reader->aiState().value("chatTurns").toList().first().toMap().value("answer").toString());QVERIFY(workspace.copied.contains(answer));QCOMPARE(workspace.copies,1);
        auto *keep=visualItem(window->contentItem(),"keepAiChatNote0");QVERIFY(keep);QVERIFY(QMetaObject::invokeMethod(keep,"clicked"));QTRY_COMPARE(reader->pendingCommands(),0);
        QTRY_VERIFY(!panel->property("lastKeptNoteId").toString().isEmpty());QVERIFY(!window->findChild<QObject *>("aiReadingNotes")->property("visible").toBool());
        QTRY_COMPARE(composer->height(),qreal(96));QCOMPARE(server.requests.size(),1);
        if(!evidence.isEmpty())QVERIFY(window->grabWindow().save(evidence+"-chat-answer-"+theme+".png"));
        auto *flick=history->property("contentItem").value<QQuickItem *>();QVERIFY(flick);
        history->setProperty("followTail",false);flick->setProperty("contentY",0);
        QTRY_VERIFY(bubble->mapRectToScene(bubble->boundingRect()).top()>=history->mapRectToScene(history->boundingRect()).top()-.5);
        if(!evidence.isEmpty()){QTest::qWait(60);QVERIFY(window->grabWindow().save(evidence+"-chat-bubble-"+theme+".png"));}
        history->setProperty("followTail",true);QVERIFY(QMetaObject::invokeMethod(history,"followAnswer"));
        window->resize(700,600);QTRY_COMPARE(composer->height(),qreal(96));QTRY_VERIFY(flick->property("atYEnd").toBool());
        QTRY_VERIFY(prepare->mapRectToScene(prepare->boundingRect()).bottom()<=window->height());
        if(!evidence.isEmpty())QVERIFY(window->grabWindow().save(evidence+"-chat-narrow-"+theme+".png"));
        reader->setAiInput("question","A new unsent draft");question->forceActiveFocus();QTest::keyClick(window,Qt::Key_Return);
        QTRY_VERIFY(dialog->property("visible").toBool());QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,"summary")));
        QTRY_VERIFY(!dialog->property("visible").toBool());QCOMPARE(server.requests.size(),1);
    }

void ReaderChecks::documentChatReopensSeparateLocalConversations() {
        QTest::failOnWarning(QRegularExpression(QStringLiteral(".*(TypeError:|Binding loop|ReferenceError:).*")));
        MockChatServer server;QVERIFY(server.listen());
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("synthetic-saved-chat.pdf");
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        const auto previous=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");
        const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",previous);});
        const auto cache=scratch.filePath("cache");
        qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",cache.toUtf8());
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);
        view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_COMPARE(reader->pageCount(),1);QTRY_COMPARE(reader->pendingCommands(),0);
        readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic"}});
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,"chat")));
        auto *panel=window->findChild<QObject *>("aiPanel");QVERIFY(panel);
        const auto plan=[&]{return reader->aiState().value("plan").toMap();};
        const auto payload=[&]{return plan().value("parts").toList().first().toMap().value("wire_body").toString().toUtf8();};
        const auto review=[&](const QString &question) {
            reader->setAiInput("question",question);
            QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));
            QTRY_VERIFY(!plan().isEmpty());QTRY_COMPARE(reader->pendingCommands(),0);
        };
        const auto reply=[&](const QString &answer,int total) {
            const auto expected=payload();QVERIFY(!expected.isEmpty());
            server.responses.append({{MockChatServer::delta({{"content",answer}}),QByteArray("data: [DONE]\n\n")},5,200});
            QVERIFY(reader->startAi("local",plan()));
            QTRY_VERIFY(!reader->aiState().value("running").toBool());QTRY_COMPARE(reader->pendingCommands(),0);
            QCOMPARE(server.requests.size(),total);
            const auto wire=server.requests.last();QCOMPARE(wire.mid(wire.indexOf("\r\n\r\n")+4),expected);
            QVERIFY(reader->aiState().value("chatHistoryWarning").toString().isEmpty());
            QVERIFY(reader->aiState().value("chatModified").toLongLong()>0);
            QCOMPARE(reader->aiState().value("output").toString(),answer);
            QCOMPARE(reader->aiState().value("chatTurns").toList().last().toMap().value("answer").toString(),answer);
        };
        review("Where is the body text? CHAT_ALPHA");reply("First synthetic ALPHA answer [p.1]",1);
        const auto first=reader->aiState().value("chatSession").toString();QVERIFY(!first.isEmpty());
        const auto firstTurn=reader->aiState().value("chatTurns").toList().first().toMap().value("note_source").toString();QVERIFY(!firstTurn.isEmpty());
        auto *newChat=window->findChild<QObject *>("clearAiConversation");QVERIFY(newChat);
        QVERIFY(QMetaObject::invokeMethod(newChat,"clicked"));
        // The consumed composer draft is saved before the conversation is replaced.
        QTRY_VERIFY(reader->aiState().value("chatSession").toString().isEmpty());QTRY_COMPARE(reader->pendingCommands(),0);
        QVERIFY(reader->aiState().value("input").toMap().value("chatQuestion").toString().isEmpty());
        review("Where is the body text? CHAT_BETA");reply("Second synthetic BETA answer [p.1]",2);
        QVERIFY(reader->aiState().value("chatSession").toString()!=first);

        const auto reopen=[&] {
            const auto generation=reader->documentGeneration();reader->openFile(QUrl::fromLocalFile(path));
            QTRY_VERIFY(reader->documentGeneration()!=generation);QTRY_COMPARE(reader->pageCount(),1);
            QTRY_COMPARE(reader->pendingCommands(),0);
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,"chat")));
        };
        auto *history=window->findChild<QObject *>("aiChatHistory");QVERIFY(history);
        auto *historyButton=window->findChild<QObject *>("openAiChatHistory");QVERIFY(historyButton);
        const auto choose=[&](const QString &id) {
            QVERIFY(QMetaObject::invokeMethod(historyButton,"clicked"));
            QTRY_COMPARE(history->property("sessions").toList().size(),2);
            QTRY_COMPARE(reader->pendingCommands(),0);
            const auto sessions=history->property("sessions").toList();
            int index=0;for(;index<sessions.size();++index)if(sessions[index].toMap().value("id")==id)break;
            QVERIFY(index<sessions.size());
            auto *list=visualItem(window->contentItem(),"aiChatSessions");QVERIFY(list);
            QVERIFY(QMetaObject::invokeMethod(list,"positionViewAtIndex",Q_ARG(int,index),Q_ARG(int,0)));
            QQuickItem *row=nullptr;QTRY_VERIFY((row=visualItem(list,QString("aiSavedChatRow%1").arg(index))));
            QCOMPARE(row->property("conversationId").toString(),id);
            QVERIFY(qobject_cast<QQuickItem *>(history)->height()>180);
            QVERIFY(QMetaObject::invokeMethod(row,"clicked"));
            QTRY_COMPARE(reader->aiState().value("chatSession").toString(),id);QTRY_COMPARE(reader->pendingCommands(),0);
        };
        reopen();choose(first);QCOMPARE(server.requests.size(),2);
        QCOMPARE(reader->aiState().value("chatTurns").toList().size(),1);
        QCOMPARE(reader->aiState().value("chatTurns").toList().first().toMap().value("answer").toString(),QString("First synthetic ALPHA answer [p.1]"));
        QVERIFY(!reader->aiState().value("chatReadOnly").toBool());
        QCOMPARE(reader->aiState().value("chatTurns").toList().first().toMap().value("note_source").toString(),firstTurn);
        auto *keep=visualItem(window->contentItem(),"keepAiChatNote0");
        auto *notes=window->findChild<QObject *>("aiReadingNotes");QVERIFY(keep && notes);
        QVERIFY(keep->isVisible());QVERIFY(QMetaObject::invokeMethod(keep,"clicked"));
        QTRY_COMPARE(reader->pendingCommands(),0);
        QTRY_VERIFY(!panel->property("lastKeptNoteId").toString().isEmpty());
        QVERIFY(!notes->property("visible").toBool());
        QVERIFY(!panel->property("notice").toString().isEmpty());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openSavedReadingNote",Q_ARG(QVariant,panel->property("lastKeptNoteId"))));
        const auto note=[&]{return notes->property("note").toMap();};
        QTRY_COMPARE(note().value("content").toString(),QString("First synthetic ALPHA answer [p.1]"));
        QCOMPARE(note().value("source_pages").toList(),QVariantList{1});
        QTRY_COMPARE(reader->pendingCommands(),0);const auto savedNote=note().value("id").toString();QVERIFY(!savedNote.isEmpty());
        QVERIFY(QMetaObject::invokeMethod(notes,"close"));QTRY_VERIFY(!notes->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(keep,"clicked"));QTRY_COMPARE(reader->pendingCommands(),0);
        QCOMPARE(panel->property("lastKeptNoteId").toString(),savedNote);
        QVERIFY(!notes->property("visible").toBool());
        QCOMPARE(server.requests.size(),2);
        review("Which page contains BODY_TEXT? CHAT_CONTINUE");
        QVERIFY(payload().contains("First synthetic ALPHA answer"));QVERIFY(!payload().contains("Second synthetic BETA answer"));
        QCOMPARE(server.requests.size(),2);reply("Continued synthetic ALPHA answer",3);

        QDirIterator files(cache,{"ai-reading-workspace.json"},QDir::Files,QDirIterator::Subdirectories);
        QVERIFY(files.hasNext());QFile archive(files.next());QVERIFY(archive.open(QIODevice::ReadOnly));
        const auto savedWorkspace=archive.readAll();archive.close();
        QFile source(path);QVERIFY(source.open(QIODevice::ReadOnly));const auto originalPdf=source.readAll();source.close();
        QVERIFY(source.open(QIODevice::WriteOnly|QIODevice::Append));
        const QByteArray externalComment("\n% Local fixture revision\n");QCOMPARE(source.write(externalComment),externalComment.size());source.close();
        reopen();QVERIFY(QMetaObject::invokeMethod(historyButton,"clicked"));
        QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(history->property("sessions").toList().size(),0);
        QVERIFY(reader->aiState().value("chatSession").toString().isEmpty());
        QCOMPARE(server.requests.size(),3);QVERIFY(QMetaObject::invokeMethod(history,"close"));
        QVERIFY(archive.open(QIODevice::ReadOnly));QCOMPARE(archive.readAll(),savedWorkspace);archive.close();
        QVERIFY(source.open(QIODevice::WriteOnly|QIODevice::Truncate));QCOMPARE(source.write(originalPdf),qint64(originalPdf.size()));source.close();
        reopen();choose(first);QVERIFY(!reader->aiState().value("chatReadOnly").toBool());
        QCOMPARE(reader->aiState().value("chatTurns").toList().size(),2);
        QCOMPARE(reader->aiState().value("chatTurns").toList().first().toMap().value("note_source").toString(),firstTurn);
        QCOMPARE(server.requests.size(),3);
    }

void ReaderChecks::acceptedChatClearsOnlyTheSentDraftAndRestoresTheNextDraft_data() {
        QTest::addColumn<int>("lateInput");
        QTest::newRow("clear-after-acceptance")<<0;
        QTest::newRow("typing-before-start-reply")<<1;
        QTest::newRow("typing-during-stream")<<2;
        QTest::newRow("cancel-before-acceptance")<<3;
        QTest::newRow("rejected-before-dispatch")<<4;
    }

void ReaderChecks::acceptedChatClearsOnlyTheSentDraftAndRestoresTheNextDraft() {
        QFETCH(int,lateInput);
        MockChatServer server;QVERIFY(server.listen());
        server.responses.append({{MockChatServer::delta({{"content","Synthetic held answer [p.1]"}}),QByteArray("data: [DONE]\n\n")},10,200,true});
        server.responses.append({{MockChatServer::delta({{"content","Synthetic retry answer [p.1]"}}),QByteArray("data: [DONE]\n\n")},10,200});
        QTemporaryDir scratch;const auto path=scratch.filePath("synthetic-chat-lifecycle.pdf");
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;
        view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_COMPARE(reader->pageCount(),1);QTRY_COMPARE(reader->pendingCommands(),0);
        readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic-chat-lifecycle"}});
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,"chat")));
        auto *panel=window->findChild<QObject *>("aiPanel");QVERIFY(panel);
        const QString sentQuestion="Where is the body text? SENT_SYNTHETIC_QUESTION";
        const QString lateDraft="NEXT_UNSENT_DRAFT\nPreserve exact text";
        const auto draft=[&]{return reader->aiState().value("input").toMap().value("chatQuestion").toString();};
        reader->setAiInput("question",sentQuestion);reader->flushAiChatDraft();QTRY_VERIFY(!reader->chatDraftPending());QTRY_COMPARE(reader->pendingCommands(),0);
        QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_COMPARE(reader->pendingCommands(),0);
        const auto reviewed=reader->aiState().value("plan").toMap();QVERIFY(!reviewed.isEmpty());
        const auto wire=reviewed.value("parts").toList().first().toMap().value("wire_body").toString().toUtf8();
        if(lateInput==4) {
            bool invalidated=false;
            const auto hook=connect(reader,&ReaderController::aiStateChanged,this,[&] {
                if(!invalidated && reader->aiState().value("running").toBool()){invalidated=true;reader->invalidateAiPlan();}
            });
            QVERIFY(!reader->startAi("local",reviewed));disconnect(hook);QVERIFY(invalidated);
            QCOMPARE(draft(),sentQuestion);QCOMPARE(server.requests.size(),0);return;
        }
        QVERIFY(reader->startAi("local",reviewed));QCOMPARE(draft(),sentQuestion); // No handle/result has been accepted yet.
        if(lateInput==3) {
            reader->cancelAi();QTRY_VERIFY(!reader->aiState().value("running").toBool());
            QTRY_COMPARE(reader->pendingCommands(),0);QTRY_VERIFY(!reader->chatDraftPending());QCOMPARE(draft(),sentQuestion);
            QVERIFY(reader->aiState().value("cancelRequested").toBool());return;
        }
        if(lateInput==1)reader->setAiInput("question",lateDraft);
        QTRY_VERIFY(reader->aiState().value("output").toString().contains("Synthetic held"));
        if(lateInput==2){QCOMPARE(draft(),QString());reader->setAiInput("question",lateDraft);}
        QTRY_COMPARE(draft(),lateInput ? lateDraft : QString());
        QCOMPARE(reader->aiState().value("activeQuestion").toString(),sentQuestion);
        QCOMPARE(server.requests.size(),1);QCOMPARE(server.requests.first().mid(server.requests.first().indexOf("\r\n\r\n")+4),wire);
        auto *stop=visualItem(window->contentItem(),"prepareAiRequest");QVERIFY(stop && stop->property("enabled").toBool());
        QCOMPARE(stop->property("text").toString(),QString("Stop"));QVERIFY(QMetaObject::invokeMethod(stop,"clicked"));
        QTRY_VERIFY(!reader->aiState().value("running").toBool());QTRY_COMPARE(reader->pendingCommands(),0);QTRY_VERIFY(!reader->chatDraftPending());
        QQuickItem *retry=nullptr;QTRY_VERIFY((retry=visualItem(window->contentItem(),"retryAiChatTurn0")));
        QCOMPARE(retry->property("enabled").toBool(),lateInput==0);
        if(lateInput==0) {
            QVERIFY(QMetaObject::invokeMethod(retry,"clicked"));QTRY_COMPARE(server.requests.size(),2);
            QTRY_VERIFY(!reader->aiState().value("running").toBool());QTRY_COMPARE(reader->pendingCommands(),0);QTRY_VERIFY(!reader->chatDraftPending());
            QCOMPARE(server.requests.last().mid(server.requests.last().indexOf("\r\n\r\n")+4),wire);
        }
        const auto session=reader->aiState().value("chatSession").toString();QVERIFY(!session.isEmpty());
        const auto generation=reader->documentGeneration();reader->openFile(QUrl::fromLocalFile(path));QTRY_VERIFY(reader->documentGeneration()!=generation);QTRY_COMPARE(reader->pageCount(),1);QTRY_VERIFY(!reader->loading());QTRY_COMPARE(reader->pendingCommands(),0);
        QVERIFY(reader->reopenAiChat(session));QTRY_COMPARE(reader->pendingCommands(),0);
        QCOMPARE(draft(),lateInput ? lateDraft : QString());
        QVERIFY(!reader->aiState().value("chatTurns").toList().isEmpty());
        QCOMPARE(reader->aiState().value("chatTurns").toList().first().toMap().value("question").toString(),sentQuestion);
        QCOMPARE(server.requests.size(),lateInput ? 1 : 2);
    }

void ReaderChecks::documentChatDraftsSurviveTabCloseAndProtectNewerWindowChanges() {
        QTest::failOnWarning(QRegularExpression(QStringLiteral(".*(TypeError:|Binding loop|ReferenceError:).*")));
        MockChatServer server;QVERIFY(server.listen());
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("synthetic-unsent-chat.pdf");
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        const auto previous=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");
        const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",previous);});
        const auto cache=scratch.filePath("cache");qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",cache.toUtf8());
        NativeCorpus::Viewer view;QVERIFY(view.window);
        const auto open=[&](NativeCorpus::Viewer &owner) {
            owner.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=owner.workspace.activeReader();
            QTRY_COMPARE(reader->pageCount(),1);QTRY_COMPARE(reader->pendingCommands(),0);
            readerSurfaceForTest(owner.window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic"}});
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(owner.window),"openAiWorkspace",Q_ARG(QVariant,"chat")));
        };
        const auto draft=[](ReaderController *reader) {
            return reader?reader->aiState().value("input").toMap().value("chatQuestion").toString():QString{};
        };
        open(view);QPointer<ReaderController> original=view.workspace.activeReader();
        original->setAiInput("question","First unfinished draft");
        QVERIFY(original->chatDraftPending());
        original->flushAiChatDraft();
        original->setAiInput("question","Exact draft typed during a save\nSecond line");
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"requestCloseTab",Q_ARG(QVariant,0)));
        QTRY_VERIFY(original.isNull());
        QCOMPARE(server.requests.size(),0);
        QDirIterator archives(cache,{"ai-reading-workspace.json"},QDir::Files,QDirIterator::Subdirectories);
        QVERIFY(archives.hasNext());QFile archive(archives.next());QVERIFY(archive.open(QIODevice::ReadOnly));
        const auto records=QJsonDocument::fromJson(archive.readAll()).object().value("records").toArray();archive.close();
        QCOMPARE(records.size(),1);
        const auto stored=records.first().toObject();
        QCOMPARE(stored.value("status").toString(),QString("draft"));
        QCOMPARE(stored.value("question").toString(),QString("Exact draft typed during a save\nSecond line"));
        const auto id=stored.value("id").toString();QVERIFY(!id.isEmpty());

        open(view);auto *first=view.workspace.activeReader();
        QVERIFY(first->reopenAiChat(id));QTRY_COMPARE(draft(first),stored.value("question").toString());
        QTRY_COMPARE(first->pendingCommands(),0);
        NativeCorpus::Viewer rival;QVERIFY(rival.window);
        open(rival);QPointer<ReaderController> second=rival.workspace.activeReader();
        QVERIFY(second->reopenAiChat(id));QTRY_COMPARE(draft(second),draft(first));QTRY_COMPARE(second->pendingCommands(),0);

        first->setAiInput("question","Newer unsent draft from the first window");first->flushAiChatDraft();
        QTRY_VERIFY(!first->chatDraftPending());
        second->setAiInput("question","Conflicting unsent draft from the second window");second->flushAiChatDraft();
        QTRY_VERIFY(!second->aiState().value("chatDraftWarning").toString().isEmpty());
        QVERIFY(second->chatDraftPending());QVERIFY(!second->chatDraftSaving());
        QCOMPARE(draft(second),QString("Conflicting unsent draft from the second window"));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(rival.window),"requestCloseTab",Q_ARG(QVariant,0)));
        QTRY_VERIFY(second && second->pendingCommands()==0);
        QCOMPARE(readerSurfaceForTest(rival.window)->property("closingTab").toInt(),-2);
        QCOMPARE(rival.workspace.activeReader(),second.data());QVERIFY(second->chatDraftPending());
        second->discardAiChatDraft();QVERIFY(!second->chatDraftPending());
        QVERIFY(second->reopenAiChat(id));
        QTRY_COMPARE(draft(second),QString("Newer unsent draft from the first window"));
        QCOMPARE(server.requests.size(),0);
    }

void ReaderChecks::interruptedWholeSummaryKeepsHistoryAndThePreviousUnderstanding_data() {
        QTest::addColumn<QString>("route");
        for(const auto *route:{"stop","no-done","truncated","empty","provider-error","cache-error","external-source"})
            QTest::newRow(route)<<QString::fromLatin1(route);
    }

void ReaderChecks::interruptedWholeSummaryKeepsHistoryAndThePreviousUnderstanding() {
        QFETCH(QString,route);
        ReadingPreferenceGuard preferences;ChatGptPreferenceGuard profiles;
        QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:).*"));
        QSettings stored;stored.setValue("reader/preferences/aiReviewBeforeSending",false);
        stored.setValue("chatGptPlan/connectionMode","apiKey");stored.remove("chatGptPlan/accounts");stored.sync();
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("synthetic-interrupted-summary.pdf");
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        const auto previous=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",previous);});
        const auto cache=scratch.filePath("cache");qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",cache.toUtf8());
        MockChatServer server;QVERIFY(server.listen());
        server.responses.append({{MockChatServer::delta({{"content","OLDER_COMPLETE_UNDERSTANDING [p.1]"}}),QByteArray("data: [DONE]\n\n")},10,200});
        QList<QByteArray> interrupted;
        if(route!="empty" && route!="provider-error")interrupted.append(MockChatServer::delta({{"content","INTERRUPTED_NEW_SUMMARY [p.1]"}}));
        if(route=="truncated")interrupted.append(QByteArray("data: {\"choices\":[{\"delta\":{},\"finish_reason\":\"length\"}]}\n\n"));
        if(route!="no-done")interrupted.append(QByteArray("data: [DONE]\n\n"));
        server.responses.append({interrupted,10,route=="provider-error"?500:200,
            route!="no-done" && route!="truncated" && route!="provider-error"});
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_COMPARE(reader->pageCount(),1);QTRY_COMPARE(reader->pendingCommands(),0);
        readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic-partial-history"}});
        QVERIFY(view.workspace.chatGptAccounts()->refreshConnection());QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,"summary")));
        auto *panel=window->findChild<QObject *>("aiPanel");QVERIFY(panel);QTRY_VERIFY(panel->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(panel,"prepareFromUi"));
        QTRY_COMPARE(server.requests.size(),1);QTRY_VERIFY(!reader->aiState().value("running").toBool());QTRY_COMPARE(reader->pendingCommands(),0);
        const auto completeId=reader->aiState().value("summaryNoteSource").toString();QVERIFY(!completeId.isEmpty());
        QDirIterator files(cache,{"document-understanding-v2.json"},QDir::Files,QDirIterator::Subdirectories);QVERIFY(files.hasNext());
        const auto understandingPath=files.next();QFile understanding(understandingPath);QVERIFY(understanding.open(QIODevice::ReadOnly));const auto completeBytes=understanding.readAll();understanding.close();
        QVERIFY(completeBytes.contains("OLDER_COMPLETE_UNDERSTANDING"));QVERIFY(reader->documentReading().value("ready").toBool());
        QVERIFY(QMetaObject::invokeMethod(panel,"prepareFromUi"));QTRY_COMPARE(server.requests.size(),2);
        if(route!="empty" && route!="provider-error")QTRY_VERIFY(reader->aiState().value("output").toString().contains("INTERRUPTED_NEW_SUMMARY"));
        else if(route=="empty")QTRY_COMPARE(server.activeConnections(),1);
        QString protectedHistory;QByteArray protectedBytes;
        if(route=="cache-error") {
            QDirIterator history(cache,{"ai-reading-workspace.json"},QDir::Files,QDirIterator::Subdirectories);QVERIFY(history.hasNext());protectedHistory=history.next();
            protectedBytes="{ invalid synthetic external history";QFile damaged(protectedHistory);QVERIFY(damaged.open(QIODevice::WriteOnly));QCOMPARE(damaged.write(protectedBytes),protectedBytes.size());damaged.close();
        } else if(route=="external-source") {
            QFile changed(path);QVERIFY(changed.open(QIODevice::Append));QVERIFY(changed.write("\n% synthetic external source change\n")>0);changed.close();
        }
        reader->cancelDocumentSummaryReview();
        QTRY_VERIFY(!reader->aiState().value("running").toBool());QTRY_COMPARE(reader->pendingCommands(),0);QTRY_COMPARE(server.activeConnections(),0);
        if(route=="cache-error") {
            QTRY_VERIFY(!reader->aiState().value("summaryHistoryWarning").toString().isEmpty());
            if(!protectedHistory.isEmpty()){QFile damaged(protectedHistory);QVERIFY(damaged.open(QIODevice::ReadOnly));QCOMPARE(damaged.readAll(),protectedBytes);}
            QVERIFY(understanding.open(QIODevice::ReadOnly));QCOMPARE(understanding.readAll(),completeBytes);return;
        }
        QSignalSpy tasks(reader,&ReaderController::commandFinished);const auto query=reader->submit("ai_reading_tasks",{{"kind","summary"},{"selection",QVariant{}}});QVERIFY(query);QTRY_COMPARE(reader->pendingCommands(),0);
        QVariantList entries;bool observed=false;
        for(const auto &entry:tasks)if(entry[0].toULongLong()==query){observed=true;QVERIFY(entry[3].toString().isEmpty());entries=entry[2].toList();}
        QVERIFY(observed);
        if(route=="empty" || route=="provider-error") {
            QCOMPARE(entries.size(),1);QCOMPARE(entries.first().toMap().value("id").toString(),completeId);
            QVERIFY(understanding.open(QIODevice::ReadOnly));QCOMPARE(understanding.readAll(),completeBytes);return;
        }
        QCOMPARE(entries.size(),2);
        const auto partial=entries.first().toMap();QCOMPARE(partial.value("status").toString(),QString("partial"));
        QVERIFY(partial.value("content").toString().contains("INTERRUPTED_NEW_SUMMARY"));QVERIFY(partial.value("id").toString()!=completeId);
        QCOMPARE(entries.last().toMap().value("id").toString(),completeId);QCOMPARE(entries.last().toMap().value("status").toString(),QString("finished"));
        QVERIFY(understanding.open(QIODevice::ReadOnly));QCOMPARE(understanding.readAll(),completeBytes);understanding.close();
        QVERIFY(reader->documentReading().value("ready").toBool());QVERIFY(!reader->hasUnsavedChanges());
        const auto generation=reader->documentGeneration();reader->openFile(QUrl::fromLocalFile(path));QTRY_VERIFY(reader->documentGeneration()!=generation);
        QTRY_COMPARE(reader->pageCount(),1);QTRY_COMPARE(reader->pendingCommands(),0);
        if(route=="external-source") {
            QVERIFY(!reader->documentReading().value("ready").toBool());
            QSignalSpy fresh(reader,&ReaderController::commandFinished);
            const auto freshId=reader->submit("ai_reading_tasks",{{"kind","summary"},{"selection",QVariant{}}});
            QTRY_COMPARE(reader->pendingCommands(),0);bool seen=false;
            for(const auto &entry:fresh)if(entry[0].toULongLong()==freshId){seen=true;QVERIFY(entry[3].toString().isEmpty());QVERIFY(entry[2].toList().isEmpty());}
            QVERIFY(seen);QCOMPARE(server.requests.size(),2);return;
        }
        auto *task=visualItem(window->contentItem(),"aiSummaryTaskScroll");QVERIFY(task);
        QQuickItem *notice=nullptr;QTRY_VERIFY((notice=visualItem(task,"aiSummaryPartialNotice")) && notice->isVisible());
        const auto evidence=qEnvironmentVariable("LYRA_READER_PREREADING_EVIDENCE");
        if(route=="stop" && !evidence.isEmpty()) {
            QVERIFY(QDir().mkpath(evidence));QSignalSpy frames(window,&QQuickWindow::frameSwapped);window->update();QTRY_VERIFY(!frames.isEmpty());
            QVERIFY(window->grabWindow().save(evidence+"/partial-summary-restored.png"));
        }
        QCOMPARE(server.requests.size(),2);QVERIFY(reader->documentReading().value("ready").toBool());
    }

void ReaderChecks::interruptedSummaryTeardownAndSynthesisKeepTheCompletedParts_data() {
        QTest::addColumn<QString>("route");
        for(const auto *route:{"destroy","reopen","pending-synthesis","synthesis-error","synthesis-partial"})
            QTest::newRow(route)<<QString::fromLatin1(route);
    }

void ReaderChecks::interruptedSummaryTeardownAndSynthesisKeepTheCompletedParts() {
        QFETCH(QString,route);QTemporaryDir scratch;QVERIFY(scratch.isValid());
        const auto previous=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",previous);});
        const auto cache=scratch.filePath("cache");qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",cache.toUtf8());
        const bool multipart=route=="pending-synthesis" || route=="synthesis-error" || route=="synthesis-partial";
        const auto path=scratch.filePath("synthetic-partial-teardown.pdf");
        if(multipart) {
            QPdfWriter pdf(path);pdf.setResolution(72);pdf.setPageSize(QPageSize(QPageSize::A4));QPainter painter(&pdf);QVERIFY(painter.isActive());painter.setFont(QFont("Sans Serif",9));
            for(int page=0;page<16;++page){if(page)QVERIFY(pdf.newPage());for(int line=0;line<30;++line)
                painter.drawText(QPointF(30,35+line*23),QString("Public source sentence page %1 line %2. Each synthetic example describes a reading task.").arg(page+1).arg(line+1));}
            QVERIFY(painter.end());
        } else QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        MockChatServer server;QVERIFY(server.listen());server.responder=[&](const QByteArray &body) {
            const bool synthesis=body.contains("Consolidate the part summaries");
            return MockChatServer::Response{{MockChatServer::delta({{"content",synthesis?"INTERRUPTED_SYNTHESIS_REPLY [p.1]":"TEARDOWN_PART_REPLY [p.1]"}}),QByteArray("data: [DONE]\n\n")},10,synthesis && route=="synthesis-error"?500:200,!multipart || (synthesis && route=="synthesis-partial")};
        };
        const QVariantMap request{{"action","SummarizeDocument"},{"base_url",server.baseUrl()},{"model","synthetic-partial-teardown"},
            {"document_knowledge",false},{"document_knowledge_text",QVariant{}},{"document_knowledge_pages",QVariantList{}},
            {"current_page",0},{"selection",QVariant{}},{"question",QVariant{}},{"language",QVariant{}},{"history",QVariantList{}},{"region",QVariant{}},
            {"temperature",QVariant{}},{"max_tokens",QVariant{}},{"reasoning_mode","default"},{"reasoning_encoding","none"}};
        auto owner=std::make_unique<ReaderController>();owner->openFile(QUrl::fromLocalFile(path));QTRY_COMPARE(owner->pageCount(),multipart?16:1);QTRY_COMPARE(owner->pendingCommands(),0);
        owner->prepareDocumentSummary(request,{{"kind","summary"},{"detail",multipart?"Detailed":"Standard"},{"force",true}});QTRY_COMPARE(owner->pendingCommands(),0);
        const auto first=owner->aiState().value("plan").toMap();QVERIFY(owner->ownsDocumentSummary(first));QVERIFY(owner->startAi("local",first));
        QTRY_VERIFY(owner->aiState().value("output").toString().contains("TEARDOWN_PART_REPLY"));
        if(multipart) {
            QTRY_COMPARE(owner->aiState().value("plan").toMap().value("kind").toString(),QString("summary_synthesis"));QTRY_COMPARE(owner->pendingCommands(),0);
            const auto synthesis=owner->aiState().value("plan").toMap();
            if(route=="synthesis-error" || route=="synthesis-partial") {
                QVERIFY(owner->startAi("local",synthesis));
                if(route=="synthesis-partial") {QTRY_VERIFY(owner->aiState().value("output").toString().contains("INTERRUPTED_SYNTHESIS_REPLY"));owner->cancelDocumentSummaryReview(synthesis);}
                QTRY_VERIFY(!owner->aiState().value("running").toBool());QTRY_COMPARE(owner->pendingCommands(),0);
            }
            else {owner->cancelDocumentSummaryReview(synthesis);QTRY_COMPARE(owner->pendingCommands(),0);}
        } else if(route=="destroy")owner.reset();
        else {const auto generation=owner->documentGeneration();owner->openFile(QUrl::fromLocalFile(path));QTRY_VERIFY(owner->documentGeneration()!=generation);QTRY_COMPARE(owner->pendingCommands(),0);}
        QTRY_COMPARE(server.activeConnections(),0);
        const auto historyExists=[&]{QDirIterator files(cache,{"ai-reading-workspace.json"},QDir::Files,QDirIterator::Subdirectories);return files.hasNext();};
        QTRY_VERIFY(historyExists());
        ReaderController reopened;reopened.openFile(QUrl::fromLocalFile(path));QTRY_COMPARE(reopened.pageCount(),multipart?16:1);QTRY_COMPARE(reopened.pendingCommands(),0);
        QSignalSpy tasks(&reopened,&ReaderController::commandFinished);const auto query=reopened.submit("ai_reading_tasks",{{"kind","summary"},{"selection",QVariant{}}});QVERIFY(query);QTRY_COMPARE(reopened.pendingCommands(),0);
        QVariantList entries;bool observed=false;for(const auto &entry:tasks)if(entry[0].toULongLong()==query){observed=true;QVERIFY(entry[3].toString().isEmpty());entries=entry[2].toList();}
        QVERIFY(observed);QCOMPARE(entries.size(),1);const auto record=entries.first().toMap();
        QCOMPARE(record.value("status").toString(),QString("partial"));
        if(route=="synthesis-partial") {
            QVERIFY(record.value("content").toString().contains("INTERRUPTED_SYNTHESIS_REPLY"));
            const auto parts=record.value("synthesis_parts").toMap();QVERIFY(parts.value("output").toString().contains("TEARDOWN_PART_REPLY"));
            QCOMPARE(parts.value("responsePlan").toMap().value("source_pages").toList(),first.value("source_pages").toList());
        } else QVERIFY(record.value("content").toString().contains("TEARDOWN_PART_REPLY"));
        QCOMPARE(record.value("source_pages").toList(),first.value("source_pages").toList());
        QDirIterator completed(cache,{"document-understanding-v2.json"},QDir::Files,QDirIterator::Subdirectories);QVERIFY(!completed.hasNext());
        QVERIFY(!reopened.documentReading().value("ready").toBool());
        QCOMPARE(server.requests.size(),first.value("parts").toList().size()+(route=="synthesis-error" || route=="synthesis-partial"?1:0));
    }

void ReaderChecks::wholeSummaryUiContinuesTheApprovedTaskWithExactSynthesis_data() {
        QTest::addColumn<QString>("route");
        for(const auto *route:{"review","direct","workspace","cancel","stop","hide","tab","destroy-root","retired-synthesis","provider-error"})
            QTest::newRow(route)<<QString::fromLatin1(route);
    }

void ReaderChecks::wholeSummaryUiContinuesTheApprovedTaskWithExactSynthesis() {
        QFETCH(QString,route);ReadingPreferenceGuard preferences;ChatGptPreferenceGuard profiles;
        QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:).*"));
        QSettings saved;saved.setValue("reader/preferences/aiReviewBeforeSending",route!="direct");
        saved.setValue("reader/preferences/aiPrereadingPolicy","ask");saved.setValue("reader/preferences/reduceMotion",true);
        saved.setValue("chatGptPlan/connectionMode","apiKey");saved.remove("chatGptPlan/accounts");saved.sync();
        MockChatServer server;QVERIFY(server.listen());server.responder=[&](const QByteArray &body) {
            const bool synthesis=body.contains("Consolidate the part summaries");
            return MockChatServer::Response{{MockChatServer::delta({{"content",synthesis?"FINAL_AUTOMATIC_SYNTHESIS [p.1]":"AUTOMATIC_SUMMARY_PART [p.1]"}}),QByteArray("data: [DONE]\n\n")},
                synthesis?10:80,route=="provider-error"?500:200};
        };
        QTemporaryDir scratch;const auto path=scratch.filePath("synthetic-automatic-summary.pdf");
        const auto previous=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",previous);});
        qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",scratch.filePath("cache").toUtf8());
        {
            QPdfWriter pdf(path);pdf.setResolution(72);pdf.setPageSize(QPageSize(QPageSize::A4));QPainter painter(&pdf);QVERIFY(painter.isActive());painter.setFont(QFont("Sans Serif",9));
            for(int page=0;page<16;++page){if(page)QVERIFY(pdf.newPage());for(int line=0;line<30;++line)
                painter.drawText(QPointF(30,35+line*23),QString("Public source sentence page %1 line %2. Each synthetic example describes a reading task.").arg(page+1).arg(line+1));}
            QVERIFY(painter.end());
        }
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);view.workspace.openFile(QUrl::fromLocalFile(path));
        auto *reader=view.workspace.activeReader();QTRY_COMPARE(reader->pageCount(),16);QTRY_COMPARE(reader->pendingCommands(),0);
        readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic-automatic-summary"}});
        QVERIFY(view.workspace.chatGptAccounts()->refreshConnection());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,"summary")));reader->setAiInput("action",1);reader->setAiInput("summaryDetail","Detailed");
        auto *panel=window->findChild<QObject *>("aiPanel");QVERIFY(panel);QTRY_VERIFY(window->isVisible() && panel->property("visible").toBool());
        auto *review=window->findChild<QQuickWindow *>("aiTaskReviewWindow");QVERIFY(review);
        QVariantMap synthesis;bool retired=false;
        const auto observation=connect(reader,&ReaderController::aiStateChanged,reader,[&] {
            const auto plan=reader->aiState().value("plan").toMap();
            if(plan.value("kind")==QString("summary_synthesis") && !reader->aiState().value("planSent").toBool()) {
                synthesis=plan;
                if(route=="retired-synthesis" && !retired) {
                    retired=true;readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic-next-settings"}});
                }
            }
        });
        const auto releaseObservation=qScopeGuard([&]{disconnect(observation);});
        QVERIFY(QMetaObject::invokeMethod(panel,"prepareFromUi"));
        QTRY_VERIFY(!reader->aiState().value("plan").toMap().isEmpty());
        const auto first=reader->aiState().value("plan").toMap();const auto parts=first.value("parts").toList();QVERIFY(parts.size()>1);
        const auto owner=first.value("summary_review").toString();QVERIFY(!owner.isEmpty());
        if(route!="direct") {
            QTRY_VERIFY(review->isVisible());QCOMPARE(server.requests.size(),0);
            if(route=="review") {
                auto *inlineSend=panel->findChild<QQuickItem *>("sendAiRequest");QVERIFY(!inlineSend || !inlineSend->isVisible());
            }
            if(route=="cancel") {
                QVERIFY(QMetaObject::invokeMethod(review,"cancel"));QTRY_COMPARE(reader->pendingCommands(),0);
                QVERIFY(reader->documentReading().value("summary_owner").toString().isEmpty());QCOMPARE(server.requests.size(),0);return;
            }
            QTRY_VERIFY(review->property("canSend").toBool());QVERIFY(QMetaObject::invokeMethod(review,"send"));
        }
        QTRY_VERIFY(!server.requests.isEmpty());
        if(route=="stop")reader->cancelDocumentSummaryReview();
        else if(route=="hide")QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showAiPanel",Q_ARG(QVariant,false)));
        else if(route=="tab")view.workspace.newTab();
        else if(route=="destroy-root") {delete window;view.window=nullptr;window=nullptr;panel=nullptr;}
        else if(route=="workspace") {
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,"chat")));
            reader->setAiInput("question","A newer unsent synthetic draft");
        }
        const bool completed=route=="review" || route=="direct" || route=="workspace";
        if(completed) {
            QTRY_COMPARE_WITH_TIMEOUT(server.requests.size(),parts.size()+1,15000);
            QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("running").toBool(),15000);QTRY_COMPARE(reader->pendingCommands(),0);
            QVERIFY(!synthesis.isEmpty());QCOMPARE(synthesis.value("summary_review").toString(),owner);
            QCOMPARE(server.requests.last().mid(server.requests.last().indexOf("\r\n\r\n")+4),synthesis.value("parts").toList().first().toMap().value("wire_body").toString().toUtf8());
            for(qsizetype i=0;i<parts.size();++i)QCOMPARE(server.requests[i].mid(server.requests[i].indexOf("\r\n\r\n")+4),parts[i].toMap().value("wire_body").toString().toUtf8());
            QVERIFY(reader->aiState().value("output").toString().contains("FINAL_AUTOMATIC_SYNTHESIS"));QVERIFY(reader->documentReading().value("ready").toBool());
            QVERIFY(!review->isVisible());
            if(route=="workspace")QCOMPARE(reader->aiState().value("input").toMap().value("chatQuestion").toString(),QString("A newer unsent synthetic draft"));
        } else {
            QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("running").toBool(),15000);QTRY_COMPARE(reader->pendingCommands(),0);
            QVERIFY(server.requests.size()<=parts.size());QVERIFY(!reader->documentReading().value("ready").toBool());
            if(route=="retired-synthesis"){QVERIFY(retired);QVERIFY(!synthesis.isEmpty());}
        }
        QTRY_VERIFY(reader->documentReading().value("summary_owner").toString().isEmpty());
        QTRY_COMPARE(server.activeConnections(),0);
        if(panel)QVERIFY(!panel->findChild<QQuickItem *>("sendAiRequest") || !panel->findChild<QQuickItem *>("sendAiRequest")->isVisible());
    }

void ReaderChecks::ownedSummaryPreparationAndCancellationAllowSynchronousControllerDestruction_data() {
        QTest::addColumn<QString>("route");
        for(const auto *route:{"prepare-signal","cancel-command","failure-poll"})QTest::newRow(route)<<QString::fromLatin1(route);
    }

void ReaderChecks::ownedSummaryPreparationAndCancellationAllowSynchronousControllerDestruction() {
        QFETCH(QString,route);const bool duringPreparation=route=="prepare-signal";QTemporaryDir scratch;
        const auto path=scratch.filePath("synthetic-summary-lifetime.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        const auto previous=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",previous);});
        qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",scratch.filePath("cache").toUtf8());
        auto victim=std::make_unique<ReaderController>();QPointer<ReaderController> alive(victim.get());victim->openFile(QUrl::fromLocalFile(path));
        QTRY_COMPARE(victim->pageCount(),1);QTRY_COMPARE(victim->pendingCommands(),0);
        QVariantMap request{{"action","SummarizeDocument"},{"base_url","http://localhost:11434/v1"},{"model","synthetic-lifetime"},
            {"current_page",0},{"selection",QVariant{}},{"question",QVariant{}},{"language",QVariant{}},{"history",QVariantList{}},{"region",QVariant{}},
            {"document_knowledge",false},{"document_knowledge_text",QVariant{}},{"document_knowledge_pages",QVariantList{}},
            {"temperature",QVariant{}},{"max_tokens",QVariant{}},{"reasoning_mode","default"},{"reasoning_encoding","none"}};
        if(route=="failure-poll")request.insert("model",QString{});
        QSignalSpy destroyed(victim.get(),&QObject::destroyed);
        QMetaObject::Connection listener;
        if(duringPreparation)listener=connect(victim.get(),&ReaderController::aiStateChanged,this,[&] {
            if(victim && !victim->documentReading().value("summary_owner").toString().isEmpty())victim.reset();
        });
        int admissions=0;
        if(route=="failure-poll")listener=connect(victim.get(),&ReaderController::commandsChanged,this,[&] {
            if(victim && victim->pendingCommands() && ++admissions==2)victim.reset();
        });
        victim->prepareDocumentSummary(request,{{"kind","summary"},{"detail","Standard"},{"force",true}});
        if(route=="cancel-command") {
            QTRY_COMPARE(victim->pendingCommands(),0);QVERIFY(!victim->aiState().value("plan").toMap().isEmpty());
            listener=connect(victim.get(),&ReaderController::commandsChanged,this,[&]{if(victim && victim->pendingCommands())victim.reset();});
            victim->cancelDocumentSummaryReview();
        }
        QTRY_VERIFY(alive.isNull());QCOMPARE(destroyed.size(),1);disconnect(listener);
    }

void ReaderChecks::ownedWholeSummaryReviewKeepsTheAnalysisAndExactBody_data() {
        QTest::addColumn<QString>("route");
        for(const auto *route:{"cancel","send","direct","input","policy","language","tab","home","home-running","hide","reopen","replacement","reentrant","window","provider-error","cache","credential","credential-cancel","credential-error","stop","hide-running"})
            QTest::newRow(route)<<QString::fromLatin1(route);
    }

void ReaderChecks::ownedWholeSummaryReviewKeepsTheAnalysisAndExactBody() {
        QFETCH(QString,route);ReadingPreferenceGuard preferences;ChatGptPreferenceGuard profiles;
        QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:).*"));
        QSettings saved;saved.setValue("reader/preferences/aiPrereadingPolicy","ask");
        saved.setValue("reader/preferences/aiReviewBeforeSending",route!="direct");saved.setValue("reader/preferences/reduceMotion",true);
        saved.setValue("chatGptPlan/connectionMode","apiKey");saved.remove("chatGptPlan/accounts");saved.sync();
        MockChatServer server;QVERIFY(server.listen());
        if(route=="stop" || route=="hide-running" || route=="home-running")server.responses.append({{MockChatServer::delta({{"content","PARTIAL_OWNED_SUMMARY"}}),QByteArray("data: [DONE]\n\n")},20,200,true});
        else server.responses.append({{MockChatServer::delta({{"content","OWNED_SYNTHETIC_SUMMARY [p.1]"}}),QByteArray("data: [DONE]\n\n")},20,route=="provider-error"?500:200});
        QTemporaryDir scratch;const auto path=scratch.filePath("synthetic-owned-summary.pdf");
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        const auto previous=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",previous);});
        qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",scratch.filePath("cache").toUtf8());
        auto *vault=new FakeCredentialStore;QSignalSpy vaultEvents(vault,&CredentialStore::finished);
        WorkspaceController workspace(nullptr,vault);QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);
        engine.rootContext()->setContextProperty("workspace",&workspace);engine.load(QUrl("qrc:/qml/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
        workspace.openFile(QUrl::fromLocalFile(path));auto *reader=workspace.activeReader();QVERIFY(reader);
        QTRY_COMPARE(reader->pageCount(),1);QTRY_COMPARE(reader->pendingCommands(),0);
        readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",route.startsWith("credential")?QString("https://api.example.test/v1"):server.baseUrl()},{"model","synthetic-owned"}});
        QVERIFY(workspace.chatGptAccounts()->refreshConnection());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,"summary")));reader->setAiInput("action",1);
        auto *panel=window->findChild<QObject *>("aiPanel");QVERIFY(panel);
        QTRY_VERIFY(window->isVisible() && panel->property("visible").toBool());
        auto *review=window->findChild<QQuickWindow *>("aiTaskReviewWindow");QVERIFY(review);
        bool retired=false;QMetaObject::Connection reentrant;
        if(route=="reentrant")reentrant=connect(reader,&ReaderController::commandsChanged,reader,[&]{
            if(!retired && reader->pendingCommands()>0){retired=true;reader->invalidateAiPlan();}
        });
        QVERIFY(QMetaObject::invokeMethod(panel,"prepareFromUi"));QTRY_COMPARE(reader->pendingCommands(),0);
        const auto assertNativeReleased=[&] {
            QSignalSpy results(reader,&ReaderController::commandFinished);
            const auto id=reader->submit("knowledge_poll");QVERIFY(id);QTRY_COMPARE(reader->pendingCommands(),0);
            bool found=false;
            for(const auto &entry:results)if(entry[0].toULongLong()==id) {
                found=true;QVERIFY(entry[3].toString().isEmpty());
                QVERIFY(entry[2].toMap().value("summary_owner").toString().isEmpty());
            }
            QVERIFY(found);
        };
        if(route=="reentrant") {
            disconnect(reentrant);QVERIFY(retired);QTest::qWait(100);QCOMPARE(server.requests.size(),0);
            QVERIFY(!review->isVisible());QVERIFY(reader->aiState().value("plan").toMap().isEmpty());
            QVERIFY(reader->documentReading().value("summary_owner").toString().isEmpty());assertNativeReleased();return;
        }
        const auto plan=reader->aiState().value("plan").toMap();QVERIFY2(!plan.value("summary_review").toString().isEmpty(),qPrintable(QString("root=%1 reader=%2 phase=%3 visible=%4")
            .arg(readerSurfaceForTest(window)->property("operationStatus").toString()).arg(reader->aiState().value("status").toString())
            .arg(reader->documentReading().value("phase").toString()).arg(window->isVisible())));
        if(route!="direct")QVERIFY(reader->ownsDocumentSummary(plan));
        if(route!="direct") {
            QTRY_VERIFY(review->isVisible());QCOMPARE(server.requests.size(),0);
            QCOMPARE(reader->documentReading().value("phase").toString(),QString("preparing"));
            QCOMPARE(reader->documentReading().value("summary_owner").toString(),plan.value("summary_review").toString());
            QVariant eligible;QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"foregroundAiIsReady",Q_RETURN_ARG(QVariant,eligible),Q_ARG(QVariant,QVariant::fromValue(static_cast<QObject *>(reader))),Q_ARG(QVariant,QVariant{})));
            QVERIFY(!eligible.toBool());
        }
        if(route=="credential-cancel" || route=="credential-error") {
            QTRY_VERIFY(review->property("canSend").toBool());QVERIFY(QMetaObject::invokeMethod(review,"send"));
            QTRY_COMPARE(vault->requests.size(),1);QCOMPARE(server.requests.size(),0);
            if(route=="credential-cancel") {
                vault->reply(0);
                auto *dialog=window->findChild<QObject *>("aiCredentialDialog");QVERIFY(dialog);
                QTRY_VERIFY(dialog->property("visible").toBool());QVERIFY(QMetaObject::invokeMethod(dialog,"reject"));
                QTRY_VERIFY(!dialog->property("visible").toBool());
            } else vault->reply(0,{},"SYNTHETIC_VAULT_ERROR");
            QTRY_COMPARE(reader->pendingCommands(),0);
            QTRY_VERIFY(reader->documentReading().value("summary_owner").toString().isEmpty());
            QVERIFY(!reader->aiState().value("running").toBool());QCOMPARE(server.requests.size(),0);
            assertNativeReleased();return;
        }
        if(route=="credential") {
            QTRY_VERIFY(review->property("canSend").toBool());QVERIFY(QMetaObject::invokeMethod(review,"send"));
            QTRY_COMPARE(vault->requests.size(),1);QCOMPARE(server.requests.size(),0);
            reader->invalidateAiPlan();QTRY_COMPARE(reader->pendingCommands(),0);
            QVERIFY(QMetaObject::invokeMethod(panel,"prepareFromUi"));QTRY_COMPARE(reader->pendingCommands(),0);QTRY_VERIFY(review->isVisible());
            const auto replacement=reader->aiState().value("plan").toMap();QVERIFY(reader->ownsDocumentSummary(replacement));
            readerSurfaceForTest(window)->setProperty("operationStatus","CURRENT_OWNED_SUMMARY");
            vault->reply(0,{},"OBSOLETE_VAULT_FAILURE");QTRY_COMPARE(vaultEvents.size(),1);QTest::qWait(80);
            QCOMPARE(readerSurfaceForTest(window)->property("operationStatus").toString(),QString("CURRENT_OWNED_SUMMARY"));
            QVERIFY(reader->ownsDocumentSummary(replacement));QVERIFY(!reader->aiState().value("running").toBool());
            QCOMPARE(server.requests.size(),0);QVERIFY(QMetaObject::invokeMethod(review,"cancel"));QTRY_COMPARE(reader->pendingCommands(),0);
            assertNativeReleased();return;
        }
        if(route=="cancel") {QVERIFY(QMetaObject::invokeMethod(review,"cancel"));}
        else if(route=="input")reader->setAiInput("summaryDetail","Brief");
        else if(route=="policy")QVERIFY(workspace.setAiReviewBeforeSending(false));
        else if(route=="language")QVERIFY(workspace.setAiOutputLanguage("German"));
        else if(route=="tab")workspace.newTab();
        else if(route=="home")workspace.showHome();
        else if(route=="hide")QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showAiPanel",Q_ARG(QVariant,false)));
        else if(route=="reopen") {const auto generation=reader->documentGeneration();reader->openFile(QUrl::fromLocalFile(path));QTRY_VERIFY(reader->documentGeneration()!=generation && !reader->loading());}
        else if(route=="window") {QPointer<ReaderController> alive(reader);window->close();QTRY_VERIFY(!window->isVisible());if(!alive){QCOMPARE(server.requests.size(),0);return;}}
        else if(route=="replacement") {
            QVERIFY(QMetaObject::invokeMethod(review,"cancel"));QTRY_COMPARE(reader->pendingCommands(),0);
            QVERIFY(QMetaObject::invokeMethod(panel,"prepareFromUi"));QTRY_COMPARE(reader->pendingCommands(),0);QTRY_VERIFY(review->isVisible());
            const auto replacement=reader->aiState().value("plan").toMap();QVERIFY(replacement.value("summary_review")!=plan.value("summary_review"));
            reader->cancelDocumentSummaryReview(plan);QTest::qWait(50);QVERIFY(reader->ownsDocumentSummary(replacement));
            QVERIFY(QMetaObject::invokeMethod(review,"cancel"));
        } else {
            const auto expected=plan.value("parts").toList().first().toMap().value("wire_body").toString().toUtf8();
            if(route!="direct") {QTRY_VERIFY(review->property("canSend").toBool());QVERIFY(QMetaObject::invokeMethod(review,"send"));}
            QTRY_COMPARE(server.requests.size(),1);
            if(route=="stop" || route=="hide-running" || route=="home-running") {
                QTRY_VERIFY(reader->aiState().value("running").toBool());QTRY_VERIFY(reader->aiState().value("output").toString().contains("PARTIAL_OWNED_SUMMARY"));
                QCOMPARE(reader->documentReading().value("summary_owner").toString(),plan.value("summary_review").toString());
                QCOMPARE(server.requests.first().mid(server.requests.first().indexOf("\r\n\r\n")+4),expected);
                if(route=="home-running")workspace.showHome();
                else if(route=="hide-running")QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showAiPanel",Q_ARG(QVariant,false)));
                else QVERIFY(QMetaObject::invokeMethod(panel,"prepareFromUi"));
                QTRY_VERIFY(!reader->aiState().value("running").toBool());QTRY_COMPARE(reader->pendingCommands(),0);QTRY_COMPARE(server.activeConnections(),0);
                QVERIFY(!reader->documentReading().value("ready").toBool());QVERIFY(reader->aiState().value("output").toString().contains("PARTIAL_OWNED_SUMMARY"));
                QCOMPARE(server.requests.size(),1);assertNativeReleased();QCOMPARE(vaultEvents.size(),0);return;
            }
            QTRY_VERIFY(!reader->aiState().value("running").toBool());QTRY_COMPARE(reader->pendingCommands(),0);
            QCOMPARE(server.requests.first().mid(server.requests.first().indexOf("\r\n\r\n")+4),expected);
            QVERIFY(reader->documentReading().value("summary_owner").toString().isEmpty());
            if(route=="provider-error")QVERIFY(!reader->documentReading().value("ready").toBool());
            else {QVERIFY(reader->documentReading().value("ready").toBool());QVERIFY(reader->aiState().value("output").toString().contains("OWNED_SYNTHETIC_SUMMARY"));}
            if(route=="cache") {
                const auto generation=reader->documentGeneration();reader->openFile(QUrl::fromLocalFile(path));
                QTRY_VERIFY(reader->documentGeneration()!=generation && !reader->loading());QTRY_COMPARE(reader->pendingCommands(),0);
                QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,"summary")));reader->setAiInput("action",1);
                QTRY_VERIFY(panel->property("visible").toBool());
                QVERIFY(QMetaObject::invokeMethod(panel,"prepareFromUi"));QTRY_COMPARE(reader->pendingCommands(),0);
                QVERIFY(reader->aiState().value("cachedWholeSummary").toBool());QVERIFY(!review->isVisible());QCOMPARE(server.requests.size(),1);
                QVERIFY(reader->documentReading().value("summary_owner").toString().isEmpty());
            }
            QCOMPARE(vaultEvents.size(),0);return;
        }
        QTRY_COMPARE(reader->pendingCommands(),0);QTRY_VERIFY(!review->isVisible());QCOMPARE(server.requests.size(),0);
        QVERIFY(reader->documentReading().value("summary_owner").toString().isEmpty());QVERIFY(!reader->ownsDocumentSummary(plan));
        QCOMPARE(vaultEvents.size(),0);assertNativeReleased();
    }

void ReaderChecks::ownedSummaryKeepsOneAnalysisAcrossExplicitSynthesis_data() {
        QTest::addColumn<bool>("cancelSynthesis");QTest::addColumn<bool>("retireDuringParts");
        QTest::newRow("send")<<false<<false;QTest::newRow("cancel")<<true<<false;QTest::newRow("retired-in-flight")<<false<<true;
    }

void ReaderChecks::ownedSummaryKeepsOneAnalysisAcrossExplicitSynthesis() {
        QFETCH(bool,cancelSynthesis);QFETCH(bool,retireDuringParts);ReadingPreferenceGuard preferences;ChatGptPreferenceGuard profiles;
        QSettings saved;saved.setValue("reader/preferences/aiReviewBeforeSending",true);
        saved.setValue("reader/preferences/aiPrereadingPolicy","ask");saved.setValue("reader/preferences/reduceMotion",true);
        saved.setValue("chatGptPlan/connectionMode","apiKey");saved.remove("chatGptPlan/accounts");saved.sync();
        MockChatServer server;QVERIFY(server.listen());server.responder=[&](const QByteArray &body) {
            const auto answer=body.contains("Consolidate the part summaries")?"FINAL_OWNED_SYNTHESIS [p.1]":"COMPLETE_OWNED_PART [p.1]";
            return MockChatServer::Response{{MockChatServer::delta({{"content",answer}}),QByteArray("data: [DONE]\n\n")},retireDuringParts?200:10,200};
        };
        QTemporaryDir scratch;const auto path=scratch.filePath("synthetic-owned-multipart.pdf");
        const auto previous=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",previous);});
        qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",scratch.filePath("cache").toUtf8());
        {
            QPdfWriter pdf(path);pdf.setResolution(72);pdf.setPageSize(QPageSize(QPageSize::A4));QPainter painter(&pdf);QVERIFY(painter.isActive());painter.setFont(QFont("Sans Serif",9));
            for(int page=0;page<16;++page){if(page)QVERIFY(pdf.newPage());for(int line=0;line<30;++line)
                painter.drawText(QPointF(30,35+line*23),QString("Public source sentence page %1 line %2. Each synthetic example describes a reading task.").arg(page+1).arg(line+1));}
            QVERIFY(painter.end());
        }
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);view.workspace.openFile(QUrl::fromLocalFile(path));
        auto *reader=view.workspace.activeReader();QTRY_COMPARE(reader->pageCount(),16);QTRY_COMPARE(reader->pendingCommands(),0);
        readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic-owned-multipart"}});
        QVERIFY(view.workspace.chatGptAccounts()->refreshConnection());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,"summary")));reader->setAiInput("action",1);reader->setAiInput("summaryDetail","Detailed");
        auto *panel=window->findChild<QObject *>("aiPanel");QVERIFY(panel);QTRY_VERIFY(window->isVisible() && panel->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(panel,"prepareTask",Q_ARG(QVariant,true)));QTRY_COMPARE(reader->pendingCommands(),0);
        const auto first=reader->aiState().value("plan").toMap();const auto parts=first.value("parts").toList();QVERIFY(parts.size()>1);
        const auto owner=first.value("summary_review").toString();QVERIFY(!owner.isEmpty());
        QVERIFY(reader->startAi("local",first));
        if(retireDuringParts) {
            QTRY_VERIFY(!server.requests.isEmpty());QVERIFY(reader->aiState().value("running").toBool());
            readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic-next-configuration"}});
            QTRY_VERIFY(!reader->aiState().value("running").toBool());QTRY_COMPARE(reader->pendingCommands(),0);
            QVERIFY(reader->documentReading().value("summary_owner").toString().isEmpty());QCOMPARE(server.requests.size(),parts.size());
            QSignalSpy released(reader,&ReaderController::commandFinished);const auto query=reader->submit("knowledge_poll");QVERIFY(query);QTRY_COMPARE(reader->pendingCommands(),0);
            bool found=false;for(const auto &entry:released)if(entry[0].toULongLong()==query){found=true;QVERIFY(entry[2].toMap().value("summary_owner").toString().isEmpty());}QVERIFY(found);return;
        }
        QTRY_COMPARE(reader->aiState().value("plan").toMap().value("kind").toString(),QString("summary_synthesis"));QTRY_COMPARE(reader->pendingCommands(),0);
        const auto synthesis=reader->aiState().value("plan").toMap();QCOMPARE(synthesis.value("summary_review").toString(),owner);
        QCOMPARE(reader->documentReading().value("phase").toString(),QString("preparing"));QVERIFY(reader->ownsDocumentSummary(synthesis));
        QCOMPARE(server.requests.size(),parts.size());
        for(qsizetype i=0;i<parts.size();++i)QCOMPARE(server.requests[i].mid(server.requests[i].indexOf("\r\n\r\n")+4),parts[i].toMap().value("wire_body").toString().toUtf8());
        QVariant requestValue;QVERIFY(QMetaObject::invokeMethod(panel,"baseRequest",Q_RETURN_ARG(QVariant,requestValue),Q_ARG(QVariant,"SummarizeDocument")));
        auto request=requestValue.metaType()==QMetaType::fromType<QJSValue>()?requestValue.value<QJSValue>().toVariant().toMap():requestValue.toMap();request.insert("selection",QVariant{});
        ReaderController contender;contender.openFile(QUrl::fromLocalFile(path));QTRY_COMPARE(contender.pageCount(),16);QTRY_COMPARE(contender.pendingCommands(),0);
        contender.prepareDocumentSummary(request,{{"kind","summary"},{"detail","Detailed"},{"force",true}});QTRY_COMPARE(contender.pendingCommands(),0);
        QVERIFY(contender.aiState().value("plan").toMap().isEmpty());QVERIFY(contender.documentReading().value("summary_owner").toString().isEmpty());
        QCOMPARE(server.requests.size(),parts.size());
        const auto body=synthesis.value("parts").toList().first().toMap().value("wire_body").toString().toUtf8();
        if(cancelSynthesis) {
            reader->cancelDocumentSummaryReview(synthesis);QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(server.requests.size(),parts.size());
            QVERIFY(!reader->startAi("local",synthesis));
        } else {
            QVERIFY(reader->startAi("local",synthesis));
            QTRY_COMPARE(server.requests.size(),parts.size()+1);QTRY_VERIFY(!reader->aiState().value("running").toBool());QTRY_COMPARE(reader->pendingCommands(),0);
            QCOMPARE(server.requests.last().mid(server.requests.last().indexOf("\r\n\r\n")+4),body);
            QVERIFY(reader->aiState().value("output").toString().contains("FINAL_OWNED_SYNTHESIS"));QVERIFY(reader->documentReading().value("ready").toBool());
        }
        QVERIFY(reader->documentReading().value("summary_owner").toString().isEmpty());
        contender.prepareDocumentSummary(request,{{"kind","summary"},{"detail","Detailed"},{"force",true}});QTRY_COMPARE(contender.pendingCommands(),0);
        QVERIFY(!contender.aiState().value("plan").toMap().value("summary_review").toString().isEmpty());
        contender.cancelDocumentSummaryReview();QTRY_COMPARE(contender.pendingCommands(),0);
    }

void ReaderChecks::ownedSummaryControllerDestructionCancelsTransportAndReleasesTheAnalysis_data() {
        QTest::addColumn<bool>("changeRevision");QTest::newRow("destroy")<<false;QTest::newRow("page-revision")<<true;
    }

void ReaderChecks::ownedSummaryControllerDestructionCancelsTransportAndReleasesTheAnalysis() {
        QFETCH(bool,changeRevision);
        MockChatServer server;QVERIFY(server.listen());
        server.responses.append({{MockChatServer::delta({{"content","PARTIAL_BEFORE_OWNER_CLOSE"}}),QByteArray("data: [DONE]\n\n")},10,200,true});
        QTemporaryDir scratch;const auto path=scratch.filePath("synthetic-owner-lifetime.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        const auto previous=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",previous);});
        qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",scratch.filePath("cache").toUtf8());
        const QVariantMap request{{"action","SummarizeDocument"},{"base_url",server.baseUrl()},{"model","synthetic-owner-lifetime"},
            {"document_knowledge",false},{"document_knowledge_text",QVariant{}},{"document_knowledge_pages",QVariantList{}},
            {"current_page",0},{"selection",QVariant{}},{"question",QVariant{}},{"language",QVariant{}},{"history",QVariantList{}},{"region",QVariant{}},
            {"temperature",QVariant{}},{"max_tokens",QVariant{}},{"reasoning_mode","default"},{"reasoning_encoding","none"}};
        const QVariantMap reading{{"kind","summary"},{"detail","Standard"},{"force",true}};
        auto owner=std::make_unique<ReaderController>();owner->openFile(QUrl::fromLocalFile(path));
        QTRY_COMPARE(owner->pageCount(),1);QTRY_COMPARE(owner->pendingCommands(),0);
        owner->prepareDocumentSummary(request,reading);QTRY_COMPARE(owner->pendingCommands(),0);
        const auto plan=owner->aiState().value("plan").toMap();QVERIFY(owner->ownsDocumentSummary(plan));
        QVERIFY(owner->startAi("local",plan));QTRY_COMPARE(server.requests.size(),1);QTRY_COMPARE(server.activeConnections(),1);
        QTRY_VERIFY(owner->aiState().value("output").toString().contains("PARTIAL_BEFORE_OWNER_CLOSE"));QTRY_COMPARE(owner->pendingCommands(),0);
        if(changeRevision) {
            const QVariantMap rotation{{"pages",QVariantList{0}},{"quarter_turns",1}};
            const QVariantMap rotate{{"operation",QVariantMap{{"Rotate",rotation}}}};
            QSignalSpy rejected(owner.get(),&ReaderController::commandFinished);const auto blocked=owner->submit("page_stage",rotate);QVERIFY(blocked);
            QTRY_VERIFY(std::any_of(rejected.cbegin(),rejected.cend(),[&](const auto &entry){return entry[0].toULongLong()==blocked;}));bool observed=false;
            for(const auto &entry:rejected)if(entry[0].toULongLong()==blocked){observed=true;QVERIFY(entry[3].toString().contains("Cancel the active AI request"));}QVERIFY(observed);
            QCOMPARE(server.activeConnections(),1);owner->dismissError();owner->cancelAi();
            QTRY_VERIFY(!owner->aiState().value("running").toBool());QTRY_COMPARE(owner->pendingCommands(),0);QTRY_COMPARE(server.activeConnections(),0);
            owner->submit("page_stage",rotate);QTRY_COMPARE(owner->pendingCommands(),0);QVERIFY2(owner->error().isEmpty(),qPrintable(owner->error()));
            owner->prepareDocumentSummary(request,reading);QTRY_COMPARE(owner->pendingCommands(),0);
            QVERIFY(owner->ownsDocumentSummary(owner->aiState().value("plan").toMap()));
            owner->cancelDocumentSummaryReview();QTRY_COMPARE(owner->pendingCommands(),0);
            owner->submit("document_discard");QTRY_COMPARE(owner->pendingCommands(),0);QVERIFY(!owner->hasUnsavedChanges());
        }
        // Closing the socket precedes archiving the partial reply and releasing
        // the analysis lock. Observe retirement from a surviving reader.
        ReaderController reopened;
        QSignalSpy retired(&reopened,&ReaderController::summaryHistoryChanged);
        owner.reset();QTRY_COMPARE(server.activeConnections(),0);
        if(!changeRevision)QTRY_VERIFY(!retired.isEmpty());
        reopened.openFile(QUrl::fromLocalFile(path));QTRY_COMPARE(reopened.pageCount(),1);QTRY_COMPARE(reopened.pendingCommands(),0);
        reopened.prepareDocumentSummary(request,reading);QTRY_COMPARE(reopened.pendingCommands(),0);
        QVERIFY(reopened.ownsDocumentSummary(reopened.aiState().value("plan").toMap()));QCOMPARE(server.requests.size(),1);
        reopened.cancelDocumentSummaryReview();QTRY_COMPARE(reopened.pendingCommands(),0);
    }

void ReaderChecks::wholeSummaryExplicitApiRequiresSeparateSynthesisStart() {
        QTest::failOnWarning(QRegularExpression(QStringLiteral(".*(TypeError:|Binding loop|ReferenceError:).*")));
        MockChatServer server;QVERIFY(server.listen());
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("synthetic-whole-summary.pdf");
        const auto previous=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");
        const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",previous);});
        const auto cache=scratch.filePath("cache");qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",cache.toUtf8());
        {
            QPdfWriter pdf(path);pdf.setResolution(72);pdf.setPageSize(QPageSize(QPageSize::A4));
            QPainter painter(&pdf);QVERIFY(painter.isActive());painter.setFont(QFont("Sans Serif",9));
            for(int page=0;page<16;++page) {
                if(page)QVERIFY(pdf.newPage());
                for(int line=0;line<30;++line)
                    painter.drawText(QPointF(30,35+line*23),QString("Public source sentence page %1 line %2. Each synthetic example describes a reading task.").arg(page+1).arg(line+1));
            }
            QVERIFY(painter.end());
        }
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);
        view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_COMPARE(reader->pageCount(),16);QTRY_COMPARE(reader->pendingCommands(),0);
        QVERIFY(readerSurfaceForTest(window)->setProperty("selection",QVariantMap{{"page",0},{"start",0},{"end",12}}));
        readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","fixture"}});
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,"summary")));
        auto *panel=window->findChild<QObject *>("aiPanel");QVERIFY(panel);
        reader->setAiInput("summaryDetail","Detailed");
        const auto plan=[&]{return reader->aiState().value("plan").toMap();};
        const auto prepare=[&] {
            QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));
            QTRY_COMPARE(reader->pendingCommands(),0);
            if(reader->aiState().value("cachedWholeSummary").toBool()) {
                QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));
            }
            QTRY_COMPARE(plan().value("kind").toString(),QString("reading_summary"));
            QTRY_COMPARE(reader->pendingCommands(),0);
            QCOMPARE(plan().value("source_pages").toList().size(),16);
            QVERIFY(plan().value("parts").toList().size()>1);
        };
        QList<QByteArray> expectedBodies;
        const auto scriptedParts=[&](const QVariantMap &prepared,bool missing,bool delayed) {
            const auto parts=prepared.value("parts").toList();
            for(qsizetype i=0;i<parts.size();++i) {
                expectedBodies.append(parts.at(i).toMap().value("wire_body").toString().toUtf8());
                const auto summary=missing && i==0 ? QStringLiteral(" ")
                    : QString("Synthetic reviewed part %1 [p.1]").arg(i+1);
                server.responses.append({{MockChatServer::delta({{"content",summary}}),QByteArray("data: [DONE]\n\n")},delayed?250:5,200});
            }
        };
        const auto verifyWire=[&] {
            QCOMPARE(server.requests.size(),expectedBodies.size());
            for(qsizetype i=0;i<expectedBodies.size();++i) {
                const auto request=server.requests.at(i);
                QCOMPARE(request.mid(request.indexOf("\r\n\r\n")+4),expectedBodies.at(i));
            }
        };

        prepare();const auto whole=plan();QCOMPARE(server.requests.size(),0);
        scriptedParts(whole,false,false);QVERIFY(reader->startAi("local",whole));
        QTRY_COMPARE(plan().value("kind").toString(),QString("summary_synthesis"));
        QTRY_COMPARE(reader->pendingCommands(),0);verifyWire();
        QDirIterator before(cache,{"document-understanding-v2.json"},QDir::Files,QDirIterator::Subdirectories);
        QVERIFY(!before.hasNext());QVERIFY(!reader->documentReading().value("ready").toBool());
        QVERIFY(!reader->aiState().value("planSent").toBool());
        QVERIFY(!reader->startAi("local",whole));
        const auto synthesis=plan();QCOMPARE(synthesis.value("parts").toList().size(),1);
        const auto part=synthesis.value("parts").toList().first().toMap();
        const auto body=part.value("wire_body").toString().toUtf8();
        QVERIFY(body.contains("Synthetic reviewed part 1"));QVERIFY(body.contains("Synthetic reviewed part 2"));
        QVERIFY(!body.contains("Public source sentence"));QVERIFY(body.contains("Consolidate the part summaries"));
        expectedBodies.append(body);
        server.responses.append({{MockChatServer::delta({{"content","Synthetic consolidated result [p.1]"}}),QByteArray("data: [DONE]\n\n")},5,200});
        QVERIFY(reader->startAi("local",synthesis));
        QTRY_VERIFY(!reader->aiState().value("running").toBool());QTRY_COMPARE(reader->pendingCommands(),0);verifyWire();
        QVERIFY(reader->aiState().value("output").toString().contains("Synthetic consolidated result"));
        QVERIFY(reader->documentReading().value("ready").toBool());
        QDirIterator files(cache,{"document-understanding-v2.json"},QDir::Files,QDirIterator::Subdirectories);
        QVERIFY(files.hasNext());QFile savedAnalysis(files.next());QVERIFY(savedAnalysis.open(QIODevice::ReadOnly));
        const auto originalAnalysis=savedAnalysis.readAll();savedAnalysis.close();
        QVERIFY(originalAnalysis.contains("Synthetic consolidated result"));QVERIFY(!originalAnalysis.contains("Synthetic reviewed part 1"));
        QVERIFY(reader->aiState().value("synthesisParts").toMap().value("output").toString().contains("Synthetic reviewed part 1"));
        auto *showParts=window->findChild<QQuickItem *>("aiShowPartSummaries");QVERIFY(showParts && showParts->isVisible());
        QVERIFY(showParts->setProperty("checked",true));
        auto *partAnswer=visualItem(window->contentItem(),"aiPartSummaryText");QVERIFY(partAnswer && partAnswer->isVisible());

        prepare();const auto incomplete=plan();scriptedParts(incomplete,true,false);
        QVERIFY(reader->startAi("local",incomplete));
        QTRY_VERIFY(!reader->aiState().value("running").toBool());QTRY_COMPARE(reader->pendingCommands(),0);verifyWire();
        QCOMPARE(plan(),incomplete);
        QVERIFY(reader->aiState().value("status").toString().contains("missing"));
        QVERIFY(reader->aiState().value("output").toString().contains("Synthetic reviewed part 2"));

        prepare();const auto stale=plan();scriptedParts(stale,false,true);
        QVERIFY(reader->startAi("local",stale));
        reader->setAiInput("summaryDetail","Brief");
        QTRY_VERIFY(!reader->aiState().value("running").toBool());QTRY_COMPARE(reader->pendingCommands(),0);verifyWire();
        QVERIFY(plan().isEmpty());QVERIFY(!reader->startAi("local",stale));
        QVERIFY(reader->aiState().value("output").toString().contains("Synthetic reviewed part 1"));
        QVERIFY(savedAnalysis.open(QIODevice::ReadOnly));QCOMPARE(savedAnalysis.readAll(),originalAnalysis);
    }

void ReaderChecks::wholeSummaryReusesOnlyTheMatchingLocalFormatAndSource() {
        QTest::failOnWarning(QRegularExpression(QStringLiteral(".*(TypeError:|Binding loop|ReferenceError:).*")));
        MockChatServer server;QVERIFY(server.listen());
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("synthetic-understanding.pdf");
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        const auto previous=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");
        const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",previous);});
        const auto cache=scratch.filePath("cache");qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",cache.toUtf8());
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);
        view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_COMPARE(reader->pageCount(),1);QTRY_COMPARE(reader->pendingCommands(),0);
        readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic"}});
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,"summary")));
        auto *panel=window->findChild<QObject *>("aiPanel");QVERIFY(panel);
        const auto plan=[&]{return reader->aiState().value("plan").toMap();};
        const auto body=[&]{return plan().value("parts").toList().value(0).toMap().value("wire_body").toString().toUtf8();};
        QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_VERIFY(!body().isEmpty());QTRY_COMPARE(reader->pendingCommands(),0);
        QCOMPARE(server.requests.size(),0);QVERIFY(!reader->documentReading().value("choice_pending").toBool());
        const auto reviewed=body();
        server.responses.append({{MockChatServer::delta({{"content","Synthetic completed understanding [p.1]"}}),QByteArray("data: [DONE]\n\n")},5,200});
        QVERIFY(reader->startAi("local",plan()));QTRY_VERIFY(!reader->aiState().value("running").toBool());QTRY_COMPARE(reader->pendingCommands(),0);
        QCOMPARE(server.requests.size(),1);const auto request=server.requests.first();QCOMPARE(request.mid(request.indexOf("\r\n\r\n")+4),reviewed);
        QVERIFY(reader->documentReading().value("ready").toBool());QVERIFY(reader->aiState().value("cacheWarning").toString().isEmpty());
        QDirIterator files(cache,{"document-understanding-v2.json"},QDir::Files,QDirIterator::Subdirectories);
        QVERIFY(files.hasNext());QFile cacheFile(files.next());QVERIFY(cacheFile.open(QIODevice::ReadOnly));
        const auto prior=cacheFile.readAll();cacheFile.close();
        const auto record=QJsonDocument::fromJson(prior).object().value("record").toObject();
        QCOMPARE(record.value("detail").toString(),QString("Standard"));
        QCOMPARE(record.value("pages").toArray(),QJsonArray{1});
        QVERIFY(!record.value("originals").toArray().isEmpty());

        const auto reopen=[&] {
            const auto generation=reader->documentGeneration();reader->openFile(QUrl::fromLocalFile(path));
            QTRY_VERIFY(reader->documentGeneration()!=generation);QTRY_COMPARE(reader->pageCount(),1);QTRY_COMPARE(reader->pendingCommands(),0);
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,"summary")));
        };
        reopen();QTRY_VERIFY(reader->documentReading().value("ready").toBool());
        QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));
        QTRY_VERIFY(reader->aiState().value("cachedWholeSummary").toBool());QTRY_COMPARE(reader->pendingCommands(),0);
        QVERIFY(plan().isEmpty());QCOMPARE(server.requests.size(),1);
        QCOMPARE(reader->aiState().value("output").toString(),QString("Synthetic completed understanding [p.1]"));
        QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_VERIFY(!body().isEmpty());QTRY_COMPARE(reader->pendingCommands(),0);
        QCOMPARE(body(),reviewed);QCOMPARE(server.requests.size(),1);
        reader->setAiInput("summaryDetail","Brief");
        QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_VERIFY(body().contains("Be brief"));QTRY_COMPARE(reader->pendingCommands(),0);
        QVERIFY(!reader->aiState().value("cachedWholeSummary").toBool());QCOMPARE(server.requests.size(),1);
        reader->setAiInput("action",0);
        QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_VERIFY(body().contains("Synthetic completed understanding"));QTRY_COMPARE(reader->pendingCommands(),0);
        QCOMPARE(server.requests.size(),1);

        QFile source(path);QVERIFY(source.open(QIODevice::WriteOnly|QIODevice::Append));
        const QByteArray externalComment("\n% Local fixture revision\n");QCOMPARE(source.write(externalComment),externalComment.size());source.close();
        reopen();QVERIFY(!reader->documentReading().value("ready").toBool());
        QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_VERIFY(!body().isEmpty());QTRY_COMPARE(reader->pendingCommands(),0);
        QVERIFY(!reader->aiState().value("cachedWholeSummary").toBool());QCOMPARE(server.requests.size(),1);
        QVERIFY(cacheFile.open(QIODevice::ReadOnly));QCOMPARE(cacheFile.readAll(),prior);
    }

void ReaderChecks::wholeSummaryAndOptionalReadingShareTheLiveDocumentClaim() {
        MockChatServer server;QVERIFY(server.listen());
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("synthetic-shared-analysis.pdf");
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        const auto prior=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");
        const auto reset=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",prior);});
        qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",scratch.filePath("cache").toUtf8());
        NativeCorpus::Viewer manualView,optionalView;QVERIFY(manualView.window && optionalView.window);
        const QVariantMap settings{{"baseUrl",server.baseUrl()},{"model","synthetic-analysis"}};
        for(auto *view:{&manualView,&optionalView}) {
            view->workspace.openFile(QUrl::fromLocalFile(path));
            auto *reader=view->workspace.activeReader();
            QTRY_COMPARE(reader->pageCount(),1);QTRY_COMPARE(reader->pendingCommands(),0);
            readerSurfaceForTest(view->window)->setProperty("aiSettings",settings);
        }
        auto *manual=manualView.workspace.activeReader(),*optional=optionalView.workspace.activeReader();
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(manualView.window),"openAiWorkspace",Q_ARG(QVariant,"summary")));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(optionalView.window),"openDocumentReading"));
        auto *panel=manualView.window->findChild<QObject *>("aiPanel");
        auto *reading=optionalView.window->findChild<QObject *>("documentReadingPopup");
        QVERIFY(panel && reading);
        const auto prepareManual=[&] {
            QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_COMPARE(manual->pendingCommands(),0);
            QCOMPARE(manual->aiState().value("plan").toMap().value("kind").toString(),QString("reading_summary"));
        };
        const auto prepareOptional=[&] {
            QVERIFY(QMetaObject::invokeMethod(reading,"prepare"));QTRY_COMPARE(optional->pendingCommands(),0);
            QCOMPARE(optional->documentReading().value("phase").toString(),QString("preview"));
        };
        const auto startOptional=[&] {
            const auto state=optional->documentReading();
            return optional->startDocumentReading("local",state.value("plan").toMap(),state.value("token").toString());
        };
        const auto startManual=[&] {
            const auto pending=manual->pendingCommands();
            const auto plan=manual->aiState().value("plan").toMap();
            const bool started=manual->startAi("local",plan);
            if(!started)qInfo()<<"Manual summary refused"<<"pending"<<pending<<"loading"<<manual->loading()
                <<"planKind"<<plan.value("kind")<<"status"<<manual->aiState().value("status");
            return started;
        };
        const auto hold=[&] {server.responses.append({{MockChatServer::delta({{"content","Held synthetic response"}}),QByteArray("data: [DONE]\n\n")},4,200,true});};
        prepareManual();if(QTest::currentTestFailed())return;
        prepareOptional();if(QTest::currentTestFailed())return;
        // Preparing the other window can let this window's queued metadata work
        // run. The real Send control is disabled until its owner's work drains.
        if(manual->pendingCommands())qInfo()<<"Waiting for manual summary metadata"<<manual->pendingCommands();
        QTRY_COMPARE(manual->pendingCommands(),0);
        hold();QVERIFY(startManual());QTRY_COMPARE(server.requests.size(),1);QTRY_COMPARE(server.activeConnections(),1);
        QVERIFY(startOptional());QTRY_COMPARE(optional->documentReading().value("phase").toString(),QString("failed"));
        QVERIFY(optional->documentReading().value("message").toString().contains("already reading this PDF"));
        QCOMPARE(server.requests.size(),1);QVERIFY(manual->aiState().value("running").toBool());
        manual->cancelAi();QTRY_VERIFY(!manual->aiState().value("running").toBool());
        QTRY_COMPARE(server.activeConnections(),0);QTRY_COMPARE(manual->pendingCommands(),0);
        QVERIFY(!manual->documentReading().value("ready").toBool());

        prepareOptional();if(QTest::currentTestFailed())return;
        hold();QVERIFY(startOptional());QTRY_COMPARE(server.requests.size(),2);QTRY_COMPARE(server.activeConnections(),1);
        prepareManual();if(QTest::currentTestFailed())return;
        QVERIFY(startManual());QTRY_VERIFY(!manual->aiState().value("running").toBool());
        QVERIFY(manual->aiState().value("status").toString().contains("already reading this PDF"));
        QCOMPARE(server.requests.size(),2);QCOMPARE(optional->documentReading().value("phase").toString(),QString("reading"));
        optional->stopDocumentReading();QTRY_COMPARE(optional->documentReading().value("phase").toString(),QString("idle"));
        QTRY_COMPARE(server.activeConnections(),0);QTRY_COMPARE(optional->pendingCommands(),0);
        QVERIFY(!optional->documentReading().value("ready").toBool());

        prepareManual();if(QTest::currentTestFailed())return;
        const auto wire=manual->aiState().value("plan").toMap().value("parts").toList().first().toMap().value("wire_body").toString();
        server.responses.append({{MockChatServer::delta({{"content","Completed synthetic result."}}),QByteArray("data: [DONE]\n\n")},4,200});
        QVERIFY(startManual());QTRY_COMPARE(server.requests.size(),3);QTRY_VERIFY(!manual->aiState().value("running").toBool());
        QTRY_VERIFY(manual->documentReading().value("ready").toBool());
        const auto request=server.requests.last();QCOMPARE(request.mid(request.indexOf("\r\n\r\n")+4),wire.toUtf8());
        QTRY_COMPARE(manual->pendingCommands(),0);
        QVERIFY(QMetaObject::invokeMethod(reading,"prepare"));QTRY_COMPARE(optional->pendingCommands(),0);
        QTRY_COMPARE(optional->documentReading().value("phase").toString(),QString("ready"));
        QCOMPARE(server.requests.size(),3);
    }

void ReaderChecks::readingSidebarListsSharedNotesAndTaskHistoryWithoutSending_data() {
        QTest::addColumn<bool>("dark");
        QTest::newRow("wide-light")<<false;QTest::newRow("narrow-dark")<<true;
    }

void ReaderChecks::readingSidebarListsSharedNotesAndTaskHistoryWithoutSending() {
        QFETCH(bool,dark);
        QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Required property).*"));
        MockChatServer server;QVERIFY(server.listen());
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("synthetic-sidebar-note.pdf");
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        const auto previous=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",previous);});
        qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",scratch.filePath("cache").toUtf8());
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);const auto size=dark?QSize(700,600):QSize(1200,820);
        window->setMaximumSize(size);window->resize(size);readerSurfaceForTest(window)->setProperty("appearance",dark?"dark":"light");
        view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_COMPARE(reader->pageCount(),1);QTRY_COMPARE(reader->pendingCommands(),0);
        readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","fixture"}});
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,"summary")));
        auto *panel=window->findChild<QObject *>("aiPanel");QVERIFY(panel);
        const QString completed="## Overview\n\n**Synthetic finding** from the approved source [p.1], unverified [p.99]. \\(x_2\\).";
        server.responses.append({{MockChatServer::delta({{"content",completed}}),QByteArray("data: [DONE]\n\n")},5,200});
        QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_COMPARE(reader->pendingCommands(),0);
        const auto plan=reader->aiState().value("plan").toMap();QVERIFY(!plan.isEmpty());
        QVERIFY(reader->startAi("local",plan));QTRY_VERIFY(!reader->aiState().value("running").toBool());QTRY_COMPARE(reader->pendingCommands(),0);
        const auto sourceId=reader->aiState().value("summaryNoteSource").toString();QVERIFY(!sourceId.isEmpty());
        QVERIFY(QMetaObject::invokeMethod(panel,"keepInNotes",Q_ARG(QVariant,sourceId)));QTRY_COMPARE(reader->pendingCommands(),0);
        auto *notice=visualItem(window->contentItem(),"aiReadingNotice");QVERIFY(notice);
        auto *noticeText=visualItem(notice,"aiReadingNoteSavedNotice");QVERIFY(noticeText);
        QTRY_VERIFY(notice->isVisible());QCOMPARE(noticeText->property("text").toString(),QString("Reading note saved"));
        auto *copy=visualItem(qobject_cast<QQuickItem *>(panel),"aiAnswerTextCopy");QVERIFY(copy && copy->isVisible());
        copy->forceActiveFocus(Qt::TabFocusReason);QVERIFY(QMetaObject::invokeMethod(copy,"clicked"));
        QTRY_COMPARE(noticeText->property("text").toString(),QString("Copied"));QVERIFY(copy->hasActiveFocus());
        if(QGuiApplication::platformName()=="offscreen")QCOMPARE(QGuiApplication::clipboard()->text(),completed);
        const auto frozenPlan=reader->aiState().value("plan");
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openReadingNotes"));
        QTRY_VERIFY(notice->isVisible());
        auto *copyNotes=visualItem(window->contentItem(),"copyAiReadingNotes");QVERIFY(copyNotes);
        QTRY_VERIFY(copyNotes->isEnabled());QVERIFY(QMetaObject::invokeMethod(copyNotes,"clicked"));
        QTRY_COMPARE(noticeText->property("text").toString(),QString("Copied"));
        QTRY_COMPARE_WITH_TIMEOUT(notice->isVisible(),false,4500);
        QCOMPARE(reader->aiState().value("plan"),frozenPlan);
        auto *sidebar=visualItem(window->contentItem(),"readingNotesSidebar");QVERIFY(sidebar);QTRY_VERIFY(sidebar->isVisible());
        QTRY_COMPARE(sidebar->property("entries").toList().size(),1);QTRY_COMPARE(sidebar->property("command").toInt(),0);
        QVERIFY(sidebar->property("note").isNull() || !sidebar->property("note").isValid());
        auto *list=visualItem(sidebar,"aiReadingNoteList");QVERIFY(list);QQuickItem *row=nullptr;QTRY_VERIFY((row=visualItem(sidebar,"aiReadingNoteRow0")));
        QCOMPARE(row->property("sourceDescription").toString(),QString("Summary · Whole document"));
        auto *search=visualItem(sidebar,"aiReadingNoteSearch");QVERIFY(search);QVERIFY(search->setProperty("text","missing phrase"));QVERIFY(QMetaObject::invokeMethod(search,"accepted"));
        QTRY_COMPARE(sidebar->property("entries").toList().size(),0);QTRY_VERIFY(!list->isVisible());
        QVERIFY(search->setProperty("text",""));QVERIFY(QMetaObject::invokeMethod(search,"accepted"));QTRY_COMPARE(sidebar->property("entries").toList().size(),1);
        auto *order=visualItem(sidebar,"aiReadingNoteOrderSegment0");QVERIFY(order);order->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(window,Qt::Key_Right);
        QTRY_COMPARE(visualItem(sidebar,"aiReadingNoteOrder")->property("currentIndex").toInt(),1);QTRY_COMPARE(reader->pendingCommands(),0);
        const auto evidence=qEnvironmentVariable("LYRA_READER_AI_REFERENCE_EVIDENCE");
        if(!evidence.isEmpty()){QTest::qWait(60);QVERIFY(window->grabWindow().save(evidence+"-notes-"+QString::fromLatin1(QTest::currentDataTag())+".png"));}
        QTRY_VERIFY((row=visualItem(sidebar,"aiReadingNoteRow0")));QVERIFY(QMetaObject::invokeMethod(row,"clicked"));
        QTRY_COMPARE(sidebar->property("note").toMap().value("content").toString(),completed);
        auto *rich=visualItem(sidebar,"aiReadingNoteContent");QVERIFY(rich);
        auto *quickDoc=rich->property("textDocument").value<QQuickTextDocument *>();QVERIFY(quickDoc && quickDoc->textDocument());
        const auto *document=quickDoc->textDocument();
        QTRY_VERIFY(document->toPlainText().contains("Synthetic finding"));
        QVERIFY(document->find("Synthetic finding").charFormat().fontWeight()>=QFont::Bold);
        QCOMPARE(document->find("[p.1]").charFormat().anchorHref(),QString("p.1"));
        QVERIFY(!document->find("[p.99]").charFormat().isAnchor());
        QCOMPARE(document->find("2").charFormat().verticalAlignment(),QTextCharFormat::AlignSubScript);
        QVERIFY(rich->property("readOnly").toBool() && rich->property("selectByKeyboard").toBool());
        QVERIFY(QMetaObject::invokeMethod(copyNotes,"clicked"));QTRY_VERIFY(notice->isVisible());
        const auto entry=sidebar->property("entries").toList().first().toMap();
        if(QGuiApplication::platformName()=="offscreen")QCOMPARE(QGuiApplication::clipboard()->text(),
            "# "+entry.value("title").toString()+"\n\n"+completed+"\n\n"+entry.value("thoughts").toString());
        auto *dismiss=visualItem(notice,"dismissAiReadingNotice");QVERIFY(dismiss);
        dismiss->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(window,Qt::Key_Return);
        QTRY_VERIFY(!notice->isVisible());
        if(!evidence.isEmpty()){QTest::qWait(60);QVERIFY(window->grabWindow().save(evidence+"-notes-detail-"+QString::fromLatin1(QTest::currentDataTag())+".png"));}
        auto *detail=visualItem(sidebar,"aiReadingNoteDetailScroll");QVERIFY(detail);
        auto *flow=visualItem(detail,"aiReadingNoteDetailFlow");QVERIFY(flow);
        auto *title=visualItem(sidebar,"aiReadingNoteTitle"),*sourceLabel=visualItem(sidebar,"aiReadingNoteSourceLabel");
        auto *ideas=visualItem(sidebar,"aiReadingNoteIdeasHeading"),*sourceActions=visualItem(sidebar,"aiReadingNoteSourceActions");
        auto *edit=visualItem(sidebar,"editAiReadingNote"),*backToNotes=visualItem(sidebar,"backToReadingNotes");
        QVERIFY(title && sourceLabel && ideas && sourceActions && edit && backToNotes);
        QCOMPARE(sourceLabel->property("text").toString(),QString("Summary · Whole document"));
        QVERIFY(title->property("readOnly").toBool() && title->property("selectByKeyboard").toBool());
        const auto insideFlow=[&](QQuickItem *item) {for(auto *parent=item;parent;parent=parent->parentItem())if(parent==flow)return true;return false;};
        for(auto *item:{title,sourceLabel,ideas,sourceActions,edit,backToNotes,rich})QVERIFY(insideFlow(item));
        QVERIFY(title->y()<sourceLabel->y() && sourceLabel->y()<edit->y() && edit->y()<ideas->y());
        QCOMPARE(qRound(flow->property("spacing").toDouble()),18);
        // A long saved note scrolls its title/actions with its body, rather than
        // shrinking the reading viewport below a fixed header and footer.
        const auto savedNote=sidebar->property("note").toMap();auto longNote=savedNote;
        QString longContent=completed;for(int i=0;i<18;++i)longContent+=QString("\n\nSaved paragraph %1 preserves the source without another request.").arg(i);
        longNote["content"]=longContent;QVERIFY(sidebar->setProperty("note",longNote));
        auto *flick=detail->property("contentItem").value<QQuickItem *>();QVERIFY(flick);
        QTRY_VERIFY(flick->property("contentHeight").toDouble()>flick->height()+250);
        const double beforeTitle=title->mapToScene(QPointF()).y();
        QVERIFY(QMetaObject::invokeMethod(detail,"applyReadingWheel",Q_ARG(QVariant,0),Q_ARG(QVariant,180)));
        QTRY_VERIFY(flick->property("contentY").toDouble()>100);
        QTRY_VERIFY(title->mapToScene(QPointF()).y()<beforeTitle-100);
        if(!evidence.isEmpty())QVERIFY(window->grabWindow().save(evidence+"-notes-detail-scrolled-"+QString::fromLatin1(QTest::currentDataTag())+".png"));
        const auto noteId=savedNote.value("id").toString();
        QVERIFY(QMetaObject::invokeMethod(backToNotes,"clicked"));QTRY_VERIFY(!detail->isVisible());QTRY_COMPARE(reader->pendingCommands(),0);
        QTRY_VERIFY((row=visualItem(sidebar,"aiReadingNoteRow0")));QVERIFY(QMetaObject::invokeMethod(row,"clicked"));
        QTRY_COMPARE(sidebar->property("note").toMap().value("id").toString(),noteId);
        QTRY_COMPARE(sidebar->property("note").toMap().value("content").toString(),completed);
        // Restoring short data must clamp the saved offset, not move it below
        // the new extent or leave the source controls outside the flow.
        QTRY_VERIFY(flick->property("contentY").toDouble()<=qMax(0.0,flick->property("contentHeight").toDouble()-flick->height())+1);
        QCOMPARE(server.requests.size(),1);QCOMPARE(reader->aiState().value("plan"),frozenPlan);
        QVERIFY(QMetaObject::invokeMethod(edit,"clicked"));
        auto *editScroll=visualItem(sidebar,"aiReadingNoteEditScroll"),*editFlow=visualItem(sidebar,"aiReadingNoteEditFlow");QVERIFY(editScroll && editFlow);
        for(const auto *name:{"aiReadingNoteTitleEditor","aiReadingNoteContentEditor","aiReadingNoteThoughtsEditor","saveAiReadingNote"}){
            auto *item=visualItem(sidebar,QString::fromLatin1(name));QVERIFY(item);bool contained=false;
            for(auto *parent=item;parent;parent=parent->parentItem())if(parent==editFlow){contained=true;break;}QVERIFY(contained);
        }
        if(!evidence.isEmpty())QVERIFY(window->grabWindow().save(evidence+"-notes-manual-edit-"+QString::fromLatin1(QTest::currentDataTag())+".png"));
        QVERIFY(QMetaObject::invokeMethod(sidebar,"change",Q_ARG(QVariant,"title"),Q_ARG(QVariant,"Retained local title")));QVERIFY(reader->hasUnsavedReadingNotes());
        auto *saveAction=visualItem(sidebar,"saveAiReadingNote");QVERIFY(saveAction && saveAction->isEnabled());saveAction->forceActiveFocus(Qt::TabFocusReason);
        auto *editViewport=editScroll->property("contentItem").value<QQuickItem *>();QVERIFY(editViewport);
        QTRY_VERIFY(saveAction->mapToItem(editViewport,QPointF()).y()>=-1 && saveAction->mapToItem(editViewport,QPointF(0,saveAction->height())).y()<=editViewport->height()+1);
        if(!evidence.isEmpty())QVERIFY(window->grabWindow().save(evidence+"-notes-manual-actions-"+QString::fromLatin1(QTest::currentDataTag())+".png"));
        if(dark){
            auto *titleInput=visualItem(sidebar,"aiReadingNoteTitleEditor");QVERIFY(titleInput);titleInput->forceActiveFocus(Qt::TabFocusReason);
            QVERIFY(QMetaObject::invokeMethod(editScroll,"applyReadingWheel",Q_ARG(QVariant,0),Q_ARG(QVariant,40)));
            const double userPosition=editViewport->property("contentY").toDouble();QTest::qWait(40);
            QVERIFY(qAbs(editViewport->property("contentY").toDouble()-userPosition)<1);
        }
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showAiPanel",Q_ARG(QVariant,false)));QTRY_VERIFY(!sidebar->isVisible());
        QVERIFY(reader->hasUnsavedReadingNotes());QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openReadingNotes"));QTRY_VERIFY(sidebar->property("editing").toBool());
        QTRY_COMPARE(visualItem(sidebar,"aiReadingNoteTitleEditor")->property("text").toString(),QString("Retained local title"));
        QVERIFY(QMetaObject::invokeMethod(sidebar,"cancelEditing"));QTRY_VERIFY(!reader->hasUnsavedReadingNotes());QTRY_COMPARE(reader->pendingCommands(),0);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,"summary")));
        auto *history=visualItem(window->contentItem(),"aiTaskHistory");QVERIFY(history);auto *open=visualItem(window->contentItem(),"openAiTaskHistory");QVERIFY(open);
        QVERIFY(QMetaObject::invokeMethod(open,"clicked"));QTRY_VERIFY(visualItem(window->contentItem(),"aiHistoryDrawer")->isVisible());QTRY_COMPARE(reader->pendingCommands(),0);
        QQuickItem *saved=nullptr;QTRY_VERIFY((saved=visualItem(window->contentItem(),"aiTaskHistoryRow0")));QVERIFY(QMetaObject::invokeMethod(saved,"clicked"));
        QTRY_VERIFY(visualItem(history,"aiSavedTaskContent")->property("text").toString().contains("Synthetic finding"));
        if(!evidence.isEmpty()){QTest::qWait(60);QVERIFY(window->grabWindow().save(evidence+"-history-"+QString::fromLatin1(QTest::currentDataTag())+".png"));}
        auto *back=visualItem(history,"backToCurrentAiTask");QVERIFY(back);QVERIFY(QMetaObject::invokeMethod(back,"clicked"));QTRY_VERIFY(!history->isVisible());
        QCOMPARE(server.requests.size(),1);QCOMPARE(reader->aiState().value("plan").toMap().value("parts"),plan.value("parts"));
    }

void ReaderChecks::readingNotesKeepOneCompleteSummaryAndRestoreWithoutSending() {
        QTest::failOnWarning(QRegularExpression(QStringLiteral(".*(TypeError:|Binding loop|ReferenceError:).*")));
        MockChatServer server;QVERIFY(server.listen());
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("synthetic-reading-note.pdf");
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        const auto previous=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");
        const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",previous);});
        qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",scratch.filePath("cache").toUtf8());
        QFile source(path);QVERIFY(source.open(QIODevice::ReadOnly));const auto original=source.readAll();source.close();
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);
        view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_COMPARE(reader->pageCount(),1);QTRY_COMPARE(reader->pendingCommands(),0);
        readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic"}});
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,"summary")));
        auto *panel=window->findChild<QObject *>("aiPanel");QVERIFY(panel);
        const QString completed="# Synthetic finding\n\nThe approved source supports this note [p.1].";
        server.responses.append({{MockChatServer::delta({{"content",completed}}),QByteArray("data: [DONE]\n\n")},5,200});
        QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_VERIFY(reader->aiState().contains("plan"));QTRY_COMPARE(reader->pendingCommands(),0);
        QVERIFY(reader->startAi("local",reader->aiState().value("plan").toMap()));QTRY_VERIFY(!reader->aiState().value("running").toBool());QTRY_COMPARE(reader->pendingCommands(),0);
        QCOMPARE(server.requests.size(),1);
        auto *keep=window->findChild<QObject *>("keepAiSummaryNote");QVERIFY(keep);
        auto *notes=window->findChild<QObject *>("aiReadingNotes");QVERIFY(notes);
        auto *search=notes->findChild<QObject *>("aiReadingNoteSearch"),*text=notes->findChild<QObject *>("aiReadingNoteContent");
        auto *wholeDocument=notes->findChild<QObject *>("locateAiReadingWholeDocument");QVERIFY(search && text && wholeDocument);
        const auto current=[&]{return notes->property("note").toMap();};
        const auto dismiss=[&]{QVERIFY(QMetaObject::invokeMethod(notes,"close"));QTRY_VERIFY(!notes->property("visible").toBool());};
        QTRY_VERIFY(keep->property("visible").toBool() && keep->property("enabled").toBool());QVERIFY(QMetaObject::invokeMethod(keep,"clicked"));QTRY_COMPARE(reader->pendingCommands(),0);
        QTRY_VERIFY(!panel->property("lastKeptNoteId").toString().isEmpty());QVERIFY(!notes->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openSavedReadingNote",Q_ARG(QVariant,panel->property("lastKeptNoteId"))));
        QTRY_COMPARE(current().value("content").toString(),completed);QTRY_COMPARE(reader->pendingCommands(),0);
        auto *quickDoc=text->property("textDocument").value<QQuickTextDocument *>();QVERIFY(quickDoc && quickDoc->textDocument());
        QTRY_VERIFY(quickDoc->textDocument()->toPlainText().contains("The approved source supports this note"));
        QCOMPARE(quickDoc->textDocument()->find("[p.1]").charFormat().anchorHref(),QString("p.1"));
        const auto id=current().value("id").toString();QVERIFY(!id.isEmpty());
        QCOMPARE(current().value("title").toString(),QString("Synthetic finding"));
        QCOMPARE(notes->property("entries").toList().size(),1);QVERIFY(wholeDocument->property("visible").toBool() && wholeDocument->property("enabled").toBool());
        dismiss();QVERIFY(QMetaObject::invokeMethod(keep,"clicked"));QTRY_COMPARE(reader->pendingCommands(),0);
        QCOMPARE(panel->property("lastKeptNoteId").toString(),id);QVERIFY(!notes->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openSavedReadingNote",Q_ARG(QVariant,id)));QTRY_COMPARE(current().value("id").toString(),id);
        QCOMPARE(notes->property("entries").toList().size(),1);
        QVERIFY(search->setProperty("text","no matching phrase"));QVERIFY(QMetaObject::invokeMethod(notes,"refresh"));
        QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(notes->property("entries").toList().size(),0);
        QVERIFY(search->setProperty("text","finding"));QVERIFY(QMetaObject::invokeMethod(notes,"refresh"));
        QTRY_COMPARE(current().value("id").toString(),id);dismiss();QCOMPARE(server.requests.size(),1);
        QVERIFY(source.open(QIODevice::ReadOnly));QCOMPARE(source.readAll(),original);source.close();

        const auto reopen=[&] {
            const auto generation=reader->documentGeneration();reader->openFile(QUrl::fromLocalFile(path));
            QTRY_VERIFY(reader->documentGeneration()!=generation);QTRY_COMPARE(reader->pageCount(),1);QTRY_COMPARE(reader->pendingCommands(),0);
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,"summary")));
        };
        reopen();QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openSavedReadingNote",Q_ARG(QVariant,id)));QTRY_COMPARE(current().value("id").toString(),id);
        QCOMPARE(current().value("content").toString(),completed);QVERIFY(wholeDocument->property("enabled").toBool());
        const auto version=current().value("modified").toString();QVERIFY(!version.isEmpty());
        auto *titleEditor=notes->findChild<QObject *>("aiReadingNoteTitleEditor");
        auto *contentEditor=notes->findChild<QObject *>("aiReadingNoteContentEditor");
        auto *thoughtsEditor=notes->findChild<QObject *>("aiReadingNoteThoughtsEditor");
        auto *edit=notes->findChild<QObject *>("editAiReadingNote"),*save=notes->findChild<QObject *>("saveAiReadingNote");
        QVERIFY(titleEditor && contentEditor && thoughtsEditor && edit && save);
        QVERIFY(QMetaObject::invokeMethod(edit,"clicked"));
        const QString revisedTitle="Verified notes",revisedContent="My local notes\n\nNo additional AI request.",thoughts="Follow up on this finding.";
        const auto change=[&](const char *key,const QString &value) {
            return QMetaObject::invokeMethod(notes,"change",Q_ARG(QVariant,QString::fromLatin1(key)),Q_ARG(QVariant,value));
        };
        QVERIFY(change("title",revisedTitle));QVERIFY(change("content",revisedContent));QVERIFY(change("thoughts",thoughts));
        QVERIFY(reader->hasUnsavedReadingNotes());dismiss();
        QVERIFY(!window->close());QVERIFY(window->isVisible());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openSavedReadingNote",Q_ARG(QVariant,id)));QTRY_VERIFY(notes->property("editing").toBool());
        QCOMPARE(titleEditor->property("text").toString(),revisedTitle);
        QCOMPARE(contentEditor->property("text").toString(),revisedContent);
        QCOMPARE(thoughtsEditor->property("text").toString(),thoughts);
        QVERIFY(QMetaObject::invokeMethod(save,"clicked"));
        QTRY_COMPARE(current().value("content").toString(),revisedContent);QTRY_COMPARE(reader->pendingCommands(),0);
        QVERIFY(!reader->hasUnsavedReadingNotes());QCOMPARE(current().value("title").toString(),revisedTitle);
        QCOMPARE(current().value("thoughts").toString(),thoughts);
        QVERIFY(current().value("modified").toString()!=version);
        dismiss();

        ReaderController concurrent;
        concurrent.openFile(QUrl::fromLocalFile(path));QTRY_COMPARE(concurrent.pageCount(),1);QTRY_COMPARE(concurrent.pendingCommands(),0);
        QVERIFY(concurrent.setReadingNoteDraft({{"id",id},{"expected_modified",version},{"content","Stale window draft"}}));
        QSignalSpy stale(&concurrent,&ReaderController::commandFinished);
        const auto staleId=concurrent.saveReadingNoteDraft();QVERIFY(staleId);
        QTRY_COMPARE(stale.size(),1);QCOMPARE(stale.at(0).at(0).toULongLong(),staleId);
        QVERIFY(stale.at(0).at(3).toString().contains("changed in another window"));
        QVERIFY(concurrent.hasUnsavedReadingNotes());
        QCOMPARE(concurrent.readingNoteDraft().value("content").toString(),QString("Stale window draft"));
        concurrent.discardReadingNoteDraft();QVERIFY(!concurrent.hasUnsavedReadingNotes());

        QDirIterator files(scratch.filePath("cache"),{"ai-reading-workspace.json"},QDir::Files,QDirIterator::Subdirectories);
        QVERIFY(files.hasNext());QFile archive(files.next());QVERIFY(archive.open(QIODevice::ReadOnly));
        const auto rows=QJsonDocument::fromJson(archive.readAll()).object().value("records").toArray();
        const auto stored=std::find_if(rows.cbegin(),rows.cend(),[&](const auto &row){return row.toObject().value("id").toString()==id;});
        QVERIFY(stored!=rows.cend());
        QCOMPARE((*stored).toObject().value("versions").toArray(),QJsonArray{completed});
        QVERIFY(source.open(QIODevice::ReadOnly));QCOMPARE(source.readAll(),original);source.close();
        QVERIFY(source.open(QIODevice::WriteOnly|QIODevice::Append));const QByteArray revision("\n% Local fixture revision\n");
        QCOMPARE(source.write(revision),revision.size());source.close();
        QVERIFY(archive.seek(0));const auto savedWorkspace=archive.readAll();archive.close();
        reopen();QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openSavedReadingNote",Q_ARG(QVariant,id)));QTRY_COMPARE(reader->pendingCommands(),0);
        QVERIFY(current().value("id").toString().isEmpty());QVERIFY(notes->property("entries").toList().isEmpty());
        QCOMPARE(server.requests.size(),1);QVERIFY(archive.open(QIODevice::ReadOnly));QCOMPARE(archive.readAll(),savedWorkspace);archive.close();
        if(notes->property("visible").toBool())dismiss();
        QVERIFY(source.open(QIODevice::WriteOnly|QIODevice::Truncate));QCOMPARE(source.write(original),qint64(original.size()));source.close();
        reopen();QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openSavedReadingNote",Q_ARG(QVariant,id)));QTRY_COMPARE(current().value("id").toString(),id);
        QCOMPARE(current().value("content").toString(),revisedContent);QVERIFY(wholeDocument->property("enabled").toBool());
        QCOMPARE(server.requests.size(),1);dismiss();
    }

void ReaderChecks::commandCompletionAllowsDestructionFromItsNotifications_data() {
        QTest::addColumn<QString>("notification");for(const auto *name:{"pending","data","text","layout","error"})QTest::newRow(name)<<QString::fromLatin1(name);
    }

void ReaderChecks::commandCompletionAllowsDestructionFromItsNotifications() {
        QFETCH(QString,notification);QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("completion-lifetime.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));QPointer<ReaderController> reader=new ReaderController;reader->openFile(QUrl::fromLocalFile(path));QTRY_COMPARE(reader->pageCount(),1);QTRY_COMPARE(reader->pendingCommands(),0);const auto destroy=[&]{delete reader.data();};
        QString operation="links";QVariantMap arguments{{"page",0}};
        if(notification=="pending")connect(reader.data(),&ReaderController::commandsChanged,this,[&]{if(reader && !reader->pendingCommands())destroy();});
        else if(notification=="data")connect(reader.data(),&ReaderController::dataChanged,this,destroy);
        else if(notification=="text"){connect(reader.data(),&ReaderController::textPagesChanged,this,destroy);operation="text";}
        else if(notification=="layout"){connect(reader.data(),&ReaderController::documentChanged,this,destroy);operation="layout";arguments={{"mode","Continuous"},{"gap",8}};}
        else {connect(reader.data(),&ReaderController::errorChanged,this,destroy);operation="synthetic_completion_error";}
        reader->submit(operation,arguments);QTRY_VERIFY(reader.isNull());QTest::qWait(20);
    }

void ReaderChecks::commandCompletionDoesNotReplaceANewerReentrantPageRevision() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("nested-revision.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));ReaderController reader;reader.openFile(QUrl::fromLocalFile(path));QTRY_COMPARE(reader.pageCount(),1);QTRY_COMPARE(reader.pendingCommands(),0);const auto originalWidth=reader.pages().first().toMap().value("width").toDouble();bool nested=false,innerFinished=false;QString innerRevision;
        const QVariantMap rotate{{"operation",QVariantMap{{"Rotate",QVariantMap{{"pages",QVariantList{0}},{"quarter_turns",1}}}}}};
        const auto connection=connect(&reader,&ReaderController::commandsChanged,this,[&]{
            if(nested || reader.pendingCommands())return;nested=true;QEventLoop wait;
            const auto done=connect(&reader,&ReaderController::commandFinished,&wait,[&](quint64,const QString &operation,const QVariant &result,const QString &error){if(operation==QStringLiteral("page_stage")){innerFinished=error.isEmpty();innerRevision=result.toMap().value("info").toMap().value("revision").toString();wait.quit();}});
            reader.submit("page_stage",rotate);QTimer::singleShot(10000,&wait,&QEventLoop::quit);wait.exec();disconnect(done);
        });
        reader.submit("page_stage",rotate);QTRY_VERIFY(nested && innerFinished);QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,15000);disconnect(connection);QVERIFY(!innerRevision.isEmpty());QCOMPARE(reader.data().value("document_revision").toString(),innerRevision);QCOMPARE(reader.pages().first().toMap().value("width").toDouble(),originalWidth);reader.submit("document_discard");QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,15000);QVERIFY(!reader.hasUnsavedChanges());
    }

void ReaderChecks::commandCompletionDoesNotPublishAfterANotificationReopensTheDocument() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto first=scratch.filePath("completion-old.pdf"),second=scratch.filePath("completion-new.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",first));QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",second));ReaderController reader;reader.openFile(QUrl::fromLocalFile(first));QTRY_COMPARE(reader.pageCount(),1);QTRY_COMPARE(reader.pendingCommands(),0);QSignalSpy commands(&reader,&ReaderController::commandFinished);bool reopened=false;
        connect(&reader,&ReaderController::dataChanged,this,[&]{if(!reopened && reader.data().contains("links")){reopened=true;reader.openFile(QUrl::fromLocalFile(second));}});reader.submit("links",{{"page",0}});QTRY_VERIFY(reopened);QTRY_COMPARE(reader.pageCount(),3);QTRY_COMPARE(reader.pendingCommands(),0);for(const auto &event:commands)QVERIFY2(event[1].toString()!=QStringLiteral("links"),"The old completion must not be published after a synchronous document switch");QVERIFY(!reader.data().contains("links"));
    }

void ReaderChecks::readingScrollMemoryOwnsOnlySettledNativePresentation() {
        QTest::failOnWarning(QRegularExpression(".*(No such signal|No such slot|TypeError:|Binding loop|ReferenceError:).*"));
        ReaderController first, second; first.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/multipage.pdf"));
        second.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/multipage.pdf"));
        QTRY_COMPARE(first.pageCount(),3); QTRY_COMPARE(second.pageCount(),3);
        QQuickWindow window; window.resize(240,200); window.show();
        QQmlEngine engine; QQmlComponent component(&engine);
        component.setData("import QtQuick\nFlickable { width: 240; height: 200; contentWidth: 240; contentHeight: 2000; clip: true; Keys.onDownPressed: contentY += 20 }", QUrl("qrc:/scroll-memory-unit.qml"));
        QScopedPointer<QObject> object(component.create()); QVERIFY2(object,qPrintable(component.errorString()));
        auto *viewport=qobject_cast<QQuickItem *>(object.data()); QVERIFY(viewport); viewport->setParentItem(window.contentItem());
        auto memory=std::make_unique<ReadingScrollMemory>();
        const auto attach=[&] {memory->setReader(&first);memory->setViewport(viewport);memory->setKey("summary");memory->setActive(true);};
        attach(); QTest::qWait(10); QTRY_COMPARE(viewport->property("contentY").toDouble(),0.0);
        viewport->setProperty("contentY",420.0);QTest::qWait(10);
        memory->setKey("translation");QTRY_COMPARE(viewport->property("contentY").toDouble(),0.0);
        viewport->setProperty("contentY",170.0);QTest::qWait(10);
        memory->setKey("summary");QTRY_COMPARE(viewport->property("contentY").toDouble(),420.0);
        memory->setReader(&second);QTRY_COMPARE(viewport->property("contentY").toDouble(),0.0);
        viewport->setProperty("contentY",210.0);QTest::qWait(10);
        memory->setReader(&first);QTRY_COMPARE(viewport->property("contentY").toDouble(),420.0);
        memory.reset();viewport->setProperty("contentY",0.0);memory=std::make_unique<ReadingScrollMemory>();attach();
        QTRY_COMPARE(viewport->property("contentY").toDouble(),420.0);
        memory->setActive(false);viewport->setProperty("contentY",0.0);viewport->setProperty("contentHeight",200.0);
        memory->setReady(false);memory->setActive(true);QTest::qWait(110);QCOMPARE(viewport->property("contentY").toDouble(),0.0);
        viewport->setProperty("contentHeight",2000.0);memory->setReady(true);QTRY_COMPARE(viewport->property("contentY").toDouble(),420.0);
        memory->setActive(false);viewport->setProperty("contentY",0.0);viewport->setProperty("contentHeight",300.0);memory->setActive(true);
        QTRY_COMPARE(viewport->property("contentY").toDouble(),100.0);
        viewport->setProperty("contentHeight",2000.0);viewport->setProperty("contentY",420.0);QTest::qWait(10);
        memory->setActive(false);memory->setReady(false);viewport->setProperty("contentY",0.0);memory->setActive(true);
        memory->userIntent();viewport->setProperty("contentY",80.0);QTest::qWait(10);memory->setReady(true);
        QTest::qWait(110);QCOMPARE(viewport->property("contentY").toDouble(),80.0);
        memory->userIntent();viewport->setProperty("contentY",120.0);memory->setReady(false);memory->completeUserScroll();memory->setReady(true);
        QTest::qWait(20);QCOMPARE(viewport->property("contentY").toDouble(),120.0);
        memory->userIntent();memory->setReader(&second);viewport->setProperty("contentY",75.0);memory->completeUserScroll();QTRY_COMPARE(viewport->property("contentY").toDouble(),210.0);
        memory->setReader(&first);QTRY_COMPARE(viewport->property("contentY").toDouble(),120.0);
        viewport->setProperty("contentY",420.0);QTest::qWait(10);
        memory->setActive(false);viewport->setProperty("contentHeight",300.0);viewport->setProperty("contentY",0.0);memory->setActive(true);
        memory->userIntent();viewport->setProperty("contentY",30.0);QTest::qWait(110);QCOMPARE(viewport->property("contentY").toDouble(),30.0);
        window.requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),&window);viewport->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(viewport->hasActiveFocus());
        memory->setActive(false);memory->setReady(false);viewport->setProperty("contentY",0.0);memory->setActive(true);
        QTest::keyClick(&window,Qt::Key_Down);QTest::qWait(10);memory->setReady(true);QTest::qWait(110);QCOMPARE(viewport->property("contentY").toDouble(),20.0);
        viewport->setProperty("contentHeight",2000.0);viewport->setProperty("contentY",30.0);QTest::qWait(10);
        memory->setKey("translation");QTRY_COMPARE(viewport->property("contentY").toDouble(),170.0);
        memory->setKey("summary");QTRY_COMPARE(viewport->property("contentY").toDouble(),30.0);
        memory->setActive(false);viewport->setProperty("contentY",0.0);
        NativeScrollSignalAction mutation;
        const auto signal=QObject::connect(viewport,SIGNAL(contentYChanged()),&mutation,SLOT(trigger()));QVERIFY(signal);
        bool rekeyed=false;
        mutation.callback=[&] { if (!rekeyed && viewport->property("contentY").toDouble()==30.0) {rekeyed=true;memory->setKey("reentrant-note");} };
        memory->setActive(true);QTRY_VERIFY(rekeyed);QTRY_COMPARE(viewport->property("contentY").toDouble(),0.0);
        mutation.callback={};memory->setKey("summary");QTRY_COMPARE(viewport->property("contentY").toDouble(),30.0);
        memory->setActive(false);viewport->setProperty("contentY",0.0);QPointer<ReadingScrollMemory> guard(memory.get());
        mutation.callback=[&] { if (viewport->property("contentY").toDouble()==30.0) memory.reset(); };
        memory->setActive(true);QTRY_VERIFY(guard.isNull());mutation.callback={};QObject::disconnect(signal);
        memory=std::make_unique<ReadingScrollMemory>();attach();QTRY_COMPARE(viewport->property("contentY").toDouble(),30.0);
        memory->setKey("translation");QTRY_COMPARE(viewport->property("contentY").toDouble(),170.0);
        memory->resetPosition(&first,first.documentGeneration(),"translation-selection");memory->setKey("translation-selection");QTRY_COMPARE(viewport->property("contentY").toDouble(),0.0);
        memory->setKey("translation");QTRY_COMPARE(viewport->property("contentY").toDouble(),170.0);
        memory->resetPosition(&second,second.documentGeneration(),"translation");
        memory->setKey("summary");QTRY_COMPARE(viewport->property("contentY").toDouble(),30.0);memory->setKey("translation");QTRY_COMPARE(viewport->property("contentY").toDouble(),170.0);
        const auto generation=first.documentGeneration();first.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/multipage.pdf"));
        QTRY_VERIFY(first.documentGeneration()!=generation);QTRY_COMPARE(first.pageCount(),3);QTRY_COMPARE(viewport->property("contentY").toDouble(),0.0);
        memory.reset();
        QCOMPARE(first.pendingCommands(),0);QCOMPARE(second.pendingCommands(),0);
    }

void ReaderChecks::readingScrollMemoryHandlesNativeListOriginsAndHeaders() {
        ReaderController reader;reader.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/multipage.pdf"));QTRY_COMPARE(reader.pageCount(),3);
        QQuickWindow window;window.resize(240,200);window.show();QQmlEngine engine;QQmlComponent component(&engine);
        component.setData(R"QML(import QtQuick
ListView {
 width: 240; height: 200; model: 100; clip: true
 header: Rectangle { width: 240; height: 80 }
 delegate: Rectangle { required property int index; width: 240; height: 30 + (index % 3) * 10 }
})QML",QUrl("qrc:/scroll-memory-list.qml"));
        QScopedPointer<QObject> object(component.create());QVERIFY2(object,qPrintable(component.errorString()));
        auto *view=qobject_cast<QQuickItem *>(object.data());QVERIFY(view);view->setParentItem(window.contentItem());
        QVERIFY(QMetaObject::invokeMethod(view,"forceLayout"));QTest::qWait(30);
        QVERIFY(QMetaObject::invokeMethod(view,"positionViewAtBeginning"));QTest::qWait(10);
        const auto beginning=view->property("contentY").toDouble();
        qInfo()<<"scroll-memory ListView initial contentY/originY"<<beginning<<view->property("originY").toDouble();
        ReadingScrollMemory memory;memory.setReader(&reader);memory.setViewport(view);memory.setKey("translation");memory.setActive(true);
        QTest::qWait(30);QCOMPARE(view->property("contentY").toDouble(),beginning);
        view->setProperty("contentY",view->property("originY").toDouble()+600.0);QTest::qWait(30);
        const auto offset=view->property("contentY").toDouble()-view->property("originY").toDouble();
        memory.setKey("notes");QTRY_COMPARE(view->property("contentY").toDouble(),view->property("originY").toDouble());
        memory.setKey("translation");QTRY_VERIFY2(qAbs(view->property("contentY").toDouble()-view->property("originY").toDouble()-offset)<.5,qPrintable(QString("Expected offset %1, contentY %2, originY %3").arg(offset).arg(view->property("contentY").toDouble()).arg(view->property("originY").toDouble())));
    }

void ReaderChecks::readingTaskScrollPositionsFollowTheDocumentWithoutRequests_data() {
        QTest::addColumn<QString>("theme");QTest::newRow("light")<<QString("light");QTest::newRow("dark")<<QString("dark");
    }

void ReaderChecks::readingTaskScrollPositionsFollowTheDocumentWithoutRequests() {
        QFETCH(QString,theme);ReadingPreferenceGuard preferences;
        QTest::failOnWarning(QRegularExpression(".*(No such signal|No such slot|TypeError:|Binding loop|ReferenceError:|Unable to assign).*"));
        MockChatServer server;QVERIFY(server.listen());QString response="## Overview\n\n";
        for(int index=0;index<90;++index)response+=QString("Synthetic paragraph %1 keeps the original answer and reviewed sources unchanged. [p.1]\n\n").arg(index);
        for(const auto &name:{QString("FIRST"),QString("SECOND")})server.responses.append({{MockChatServer::delta({{"content",name+"\n\n"+response}}),QByteArray("data: [DONE]\n\n")},6,200});
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto firstPath=scratch.filePath("scroll-first.pdf"),secondPath=scratch.filePath("scroll-second.pdf");
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",firstPath));QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",secondPath));
        NativeCorpus::Viewer viewer;auto *window=viewer.window;QVERIFY(window);window->resize(1000,780);readerSurfaceForTest(window)->setProperty("appearance",theme);
        auto &workspace=viewer.workspace;workspace.openFile(QUrl::fromLocalFile(firstPath));auto *first=workspace.activeReader();QTRY_COMPARE(first->pageCount(),1);QTRY_COMPARE(first->pendingCommands(),0);
        readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic-scroll-memory"}});
        QList<QByteArray> wires;
        const auto send=[&](ReaderController *reader,int count) {
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,"summary")));
            auto *panel=window->findChild<QObject *>("aiPanel");QVERIFY(panel);QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_COMPARE(reader->pendingCommands(),0);
            const auto plan=reader->aiState().value("plan").toMap();QVERIFY(!plan.isEmpty());QCOMPARE(plan.value("parts").toList().size(),1);
            wires.append(plan.value("parts").toList().first().toMap().value("wire_body").toString().toUtf8());
            QVERIFY(reader->startAi("local",plan));QTRY_VERIFY(!reader->aiState().value("running").toBool());QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(server.requests.size(),count);
        };
        const auto viewport=[&]() -> QQuickItem * {
            auto *task=visualItem(window->contentItem(),"aiSummaryTaskScroll");
            return task ? task->property("contentItem").value<QQuickItem *>() : nullptr;
        };
        const auto ready=[&] {auto *task=visualItem(window->contentItem(),"aiSummaryTaskScroll");return task && task->property("memoryReady").toBool() && viewport() && viewport()->property("contentHeight").toDouble()>viewport()->height()+900;};
        const auto offset=[&] {return viewport()->property("contentY").toDouble()-viewport()->property("originY").toDouble();};
        const auto wheel=[&](int delta) {
            auto *target=viewport();QVERIFY(target);window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);
            const auto point=target->mapToScene(QPointF(target->width()/2,target->height()/2));
            QTest::mouseMove(window,point.toPoint());
            QWheelEvent event(point,window->mapToGlobal(point.toPoint()),QPoint(),QPoint(0,delta),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
            QCoreApplication::sendEvent(window,&event);
        };
        send(first,1);QTRY_VERIFY(ready());QTest::qWait(20);wheel(-960);QTRY_VERIFY(offset()>100);QTest::qWait(20);const auto firstOffset=offset();
        QPointer<QQuickItem> originalTask=visualItem(window->contentItem(),"aiSummaryTaskScroll");
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,"translation")));QTRY_VERIFY(originalTask.isNull());
        QTRY_VERIFY(visualItem(window->contentItem(),"aiTranslationTimeline"));QCOMPARE(server.requests.size(),1);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,"summary")));QTRY_VERIFY(ready());QTRY_VERIFY(qAbs(offset()-firstOffset)<1);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showAiPanel",Q_ARG(QVariant,false)));QTest::qWait(20);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showAiPanel",Q_ARG(QVariant,true)));QTRY_VERIFY(ready());QTRY_VERIFY(qAbs(offset()-firstOffset)<1);QCOMPARE(server.requests.size(),1);
        workspace.openFile(QUrl::fromLocalFile(secondPath));auto *second=workspace.activeReader();QVERIFY(second!=first);QTRY_COMPARE(second->pageCount(),1);QTRY_COMPARE(second->pendingCommands(),0);
        send(second,2);QTRY_VERIFY(ready());QTest::qWait(20);QVERIFY(offset()<1);wheel(-480);QVERIFY(offset()>50);const auto secondOffset=offset()+40;
        viewport()->setProperty("contentY",viewport()->property("originY").toDouble()+secondOffset);
        // A caret/scrollbar can move before the zero-timer sampler. Replace
        // metadata immediately and require that exact native point to survive.
        auto *refreshingTask=visualItem(window->contentItem(),"aiSummaryTaskScroll");QVERIFY(refreshingTask);
        QVERIFY(QMetaObject::invokeMethod(refreshingTask,"refreshMetadata"));QTRY_VERIFY(ready());QTRY_VERIFY(qAbs(offset()-secondOffset)<1);
        QVERIFY(qAbs(secondOffset-firstOffset)>20);
        qInfo()<<"scroll-memory captured first/second"<<firstOffset<<secondOffset<<reinterpret_cast<quintptr>(first)<<reinterpret_cast<quintptr>(second);
        workspace.selectTab(0);QCOMPARE(workspace.activeReader(),first);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,"summary")));QTRY_VERIFY(ready());QTRY_VERIFY(qAbs(offset()-firstOffset)<1);
        const auto evidence=qEnvironmentVariable("LYRA_READER_AI_REFERENCE_EVIDENCE");if(!evidence.isEmpty())QVERIFY(window->grabWindow().save(evidence+"-scroll-first-"+theme+".png"));
        workspace.selectTab(1);QCOMPARE(workspace.activeReader(),second);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,"summary")));QTRY_VERIFY(ready());QTRY_VERIFY2(qAbs(offset()-secondOffset)<1,qPrintable(QString("Second expected %1 observed %2, extent %3").arg(secondOffset).arg(offset()).arg(viewport()->property("contentHeight").toDouble())));
        wheel(-120);const auto rapidOffset=offset();QVERIFY(rapidOffset>secondOffset);
        // A rapid tab switch must retain the completed wheel event even when
        // its deferred generic observer has not had an event-loop turn.
        workspace.selectTab(0);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,"summary")));QTRY_VERIFY(ready());
        workspace.selectTab(1);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,"summary")));QTRY_VERIFY(ready());QTRY_VERIFY(qAbs(offset()-rapidOffset)<1);
        QTest::qWait(120);QCOMPARE(server.requests.size(),2);
        for(int index=0;index<2;++index)QCOMPARE(server.requests[index].mid(server.requests[index].indexOf("\r\n\r\n")+4),wires[index]);
        QVERIFY(!first->hasUnsavedChanges() && !second->hasUnsavedChanges());
        if(!evidence.isEmpty())QVERIFY(window->grabWindow().save(evidence+"-scroll-second-"+theme+".png"));
    }

void ReaderChecks::readingMathSurvivesSummaryAndNoteHosts() {
    ReadingPreferenceGuard preferences;
    QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign).*"));
    QFile fixtures(root + "/tests/fixtures/native-math-parity.json");
    QVERIFY(fixtures.open(QIODevice::ReadOnly));
    QStringList expressions;
    for (const auto &row : QJsonDocument::fromJson(fixtures.readAll()).array()) {
        const auto id = row.toObject()["id"].toString();
        if (id == "roots" || id == "matrix-delimiters" || id == "long-line")
            expressions.append(row.toObject()["markdown"].toString());
    }
    QCOMPARE(expressions.size(), 3);
    const auto response = "## Overview\n\n" + expressions.join("\n\n");
    MockChatServer server;
    QVERIFY(server.listen());
    server.responses.append({{MockChatServer::delta({{"content", response}}), QByteArray("data: [DONE]\n\n")}, 5, 200});
    QTemporaryDir scratch;
    QVERIFY(scratch.isValid());
    const auto path = scratch.filePath("math.pdf");
    QVERIFY(QFile::copy(root + "/tests/fixtures/text-page.pdf", path));
    const auto previous = qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");
    const auto restore = qScopeGuard([&] {
        if (previous.isNull()) qunsetenv("LYRA_READER_DOCUMENT_CACHE_DIR");
        else qputenv("LYRA_READER_DOCUMENT_CACHE_DIR", previous);
    });
    qputenv("LYRA_READER_DOCUMENT_CACHE_DIR", scratch.filePath("cache").toUtf8());

    NativeCorpus::Viewer view;
    auto *window = view.window;
    QVERIFY(window);
    window->resize(1040, 720);
    window->requestActivate();
    QTRY_COMPARE(QGuiApplication::focusWindow(), window);
    auto *pane = readerSurfaceForTest(window);
    pane->setProperty("reduceMotion", true);
    view.workspace.openFile(QUrl::fromLocalFile(path));
    auto *reader = view.workspace.activeReader();
    QTRY_COMPARE(reader->pageCount(), 1);
    QTRY_COMPARE(reader->pendingCommands(), 0);
    pane->setProperty("aiSettings", QVariantMap{{"baseUrl", server.baseUrl()}, {"model", "synthetic"}});
    QVERIFY(QMetaObject::invokeMethod(pane, "openAiWorkspace", Q_ARG(QVariant, "summary")));
    auto *panel = window->findChild<QObject *>("aiPanel");
    QVERIFY(panel && QMetaObject::invokeMethod(panel, "prepare"));
    QTRY_COMPARE(reader->pendingCommands(), 0);
    const auto plan = reader->aiState().value("plan").toMap();
    QCOMPARE(plan.value("parts").toList().size(), 1);
    QVERIFY(server.requests.isEmpty());
    QVERIFY(reader->startAi("local", plan));
    QTRY_VERIFY(!reader->aiState().value("running").toBool());
    QTRY_COMPARE(reader->pendingCommands(), 0);
    QCOMPARE(server.requests.size(), 1);
    const auto expected = plan.value("parts").toList().first().toMap().value("wire_body").toString().toUtf8();
    const auto request = server.requests.first();
    QCOMPARE(request.mid(request.indexOf("\r\n\r\n") + 4), expected);
    const auto checkHost = [&](QObject *host, const QString &prefix, const QString &scrollName) {
        auto *scroll = host->findChild<QQuickItem *>(scrollName);
        QVERIFY(scroll && scroll->isVisible());
        auto *panelView = scroll->property("contentItem").value<QQuickItem *>();
        QVERIFY(panelView);
        const auto formulas = [&] {
            QList<QQuickItem *> controls;
            const auto visit = [&](auto &&self, QQuickItem *item) -> void {
                if (!item->isVisible()) return;
                if (item->property("textName").toString().startsWith(prefix)
                    && item->property("sourceText").isValid() && item->property("rendered").isValid())
                    controls.append(item);
                for (auto *child : item->childItems()) self(self, child);
            };
            visit(visit, panelView);
            return controls;
        };
        QTRY_COMPARE(formulas().size(), expressions.size());
        int index = 0;
        bool testedEnd = false;
        for (auto *formula : formulas()) {
            const auto source = formula->property("sourceText").toString();
            QVERIFY2(formula->property("rendered").toBool(), qPrintable(source));
            QCOMPARE("$$\n" + source + "\n$$", expressions.at(index++));
            const auto name = formula->property("textName").toString();
            auto *area = visualItem(formula, name);
            auto *viewport = visualItem(formula, name + "MathHorizontalViewport");
            QVERIFY(area && viewport && area->property("readOnly").toBool());
            QTRY_VERIFY(viewport->width() > 0 && viewport->height() > 0);
            auto *quick = area->property("textDocument").value<QQuickTextDocument *>();
            QVERIFY(quick && quick->textDocument());
            auto *document = quick->textDocument();
            QVERIFY(!document->toPlainText().isEmpty());
            if (!source.contains("x_{23}")) continue;
            const auto start = document->find("x0");
            QVERIFY(!start.isNull());
            QVERIFY(viewport->property("contentWidth").toDouble() > viewport->width() + 20);
            area->forceActiveFocus();
            QTRY_VERIFY(area->hasActiveFocus());
            area->setProperty("cursorPosition", start.selectionStart());
            QTest::keyClick(window, Qt::Key_End);
            QTRY_VERIFY(viewport->property("contentX").toDouble() > 0);
            const auto cursor = area->property("cursorRectangle").toRectF();
            const auto end = area->mapToItem(viewport, cursor.center());
            QVERIFY(end.x() >= 0 && end.x() <= viewport->width() + 1);
            // The horizontal viewport may scroll correctly while its entire
            // row is clipped by the outer summary or note scroll view.
            const auto evidence = qEnvironmentVariable("LYRA_READER_AI_REFERENCE_EVIDENCE");
            if (!evidence.isEmpty()) {
                QTest::qWait(80);
                qInfo() << host->objectName() << panelView->boundingRect() << area->mapToItem(panelView, cursor.center());
                QVERIFY(window->grabWindow().save(evidence + "-" + host->objectName() + "-math-end.png"));
            }
            QTRY_VERIFY_WITH_TIMEOUT(panelView->boundingRect().contains(area->mapToItem(panelView, cursor.center())), 3000);
            QTest::keyClick(window, Qt::Key_Home);
            QTRY_COMPARE(viewport->property("contentX").toDouble(), 0.);
            testedEnd = true;
        }
        QVERIFY(testedEnd);
    };
    checkHost(panel, "aiAnswerText", "aiSummaryTaskScroll");
    if (QTest::currentTestFailed()) return;
    auto *keep = window->findChild<QObject *>("keepAiSummaryNote");
    QVERIFY(keep);
    QTRY_VERIFY(keep->property("visible").toBool() && keep->property("enabled").toBool());
    QVERIFY(QMetaObject::invokeMethod(keep, "clicked"));
    QTRY_VERIFY(!panel->property("lastKeptNoteId").toString().isEmpty());
    const auto id = panel->property("lastKeptNoteId");
    QVERIFY(QMetaObject::invokeMethod(pane, "openSavedReadingNote", Q_ARG(QVariant, id)));
    auto *notes = window->findChild<QObject *>("aiReadingNotes");
    QVERIFY(notes);
    QTRY_COMPARE(notes->property("note").toMap().value("content").toString(), response);
    checkHost(notes, "aiReadingNoteContent", "aiReadingNoteDetailScroll");
    if (QTest::currentTestFailed()) return;
    QVERIFY(QMetaObject::invokeMethod(notes, "close"));
    QTRY_VERIFY(!notes->property("visible").toBool());
    QVERIFY(QMetaObject::invokeMethod(pane, "openReadingNotes"));
    auto *sidebar = visualItem(window->contentItem(), "readingNotesSidebar");
    QVERIFY(sidebar);
    QQuickItem *row = nullptr;
    QTRY_VERIFY((row = visualItem(sidebar, "aiReadingNoteRow0")) && row->isVisible());
    QVERIFY(QMetaObject::invokeMethod(row, "clicked"));
    QTRY_COMPARE(sidebar->property("note").toMap().value("content").toString(), response);
    checkHost(sidebar, "aiReadingNoteContent", "aiReadingNoteDetailScroll");
    QCOMPARE(server.requests.size(), 1);
}

void ReaderChecks::macInteropMathCapturesAndCopy() {
        const auto input=qEnvironmentVariable("LYRA_READER_MAC_ACCEPTANCE_INPUT");
        QTemporaryDir temporaryOutput;QVERIFY(temporaryOutput.isValid());
        const auto requestedOutput=qEnvironmentVariable("LYRA_READER_MAC_ACCEPTANCE_OUTPUT");
        const auto directory=requestedOutput.isEmpty()?temporaryOutput.path():requestedOutput;
        // These project-generated synthetic Mac cases are also mandatory in CI.
        // An explicit external input is never silently replaced by the fixture.
        QFile casesFile(input.isEmpty()?root+"/tests/fixtures/native-math-parity.json":input+"/MAC-04/cases.json");QVERIFY(casesFile.open(QIODevice::ReadOnly));QVERIFY(casesFile.size()<1024*1024);
        QJsonParseError error;const auto cases=QJsonDocument::fromJson(casesFile.readAll(),&error);QCOMPARE(error.error,QJsonParseError::NoError);QVERIFY(cases.isArray());
        QVERIFY(QDir().mkpath(directory+"/MAC-04"));
        RecordingClipboardWorkspace workspace;QQmlApplicationEngine engine;
        engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());
        engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
        const auto close=qScopeGuard([&]{window->close();});window->resize(1200,900);
        window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);
        QQmlComponent component(&engine);component.setData(R"(import QtQuick
import QtQuick.Controls
import "qrc:/qml"
Rectangle {
    id: root
    required property var app
    property var resultValue
    property alias result: result
    color: app.colors.panelBg
    height: result.implicitHeight + 1
    AiResult {
        id: result
        width: parent.width
        app: root.app; value: root.resultValue
        answerName: "macInteropMath"
        inlineConversation: true; showActions: false; showSources: false
    }
})",QUrl());
        QJsonArray rows;
        for(const auto &value:cases.array())for(const int width:{320,720})for(const auto &theme:{QString("light"),QString("dark")})for(const auto &role:{QString("answer"),QString("notes")}) {
            const auto item=value.toObject();const auto id=item["id"].toString(),markdown=item["markdown"].toString();
            QVERIFY(!id.isEmpty() && !id.contains('/') && markdown.size()<128*1024);
            readerSurfaceForTest(window)->setProperty("appearance",theme);
            QScopedPointer<QObject> object(component.createWithInitialProperties({{"app",QVariant::fromValue(readerSurfaceForTest(window))},{"resultValue",QVariantMap{{"output",markdown}}}}));QVERIFY2(object,qPrintable(component.errorString()));
            auto *card=qobject_cast<QQuickItem *>(object.data());QVERIFY(card);card->setParentItem(window->contentItem());card->setX(20);card->setY(140);card->setWidth(width);card->setZ(100);
            QTRY_VERIFY(card->height()>1 && card->height()<1000);auto *result=card->property("result").value<QObject *>();QVERIFY(result);
            QTest::qWait(40);const auto image=card->grabToImage(QSize(width*2,qCeil(card->height()*2)));QVERIFY(image);QSignalSpy ready(image.data(),&QQuickItemGrabResult::ready);QTRY_VERIFY(!image->image().isNull());
            const auto name=QString("%1-%2-%3-%4.png").arg(id).arg(width).arg(theme,role);QVERIFY(image->saveToFile(directory+"/MAC-04/"+name));
            if (id == "roots") {
                // The recorded 2x image must contain two separate horizontal
                // rules. The enclosing rule must clear the raised cube index.
                const auto capture = image->image();
                const int paper = qGray(capture.pixel(0, 0));
                QList<int> lengths;
                int outer = -1;
                for (int y = 0; y < capture.height(); ++y) {
                    int length = 0, longest = 0;
                    for (int x = 0; x < capture.width(); ++x) {
                        if (qAbs(qGray(capture.pixel(x, y)) - paper) > 60) ++length;
                        else length = 0;
                        longest = qMax(longest, length);
                    }
                    lengths.append(longest);
                    if (longest >= 70) outer = y;
                }
                QVERIFY(outer > 0 && outer + 14 < lengths.size());
                int inner = -1;
                for (int y = outer + 1; y <= outer + 14; ++y) {
                    if (lengths[y] >= 14) { inner = y; break; }
                }
                QVERIFY(inner >= outer + 6);
                for (int y = outer + 1; y < inner; ++y) QVERIFY(lengths[y] < 6);
            }
            QJsonArray controls;QQuickItem *longArea=nullptr;int longStart=0;
            const auto gather=[&](auto &&self,QQuickItem *root)->void {
                if(auto *quick=root->property("textDocument").value<QQuickTextDocument *>();quick && quick->textDocument()) {
                    auto *document=quick->textDocument();const auto text=document->toPlainText();
                    if(!text.isEmpty() && id!="malformed-fallback")QVERIFY2(!text.contains("Could not render this expression"),qPrintable(id));
                    if(id=="long-line" && !text.isEmpty()) {
                        longArea=root;
                        const auto found=document->find("x0");QVERIFY(!found.isNull());
                        longStart=found.selectionStart();const auto block=found.block();QVERIFY(block.text().contains("x23"));
                        // The display wrapper deliberately has leading/trailing
                        // soft breaks. All mathematical atoms must occupy the
                        // same content line, including both digits of a subscript.
                        const auto baseline=block.layout()->lineForTextPosition(longStart-block.position()).lineNumber();
                        int next=longStart;
                        for(int index=0;index<24;++index) {
                            const auto atom=document->find("x"+QString::number(index),next);QVERIFY(!atom.isNull());
                            QCOMPARE(atom.block(),block);
                            QCOMPARE(block.layout()->lineForTextPosition(atom.selectionStart()-block.position()).lineNumber(),baseline);
                            QCOMPARE(block.layout()->lineForTextPosition(atom.selectionEnd()-1-block.position()).lineNumber(),baseline);
                            next=atom.selectionEnd()+1;
                        }
                    }
                    if(id=="matrix-delimiters" && !text.isEmpty()) {
                        const auto body=nativeMathGlyphInk(document,"a").united(nativeMathGlyphInk(document,"b")).united(nativeMathGlyphInk(document,"c")).united(nativeMathGlyphInk(document,"d"));
                        const auto squareBody=nativeMathGlyphInk(document,"1").united(nativeMathGlyphInk(document,"0")).united(nativeMathGlyphInk(document,"1",document->find("1").selectionEnd()));
                        for(const auto &glyph:{QString("("),QString(")"),QString("["),QString("]")}) {
                            const auto mark=nativeMathGlyphInk(document,glyph),content=glyph=="("||glyph==")"?body:squareBody;
                            QVERIFY(!mark.isEmpty() && !content.isEmpty());
                            QVERIFY2(mark.top()<=content.top()+1 && mark.bottom()>=content.bottom()-1,qPrintable(QString("%1 bracket [%2,%3] does not cover body [%4,%5]").arg(glyph).arg(mark.top()).arg(mark.bottom()).arg(content.top()).arg(content.bottom())));
                        }
                        QVERIFY(nativeMathGlyphInk(document,"(").right()<body.left());QVERIFY(body.right()<nativeMathGlyphInk(document,")").left());
                        QVERIFY(nativeMathGlyphInk(document,")").right()<nativeMathGlyphInk(document,"+").left());QVERIFY(nativeMathGlyphInk(document,"+").right()<nativeMathGlyphInk(document,"[").left());
                        QVERIFY(qAbs(body.center().y()-squareBody.center().y())<10);
                    }
                    const auto before=text;root->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(root->hasActiveFocus());QTest::keyClick(window,Qt::Key_A,Qt::ControlModifier);QTest::keyClick(window,Qt::Key_C,Qt::ControlModifier);QTest::qWait(1);
                    const auto copied=QGuiApplication::clipboard()->text();QTest::keyClick(window,Qt::Key_Z);const bool readonly=document->toPlainText()==before;
                    if (!text.isEmpty() && id == "roots") {
                        QCOMPARE(copied, QStringLiteral("\\sqrt{x^2+\\sqrt[3]{y}}"));
                        const auto *mime = QGuiApplication::clipboard()->mimeData();
                        QVERIFY(mime && mime->hasHtml());
                        QTextDocument pasted;
                        pasted.setHtml(mime->html());
                        QCOMPARE(pasted.find("3").charFormat().verticalAlignment(), QTextCharFormat::AlignSuperScript);
                        QCOMPARE(pasted.toPlainText().trimmed(), before.trimmed());
                        const auto hook = pasted.find(QStringLiteral("√"));
                        QVERIFY(!hook.isNull());
                        QVERIFY(hook.charFormat().foreground().color().alpha() != 0);
                        const auto x = document->find("x");
                        QVERIFY(!x.isNull());
                        QVERIFY(QMetaObject::invokeMethod(root, "select", Q_ARG(int, x.selectionStart()), Q_ARG(int, x.selectionEnd())));
                        QTest::keyClick(window, Qt::Key_C, Qt::ControlModifier);
                        QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("x"));
                    }
                    if (id == "greek-unicode-cjk" && text.startsWith(QStringLiteral("中文前文")))
                        QCOMPARE(copied, markdown.section("\n\n", 0, 0));
                    if (!text.isEmpty() && id == "inline-scripts") {
                        QCOMPARE(copied, markdown);
                        const auto atom = document->find("xi2");
                        QVERIFY(!atom.isNull());
                        const auto end = document->find("mc2").selectionEnd();
                        QVERIFY(end > atom.selectionStart());
                        QVERIFY(QMetaObject::invokeMethod(root, "select", Q_ARG(int, atom.selectionStart()), Q_ARG(int, end)));
                        QTest::keyClick(window, Qt::Key_C, Qt::ControlModifier);
                        QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("$x_i^2 + E=mc^2$"));
                    }
                    controls.append(QJsonObject{{"name",root->objectName()},{"text",text},{"clipboard",copied},{"copy_matches_plain",copied==text},{"readonly",readonly},{"width",root->width()},{"height",root->height()},{"document_width",document->size().width()},{"document_height",document->size().height()}});
                    QVERIFY(readonly);
                }
                for(auto *child:root->childItems())self(self,child);
            };gather(gather,card);
            QString endImage;
            if(id=="long-line") {
                QVERIFY(longArea);auto *view=visualItem(card,longArea->objectName()+"MathHorizontalViewport");QVERIFY(view);
                QVERIFY(view->property("contentWidth").toDouble()>view->width()+20);
                longArea->forceActiveFocus();longArea->setProperty("cursorPosition",longStart);QTest::keyClick(window,Qt::Key_Home);QTRY_COMPARE(view->property("contentX").toDouble(),0.0);
                QTest::keyClick(window,Qt::Key_End);QTRY_VERIFY(view->property("contentX").toDouble()>0);
                const auto cursor=longArea->property("cursorRectangle").toRectF();const auto visible=longArea->mapToItem(view,cursor.x(),cursor.y());
                QVERIFY(visible.x()>=-1 && visible.x()<=view->width()+1);
                endImage=QString("%1-%2-%3-%4-end.png").arg(id).arg(width).arg(theme,role);
                const auto ending=card->grabToImage(QSize(width*2,qCeil(card->height()*2)));QVERIFY(ending);QTRY_VERIFY(!ending->image().isNull());QVERIFY(ending->saveToFile(directory+"/MAC-04/"+endImage));
                QTest::keyClick(window,Qt::Key_Home);QTRY_COMPARE(view->property("contentX").toDouble(),0.0);
            }
            rows.append(QJsonObject{{"id",id},{"logical_width",width},{"theme",theme},{"host_role",role},{"component","production AiResult; same renderer and inlineConversation settings used by reading notes"},{"capture_scale",2},{"logical_height",card->height()},{"image",name},{"end_image",endImage},{"rendered",QJsonObject::fromVariantMap(result->property("rendered").toMap())},{"controls",controls}});
        }
        QFile report(directory+"/MAC-04/linux-math-results.json");QVERIFY(report.open(QIODevice::WriteOnly));report.write(QJsonDocument(QJsonObject{{"scope","offscreen/software production QML capture and Qt key-event copy; not real display or whole ReaderWindow focus/Orca"},{"captures",rows}}).toJson());
        QCOMPARE(rows.size(),cases.array().size()*8);
    }

void ReaderChecks::readingMarkdownKeepsNativeBlocksAndSafeInlineSemantics() {
        ReadingMarkdown formatter; ReaderController reader;
        const QVariantMap colours{{"accent", QColor("#88611B")}, {"separator", QColor("#C7BDAE")},
                                  {"raisedBg", QColor("#F7F4EF")}, {"textSecondary", QColor("#635B50")}, {"warningFg", QColor("#88611B")}};
        const QString source = QString::fromUtf8(
            "# Findings\r\n\r\nInline **bold**, *italic*, ~~removed~~, `code $x^2$`, 🧪 é 中文.\r\n"
            "Soft break  \r\nHard break. Money $5, then $x^2$. [p.1] [p.99]\r\n\r\n"
            "## Detail\r\n\r\n- first\r\n  - nested\r\n7) numbered\r\n\r\n"
            "> A quote with **strong**.\r\n\r\n```swift\r\nlet x = \"<img src=bad>\"\r\n$x^2$\r\n```\r\n\r\n"
            "| Name | Value |\r\n| --- | ---: |\r\n| alpha row | 1 |\r\n| beta row | 2 |\r\n\r\n"
            "$$\r\n\\frac{a}{b}\r\n$$\r\n\r\n"
            "[safe](https://example.invalid/a_(b)) ![remote](https://example.invalid/image) "
            "[unsafe](javascript:alert(1)) <b>literal HTML</b> <mailto:reader@example.invalid> "
            "[url formula](https://example.invalid/$x^2$) [outer [inner]](https://example.invalid/nested)\r\n");
        const auto render = [&](const QString &value) { return formatter.render(value, &reader, {1, 99}, 3, 14, colours); };
        const auto result = render(source); QVERIFY(!result.value("plain").toBool());
        const auto markup = result.value("text").toString();
        QVERIFY(!markup.contains("<img") && !markup.contains("href=\"javascript:") && !markup.contains("LYRA-MATH-"));
        QTextDocument document; document.setHtml(markup); const auto text = document.toPlainText();
        QVERIFY(!text.contains("# Findings") && !text.contains("## Detail") && !text.contains("```"));
        QCOMPARE(document.find("Findings").charFormat().font().pixelSize(), 17);
        QCOMPARE(document.find("Findings").charFormat().fontWeight(), QFont::Bold);
        QCOMPARE(document.find("Detail").charFormat().fontWeight(), QFont::Bold);
        QVERIFY(document.find("bold").charFormat().fontWeight() >= QFont::Bold);
        QVERIFY(document.find("italic").charFormat().fontItalic());
        QVERIFY(document.find("removed").charFormat().fontStrikeOut());
        QVERIFY(text.contains(QString::fromUtf8("🧪 é 中文")));
        QVERIFY(text.contains("Money $5, then x2"));
        QVERIFY(text.contains("code $x^2$") && text.contains("let x = \"<img src=bad>\""));
        QVERIFY(text.contains("•") && text.contains("◦") && text.contains("7."));
        QVERIFY(document.find("strong").currentTable());
        const auto *table = document.find("alpha row").currentTable();
        QVERIFY(table); QCOMPARE(table->rows(), 3); QCOMPARE(table->columns(), 2);
        QCOMPARE(table->cellAt(document.find("beta row")).row(), 2);
        QCOMPARE(document.find("[p.1]").charFormat().anchorHref(), QString("p.1"));
        QVERIFY(!document.find("[p.99]").charFormat().isAnchor());
        QCOMPARE(QUrl(document.find("safe").charFormat().anchorHref()), QUrl("https://example.invalid/a_(b)"));
        QVERIFY(!document.find("unsafe").charFormat().isAnchor());
        QCOMPARE(QUrl(document.find("url formula").charFormat().anchorHref()), QUrl("https://example.invalid/$x^2$"));
        QCOMPARE(QUrl(document.find("outer [inner]").charFormat().anchorHref()), QUrl("https://example.invalid/nested"));
        QVERIFY(document.find("reader@example.invalid").charFormat().isAnchor());
        QVERIFY(text.contains("<b>literal HTML</b>"));
        for (auto block = document.begin(); block.isValid(); block = block.next())
            for (auto part = block.begin(); !part.atEnd(); ++part)
                QVERIFY(!part.fragment().charFormat().isImageFormat());
        const QString streaming = "# Growing\n\n**unfinished emphasis\n\n```cpp\nconst auto html = \"<img>\";\n```\n\n$$\n\\frac{a}{b}\n$$";
        for (qsizetype length = 1; length <= streaming.size(); ++length) {
            const auto partial = render(streaming.left(length)); QVERIFY(!partial.value("plain").toBool());
            QTextDocument prefix; prefix.setHtml(partial.value("text").toString());
            QVERIFY2(!prefix.toPlainText().contains("$$") && !prefix.toPlainText().contains("```"), qPrintable(QString::number(length)));
            QVERIFY(!partial.value("text").toString().contains("LYRA-MATH-"));
        }
        const auto partial = render("**unfinished emphasis"); QTextDocument emphasis; emphasis.setHtml(partial.value("text").toString());
        QVERIFY(emphasis.find("unfinished").charFormat().fontWeight() >= QFont::Bold);
        QCOMPARE(render(source), result);
        const auto bounded = [&](const QString &value) { const auto fallback = render(value); QVERIFY(fallback.value("plain").toBool()); QCOMPARE(fallback.value("text").toString(), value); QVERIFY(!fallback.value("warning").toString().isEmpty()); };
        bounded(QString(128 * 1024 + 1, QLatin1Char('x')));
        bounded(QString(50000, QChar(0x4e2d)));
        bounded(QString(20, QLatin1Char('>')) + " nested quote");
        QString manyCells; for (int row = 0; row < 70; ++row) manyCells += QString("|x").repeated(70) + "|\n";
        bounded(manyCells);
        QElapsedTimer clock; clock.start();
        const auto large = render(QString(127000, QLatin1Char('x')));
        qInfo() << "native-markdown 127000-byte plain response format-ms" << clock.elapsed();
        QVERIFY(!large.value("plain").toBool());
        QVERIFY(large.value("text").toString().contains(QString(127000, QLatin1Char('x'))));
    }

void ReaderChecks::readingMarkdownKeepsFormulaContextsIndependent() {
        ReadingMarkdown formatter; ReaderController reader;
        const QVariantMap colours{{"accent", QColor("#88611B")}, {"separator", QColor("#C7BDAE")},
                                  {"raisedBg", QColor("#FFFDFA")}, {"textSecondary", QColor("#635B50")}, {"warningFg", QColor("#88611B")}};
        const auto render = [&](const QString &source) { return formatter.render(source, &reader, {1}, 1, 13, colours); };
        const auto value = render("An `unfinished inline code\n\n$x^2$ after code.");
        QVERIFY(!value.value("plain").toBool()); QTextDocument document; document.setHtml(value.value("text").toString());
        QVERIFY(document.toPlainText().contains("unfinished inline code"));
        QVERIFY(document.toPlainText().contains("x2 after code."));
        QVERIFY(!document.toPlainText().contains("$x^2$ after code."));
        QString many; for (int index = 0; index < 128; ++index) many += "A formula $x^2$ in a paragraph.\n\n";
        QElapsedTimer clock; clock.start(); const auto batch = render(many);
        qInfo() << "native-markdown 128 independent formula paragraphs format-ms" << clock.elapsed();
        QVERIFY(!batch.value("plain").toBool()); QTextDocument paragraphs; paragraphs.setHtml(batch.value("text").toString());
        QCOMPARE(paragraphs.toPlainText().count("x2"), 128);
    }

void ReaderChecks::readingMathKeepsBlockSourcesAndInlineFallbackMetadata() {
        ReadingMarkdown formatter;ReaderController reader;
        const QVariantMap colours{{"accent",QColor("#88611B")},{"separator",QColor("#C7BDAE")},
            {"raisedBg",QColor("#FFFDFA")},{"textSecondary",QColor("#635B50")},{"warningFg",QColor("#88611B")}};
        const QString source="Before \\(\\unsupported{é <img>}\\) after.\r\n\r\n$$\r\n  \\frac{\\alpha}{\\beta}  \r\n$$\r\n\r\n\\[\\unsupported{<img src=x>}\\]";
        const auto result=formatter.render(source,&reader,{},0,13,colours);QVERIFY(!result.value("plain").toBool());
        const auto blocks=result.value("blocks").toList();QCOMPARE(blocks.size(),3);
        QCOMPARE(blocks[1].toMap().value("kind").toString(),QString("math"));
        QCOMPARE(blocks[1].toMap().value("source").toString(),QString("\\frac{\\alpha}{\\beta}"));
        QCOMPARE(blocks[2].toMap().value("source").toString(),QString("\\unsupported{<img src=x>}"));
        QTextDocument document;document.setHtml(blocks.first().toMap().value("text").toString());
        const auto bad=document.find("\\unsupported{é <img>}");QVERIFY(!bad.isNull());
        const auto format=bad.charFormat();QVERIFY(!format.toolTip().isEmpty());QVERIFY(format.anchorHref().isEmpty());
        QVERIFY(format.fontFamilies().toStringList().contains("monospace"));QCOMPARE(format.background().color(),QColor("#FFFDFA"));
        QVERIFY(!document.toPlainText().contains("\\("));QVERIFY(!document.toPlainText().contains("Could not render"));
        QVERIFY(document.toPlainText().contains(" after."));
        QVERIFY(!result.value("text").toString().contains("<img"));
        QTextDocument normal;normal.setHtml(blocks[1].toMap().value("text").toString());
        QVERIFY(!normal.toPlainText().contains("Could not render"));QVERIFY(!normal.toPlainText().contains("\\frac"));
        QTextDocument failed;failed.setHtml(blocks[2].toMap().value("text").toString());
        QVERIFY(failed.toPlainText().contains("Could not render"));QVERIFY(failed.toPlainText().contains("\\unsupported{<img src=x>}"));
    }

void ReaderChecks::readingMathSourceMenuAndInlineHintsUseNativeControls_data() {
        QTest::addColumn<bool>("dark");QTest::newRow("light")<<false;QTest::newRow("narrow-dark")<<true;
    }

void ReaderChecks::readingMathSourceMenuAndInlineHintsUseNativeControls() {
        QFETCH(bool,dark);QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign|Required property).*"));
        RecordingClipboardWorkspace workspace;QQmlApplicationEngine engine;
        engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());
        engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
        const auto close=qScopeGuard([&]{window->close();});const QSize size=dark?QSize(700,600):QSize(1200,820);window->setMaximumSize(size);window->resize(size);readerSurfaceForTest(window)->setProperty("appearance",dark?"dark":"light");
        QString source="Before \\(\\unsupported{a<é 中文>}\\) after.\n\n$$\n  \\frac{\\alpha}{\\beta}  \n$$\n\nBetween.\n\n\\[\\unsupported{<img src=x>}\\]";
        QQmlComponent component(&engine);component.setData(R"(import QtQuick
import QtQuick.Controls
import "qrc:/qml"
Rectangle {
    id: root
    required property var app
    property var resultValue
    color: app.colors.panelBg
    height: result.implicitHeight + 32
    AiResult {
        id: result
        x: 16; y: 16; width: parent.width - 32
        app: root.app; value: root.resultValue
        answerName: "nativeMathFixture"
        inlineConversation: true; showActions: false; showSources: false
    }
})",QUrl());
        QScopedPointer<QObject> object(component.createWithInitialProperties({{"app",QVariant::fromValue(readerSurfaceForTest(window))},{"resultValue",QVariantMap{{"output",source}}}}));
        QVERIFY2(object,qPrintable(component.errorString()));auto *card=qobject_cast<QQuickItem *>(object.data());QVERIFY(card);
        card->setParentItem(window->contentItem());card->setX(40);card->setY(140);card->setWidth(dark?360:500);card->setZ(100);
        QQuickItem *inlineArea=nullptr,*formula=nullptr,*failed=nullptr;
        QTRY_VERIFY((inlineArea=visualItem(card,"nativeMathFixture")));QTRY_VERIFY((formula=visualItem(card,"nativeMathFixtureBlock1")));QTRY_VERIFY((failed=visualItem(card,"nativeMathFixtureBlock3")));
        auto *quick=inlineArea->property("textDocument").value<QQuickTextDocument *>();QVERIFY(quick && quick->textDocument());
        auto cursor=quick->textDocument()->find("\\unsupported{a<é 中文>}");QVERIFY(!cursor.isNull());
        ReadingTextGeometry geometry;QVERIFY(!geometry.toolTip(quick,cursor.selectionStart()).isEmpty());
        QVERIFY(geometry.toolTip(quick,-1).isEmpty());QVERIFY(geometry.toolTip(quick,quick->textDocument()->characterCount()).isEmpty());QVERIFY(geometry.toolTip(nullptr,0).isEmpty());
        QCOMPARE(formula->property("font").value<QFont>().pixelSize(),17);
        window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);inlineArea->forceActiveFocus();
        QTest::keyClick(window,Qt::Key_A,Qt::ControlModifier);QVERIFY(inlineArea->property("selectedText").toString().contains("\\unsupported"));
        QRectF hover;QVERIFY(QMetaObject::invokeMethod(inlineArea,"positionToRectangle",Q_RETURN_ARG(QRectF,hover),Q_ARG(int,cursor.selectionStart()+4)));
        QTest::mouseMove(window,QPoint(10,125),20);
        QTest::mouseMove(window,inlineArea->mapToScene(hover.center()+QPointF(2,0)).toPoint(),20);
        auto *tip=inlineArea->findChild<QObject *>("readingMathToolTip");QVERIFY(tip);QTRY_VERIFY_WITH_TIMEOUT(tip->property("visible").toBool(),2000);
        QCOMPARE(tip->property("text").toString(),geometry.toolTip(quick,cursor.selectionStart()));
        const auto evidence=qEnvironmentVariable("LYRA_READER_AI_REFERENCE_EVIDENCE");
        if(!evidence.isEmpty())QVERIFY(window->grabWindow().save(evidence+(dark?"-math-hint-dark.png":"-math-hint-light.png")));
        source.replace("\\(\\unsupported{a<é 中文>}\\)", "🙂 $x_i$ and \\(x^i\\) plus **bold**");
        card->setProperty("resultValue",QVariantMap{{"output",source}});
        QTRY_COMPARE(quick->textDocument()->toPlainText(), QStringLiteral("Before 🙂 xi and xi plus bold after."));
        inlineArea->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_A, Qt::ControlModifier);
        QTest::keyClick(window, Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("Before 🙂 $x_i$ and \\(x^i\\) plus bold after."));
        const auto first = quick->textDocument()->find("xi");
        QVERIFY(!first.isNull());
        const auto second = quick->textDocument()->find("xi", first.selectionEnd());
        QVERIFY(!second.isNull());
        QVERIFY(QMetaObject::invokeMethod(inlineArea, "select", Q_ARG(int, first.selectionStart() + 1),
                                          Q_ARG(int, second.selectionEnd())));
        QTest::keyClick(window, Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("i and \\(x^i\\)"));
        QTRY_VERIFY(!tip->property("visible").toBool());
        formula=visualItem(card,"nativeMathFixtureBlock1");QVERIFY(formula);formula->forceActiveFocus();QTRY_VERIFY(formula->hasActiveFocus());QTest::keyClick(window,Qt::Key_Menu);
        const auto owned=[](QQuickItem *area,const QString &name)->QObject * {
            for(auto *parent=area;parent;parent=parent->parentItem())if(auto *object=parent->findChild<QObject *>(name))return object;
            return nullptr;
        };
        auto *menu=owned(formula,"nativeMathFixtureBlock1MathMenu");QVERIFY(menu);QTRY_VERIFY(menu->property("opened").toBool());
        source.replace("\\frac{\\alpha}{\\beta}","\\sqrt{z}");card->setProperty("resultValue",QVariantMap{{"output",source}});
        auto *copy=qobject_cast<QQuickItem *>(owned(formula,"nativeMathFixtureBlock1CopyMathSource"));QVERIFY(copy && copy->window());
        auto *menuWindow=copy->window();menuWindow->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),menuWindow);copy->forceActiveFocus();QTest::keyClick(menuWindow,Qt::Key_Return);
        QTRY_COMPARE(workspace.copies,1);QCOMPARE(workspace.copied,QString("\\frac{\\alpha}{\\beta}"));
        QTRY_VERIFY(!menu->property("visible").toBool());window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);
        formula->forceActiveFocus();QTest::keyClick(window,Qt::Key_Menu);QTRY_VERIFY(menu->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(copy,"triggered"));QCOMPARE(workspace.copied,QString("\\sqrt{z}"));QVERIFY(QMetaObject::invokeMethod(menu,"close"));
        failed=visualItem(card,"nativeMathFixtureBlock3");QVERIFY(failed);QTest::mouseClick(window,Qt::RightButton,Qt::NoModifier,failed->mapToScene(QPointF(8,8)).toPoint());
        auto *failureMenu=owned(failed,"nativeMathFixtureBlock3MathMenu");QVERIFY(failureMenu);QTRY_VERIFY(failureMenu->property("opened").toBool());
        auto *failureCopy=owned(failed,"nativeMathFixtureBlock3CopyMathSource");QVERIFY(failureCopy);QVERIFY(QMetaObject::invokeMethod(failureCopy,"triggered"));
        QCOMPARE(workspace.copied,QString("\\unsupported{<img src=x>}"));QCOMPARE(workspace.copies,3);QVERIFY(QMetaObject::invokeMethod(failureMenu,"close"));
        if(!evidence.isEmpty())QVERIFY(window->grabWindow().save(evidence+(dark?"-math-source-dark.png":"-math-source-light.png")));
        QVERIFY(!workspace.activeReader()->hasUnsavedChanges());
    }

void ReaderChecks::readingMarkdownPlansBoundedNativeCodeBlocks() {
        ReadingMarkdown formatter; ReaderController reader;
        const QVariantMap colours{{"accent", QColor("#88611B")}, {"separator", QColor("#C7BDAE")},
            {"raisedBg", QColor("#FFFDFA")}, {"textSecondary", QColor("#635B50")}, {"warningFg", QColor("#88611B")}};
        const QString source = "Before $x^2$ [p.1].\r\n\r\n```cpp\r\n  literal <img src=x> $5$\r\n```\r\n\r\n"
            "> Quote\r\n> ~~~text\r\n> quoted_code\r\n> ~~~\r\n\r\nAfter.";
        const auto render = [&](const QString &text) { return formatter.render(text, &reader, {1}, 1, 13, colours); };
        const auto result = render(source); QVERIFY(!result.value("plain").toBool());
        const auto blocks = result.value("blocks").toList(); QVERIFY(!blocks.isEmpty());
        int codes = 0, quotes = 0; QString prose;
        const std::function<void(const QVariantList &)> inspect = [&](const QVariantList &nodes) {
            for (const auto &node : nodes) {
                const auto item = node.toMap(); const auto kind = item.value("kind").toString();
                if (kind == "code") {
                    ++codes;
                    if (item.value("language") == "cpp") QCOMPARE(item.value("text").toString(), QString("  literal <img src=x> $5$"));
                    else QCOMPARE(item.value("text").toString(), QString("quoted_code"));
                } else if (kind == "quote") { ++quotes; inspect(item.value("children").toList()); }
                else { QCOMPARE(kind, QString("prose")); QVERIFY(!item.value("text").toString().contains("LYRA-MATH-")); prose += item.value("text").toString(); }
            }
        };
        inspect(blocks); QCOMPARE(codes, 2); QCOMPARE(quotes, 1);
        QTextDocument document; document.setHtml(prose); QVERIFY(document.toPlainText().contains("x2"));
        QCOMPARE(document.find("[p.1]").charFormat().anchorHref(), QString("p.1"));
        QVERIFY(render("Ordinary prose only.").value("blocks").toList().isEmpty());
        QString many; for (int index = 0; index < 260; ++index) many += "Paragraph\n\n```\ncode\n```\n\n";
        const auto limited = render(many); QVERIFY(limited.value("plain").toBool()); QCOMPARE(limited.value("text").toString(), many);
        QElapsedTimer clock; clock.start();
        const auto paragraphs = render(QString("text\n\n").repeated(5000) + "```\ncode\n```");
        qInfo() << "native-code 5000 coalesced paragraphs format-ms" << clock.elapsed();
        QVERIFY(!paragraphs.value("plain").toBool()); QCOMPARE(paragraphs.value("blocks").toList().size(), 2);
    }

void ReaderChecks::readingMarkdownTablesExposeNativeCellsWithinTheSharedBudget() {
        ReadingMarkdown formatter; ReaderController reader;
        const QVariantMap colours{{"accent", QColor("#88611B")}, {"separator", QColor("#C7BDAE")},
            {"raisedBg", QColor("#FFFDFA")}, {"textSecondary", QColor("#635B50")}, {"warningFg", QColor("#88611B")}};
        const auto render = [&](const QString &text) { return formatter.render(text, &reader, {1}, 1, 13, colours); };
        const auto result = render("| A | B | C |\n| :--- | :---: | ---: |\n| $x^2$ [p.1] | <b>literal</b> | 7 |\n| short | tail |\n");
        QVERIFY(!result.value("plain").toBool()); const auto blocks = result.value("blocks").toList(); QCOMPARE(blocks.size(), 1);
        const auto table = blocks.first().toMap(); QCOMPARE(table.value("kind").toString(), QString("table")); QCOMPARE(table.value("columns").toInt(), 3);
        const auto rows = table.value("rows").toList(); QCOMPARE(rows.size(), 3);
        const auto cells = rows[1].toList(); QCOMPARE(cells.size(), 3);
        QCOMPARE(cells[0].toMap().value("alignment").toString(), QString("left"));
        QCOMPARE(cells[1].toMap().value("alignment").toString(), QString("center"));
        QCOMPARE(cells[2].toMap().value("alignment").toString(), QString("right"));
        QTextDocument first; first.setHtml(cells[0].toMap().value("text").toString());
        QVERIFY(first.toPlainText().contains("x2")); QCOMPARE(first.find("[p.1]").charFormat().anchorHref(), QString("p.1"));
        QTextDocument literal; literal.setHtml(cells[1].toMap().value("text").toString()); QCOMPARE(literal.toPlainText(), QString("<b>literal</b>"));
        QTextDocument padded; padded.setHtml(rows[2].toList()[2].toMap().value("text").toString()); QVERIFY(padded.toPlainText().isEmpty());
        QVERIFY(render("|").value("blocks").toList().isEmpty());
        const auto many = (QString("|x").repeated(32) + "|\n").repeated(17);
        const auto fallback = render(many); QVERIFY(fallback.value("plain").toBool()); QCOMPARE(fallback.value("text").toString(), many);
        QVERIFY(!fallback.value("warning").toString().isEmpty()); QVERIFY(fallback.value("blocks").toList().isEmpty());
        const auto row = QString("|x").repeated(16) + "|\n";
        QVERIFY(!render(row.repeated(8)).value("plain").toBool());
        // Budget includes the intrinsic-measurement document, not just the
        // selectable cell, before any Qt model/control allocation.
        QVERIFY(render(row.repeated(16)).value("plain").toBool());
    }

void ReaderChecks::readingMathFallbackExplainsOnlyUnrenderedDisplayExpressions() {
        ReadingMarkdown formatter; ReaderController reader;
        const QVariantMap colours{{"accent", QColor("#88611B")}, {"separator", QColor("#C7BDAE")},
            {"raisedBg", QColor("#FFFDFA")}, {"textSecondary", QColor("#635B50")}, {"warningFg", QColor("#88611B")}};
        const QString source = "$$\n\\unsupported{<img src=x>}\n$$\n\n$$\nx^2\n$$\n\n"
            "```latex\n\\unsupported{literal code}\n```\n\nInline \\(\\unsupported{inline}\\), money $5.";
        const auto render = [&](const QString &text, ReaderController *owner) { return formatter.render(text, owner, {}, 1, 13, colours); };
        const auto result = render(source, &reader); QVERIFY(!result.value("plain").toBool());
        QTextDocument document; document.setHtml(result.value("text").toString());
        const auto text = document.toPlainText(); const QString warning = "Could not render this expression.";
        QCOMPARE(text.count(warning), 1);
        QVERIFY(text.contains("\\unsupported{<img src=x>}") && text.contains("x2"));
        QVERIFY(text.contains("\\unsupported{literal code}") && text.contains("\\unsupported{inline}"));
        QVERIFY(text.contains("money $5"));
        QCOMPARE(document.find(warning).charFormat().foreground().color(), colours.value("warningFg").value<QColor>());
        QCOMPARE(document.find(warning).blockFormat().alignment(), Qt::AlignLeft | Qt::AlignAbsolute);
        QCOMPARE(document.find("\\unsupported{<img src=x>}").blockFormat().alignment(), Qt::AlignLeft | Qt::AlignAbsolute);
        QVERIFY(!result.value("text").toString().contains("<img"));
        for (qsizetype length = 0; length <= 43; ++length) {
            const auto prefix = render(source.left(length), &reader); QVERIFY(!prefix.value("plain").toBool());
            QVERIFY(!prefix.value("text").toString().contains("LYRA-MATH-"));
        }
        const auto unavailable = render("$$x^2$$", nullptr); QVERIFY(!unavailable.value("plain").toBool());
        QTextDocument fallback; fallback.setHtml(unavailable.value("text").toString());
        QVERIFY(fallback.toPlainText().contains(warning)); QVERIFY(fallback.toPlainText().contains("x^2"));
        const auto bounded = render("$$" + QString(2200, QLatin1Char('x')) + "$$", &reader);
        QTextDocument large; large.setHtml(bounded.value("text").toString());
        QVERIFY(large.toPlainText().contains(warning));
        QVERIFY(large.toPlainText().contains(QString(2200, QLatin1Char('x'))));
    }

void ReaderChecks::readingMarkdownUsesRealNativeResultControls_data() {
        QTest::addColumn<QString>("theme"); QTest::newRow("light") << QString("light"); QTest::newRow("dark") << QString("dark");
    }

void ReaderChecks::readingMarkdownUsesRealNativeResultControls() {
        QFETCH(QString, theme);
        QTest::failOnWarning(QRegularExpression(QStringLiteral(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign).*")));
        MockChatServer server; QVERIFY(server.listen());
        QStringList wideHeaders, wideValues;
        for (int index = 0; index < 12; ++index) { wideHeaders.append(QString("wide%1").arg(index)); wideValues.append(QString::number(index)); }
        const QString wide = "\r\n|" + wideHeaders.join('|') + "|\r\n" + QString("|---").repeated(12) + "|\r\n|" + wideValues.join('|') + "|\r\n";
        const QString response = "# Native heading\r\n\r\n**Bold answer** with *emphasis* [p.1], untrusted [p.99].\r\n\r\n"
            "- first idea\r\n  - nested idea\r\n\r\n> A quoted answer.\r\n> ```text\r\n> quoted_code\r\n> ```\r\n\r\n"
            "```cpp\r\nconst auto literal = \"<img src=never-requested-aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa>\";\r\n```\r\n\r\n"
            "| Name | Value |\r\n| --- | ---: |\r\n| alpha row | 1 |\r\n\r\n"
            "$$\r\n\\unsupported{<img src=never-rendered>}\r\n$$\r\n\r\n"
            "![remote image](http://127.0.0.1:1/never-requested) <b>literal HTML</b>\r\n"
            + wide + QString("\r\nA trailing synthetic paragraph for outer scrolling.\r\n").repeated(30);
        server.responses.append({{MockChatServer::delta({{"content", response.left(response.size()/2)}}),
            MockChatServer::delta({{"content", response.mid(response.size()/2)}}), QByteArray("data: [DONE]\n\n")}, 12, 200});
        QTemporaryDir scratch; QVERIFY(scratch.isValid()); const auto path = scratch.filePath("synthetic-markdown.pdf");
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf", path));
        RecordingClipboardWorkspace workspace; QQmlApplicationEngine engine;
        engine.addImageProvider("lyrapreview", new NativeImageProvider);
        engine.rootContext()->setContextProperty("workspace", &workspace); engine.rootContext()->setContextProperty("reader", workspace.activeReader());
        engine.load(QUrl("qrc:/qml/Main.qml")); QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first()); QVERIFY(window);
        const auto close = qScopeGuard([&] { window->close(); }); readerSurfaceForTest(window)->setProperty("appearance", theme); window->resize(1050, 1100);
        workspace.openFile(QUrl::fromLocalFile(path)); auto *reader = workspace.activeReader();
        QTRY_COMPARE(reader->pageCount(), 1); QTRY_COMPARE(reader->pendingCommands(), 0);
        readerSurfaceForTest(window)->setProperty("aiSettings", QVariantMap{{"baseUrl", server.baseUrl()}, {"model", "synthetic-markdown"}});
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window), "openAiWorkspace", Q_ARG(QVariant, "summary"))); reader->setAiInput("action", 0);
        auto *panel = window->findChild<QObject *>("aiPanel"); QVERIFY(panel);
        QVERIFY(QMetaObject::invokeMethod(panel, "prepare")); QTRY_COMPARE(reader->pendingCommands(), 0);
        const auto plan = reader->aiState().value("plan").toMap(); QVERIFY(!plan.isEmpty());
        const auto wire = plan.value("parts").toList().first().toMap().value("wire_body").toString().toUtf8();
        QVERIFY(reader->startAi("local", plan)); QTRY_VERIFY(!reader->aiState().value("running").toBool()); QTRY_COMPARE(reader->pendingCommands(), 0);
        QQuickItem *area = nullptr; QTRY_VERIFY((area = visualItem(window->contentItem(), "aiAnswerText")));
        const auto *quickDocument = area->property("textDocument").value<QQuickTextDocument *>(); QVERIFY(quickDocument);
        const auto *document = quickDocument->textDocument(); QVERIFY(document);
        QVERIFY(!document->toPlainText().contains("# Native heading"));
        QCOMPARE(document->find("Native heading").charFormat().font().pixelSize(), 17);
        QVERIFY(document->find("Bold answer").charFormat().fontWeight() >= QFont::Bold);
        QVERIFY(document->find("emphasis").charFormat().fontItalic());
        QCOMPARE(document->find("[p.1]").charFormat().anchorHref(), QString("p.1"));
        QVERIFY(!document->find("[p.99]").charFormat().isAnchor());
        QQuickItem *codeArea = nullptr, *alphaCell = nullptr, *numberCell = nullptr, *headingCell = nullptr, *valueHeading = nullptr, *wideHeading = nullptr;
        const QTextDocument *diagnosticDocument = nullptr;
        QList<QQuickItem *> nativeItems;
        const std::function<void(QQuickItem *)> collect = [&](QQuickItem *item) {
            nativeItems.append(item); for (auto *child : item->childItems()) collect(child);
        };
        collect(window->contentItem());
        for (auto *candidate : nativeItems) {
            if (!candidate->objectName().startsWith("aiAnswerText")) continue;
            const auto *quick = candidate->property("textDocument").value<QQuickTextDocument *>();
            if (!quick) continue;
            const auto plain = quick->textDocument()->toPlainText();
            if (plain == "alpha row") alphaCell = candidate;
            if (plain == "1" && candidate->property("horizontalAlignment").toInt() == Qt::AlignRight) numberCell = candidate;
            if (plain == "Name") headingCell = candidate;
            if (plain == "Value") valueHeading = candidate;
            if (plain == "wide0") wideHeading = candidate;
            if (plain.contains("Could not render this expression.")) diagnosticDocument = quick->textDocument();
            if (candidate->property("text").toString().startsWith("const auto literal")) codeArea = candidate;
        }
        QVERIFY(alphaCell && headingCell && valueHeading && numberCell && wideHeading && diagnosticDocument);
        QCOMPARE(headingCell->property("font").value<QFont>().weight(), QFont::DemiBold);
        QCOMPARE(alphaCell->property("font").value<QFont>().weight(), QFont::Normal);
        QTest::qWait(40);
        for (const auto &role : {qMakePair("body", alphaCell), qMakePair("header", headingCell), qMakePair("value", valueHeading), qMakePair("wide", wideHeading)}) {
            auto *measure = visualItem(role.second, "aiTableIntrinsicMeasure"); QVERIFY(measure);
            const auto *native = measure->property("textDocument").value<QQuickTextDocument *>(); QVERIFY(native);
            const auto *doc = native->textDocument(); QVERIFY(doc);
            qInfo() << "native-table geometry" << role.first << "width/preferred/measure-implicit"
                << role.second->width() << role.second->property("preferredWidth") << measure->implicitWidth()
                << "doc-ideal/margin/textWidth/font/wrap" << doc->idealWidth() << doc->documentMargin() << doc->textWidth()
                << doc->defaultFont().pixelSize() << doc->defaultFont().weight() << doc->defaultTextOption().wrapMode();
        }
        QTRY_COMPARE(headingCell->property("lineCount").toInt(), 1);
        QTRY_COMPARE(alphaCell->property("lineCount").toInt(), 1);
        QTRY_COMPARE(valueHeading->property("lineCount").toInt(), 1);
        QTRY_COMPARE(wideHeading->property("lineCount").toInt(), 1);
        const auto tableView = [](QQuickItem *cell) {
            for (auto *item = cell; item; item = item->parentItem()) if (item->objectName().endsWith("TableHorizontalViewport")) return item;
            return static_cast<QQuickItem *>(nullptr);
        };
        auto *smallTable = tableView(alphaCell); auto *wideTable = tableView(wideHeading); QVERIFY(smallTable && wideTable);
        QTRY_COMPARE(smallTable->property("contentWidth").toDouble(), smallTable->width());
        QTRY_VERIFY(wideTable->property("contentWidth").toDouble() > wideTable->width());
        auto *grid = visualItem(smallTable, smallTable->property("textName").toString() + "TableGrid"); QVERIFY(grid);
        QCOMPARE(grid->property("columnSpacing").toDouble(), 14.0); QCOMPARE(grid->property("rowSpacing").toDouble(), 5.0);
        auto *rule = visualItem(grid, smallTable->property("textName").toString() + "TableHeaderRule"); QVERIFY(rule); QCOMPARE(rule->height(), .5);
        QVERIFY(codeArea); QVERIFY(codeArea->property("text").toString().contains("<img src=never-requested"));
        QCOMPARE(codeArea->property("wrapMode").toInt(), 0);
        auto *palette = readerSurfaceForTest(window)->property("colors").value<QObject *>(); QVERIFY(palette);
        auto *surface = visualItem(window->contentItem(), codeArea->objectName() + "Surface"); QVERIFY(surface);
        QCOMPARE(surface->property("color").value<QColor>(), palette->property("raisedBg").value<QColor>());
        const auto diagnostic = diagnosticDocument->find("Could not render this expression."); QVERIFY(!diagnostic.isNull());
        QCOMPARE(diagnostic.charFormat().foreground().color(), palette->property("warningFg").value<QColor>());
        QVERIFY(diagnosticDocument->toPlainText().contains("\\unsupported{<img src=never-rendered>}"));
        QVERIFY(area->property("readOnly").toBool() && area->property("selectByKeyboard").toBool());
        auto *horizontal = visualItem(window->contentItem(), codeArea->objectName() + "HorizontalViewport"); QVERIFY(horizontal);
        QTRY_VERIFY(horizontal->property("contentWidth").toDouble() > horizontal->width());
        auto *outer = visualItem(window->contentItem(), "aiResponseScroll"); QVERIFY(outer);
        auto *viewport = qobject_cast<QQuickItem *>(outer->property("contentItem").value<QObject *>()); QVERIFY(viewport);
        QTRY_VERIFY(viewport->property("contentHeight").toDouble() > viewport->height());
        const auto wheel = [&](const QPoint &angle, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
            const auto point = horizontal->mapToScene(QPointF(horizontal->width()/2, qMin(12.0, horizontal->height()/2)));
            QTest::mouseMove(window, point.toPoint());
            QWheelEvent event(point, window->mapToGlobal(point.toPoint()), QPoint(), angle, Qt::NoButton, modifiers, Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(window, &event);
        };
        const auto outerBefore = viewport->property("contentY").toDouble();
        wheel(QPoint(-120, 0)); QTRY_VERIFY(horizontal->property("contentX").toDouble() > 0);
        auto *bar = visualItem(horizontal, codeArea->objectName() + "HorizontalBar"); QVERIFY(bar);
        QVERIFY(bar->isVisible()); QTRY_VERIFY(bar->property("active").toBool());
        QCOMPARE(viewport->property("contentY").toDouble(), outerBefore);
        const auto firstHorizontal = horizontal->property("contentX").toDouble();
        wheel(QPoint(0, -120), Qt::ShiftModifier); QTRY_VERIFY(horizontal->property("contentX").toDouble() > firstHorizontal);
        QCOMPARE(viewport->property("contentY").toDouble(), outerBefore);
        const auto horizontalBefore = horizontal->property("contentX").toDouble();
        wheel(QPoint(0, -120)); QTRY_VERIFY(viewport->property("contentY").toDouble() > outerBefore);
        QCOMPARE(horizontal->property("contentX").toDouble(), horizontalBefore);
        viewport->setProperty("contentY", 0);
        codeArea->forceActiveFocus(); QTest::keyClick(window, Qt::Key_End); QTRY_VERIFY(horizontal->property("contentX").toDouble() >= horizontalBefore);
        QTest::keyClick(window, Qt::Key_Home); QTRY_COMPARE(horizontal->property("contentX").toDouble(), 0.0);
        QTest::keyClick(window, Qt::Key_A, Qt::ControlModifier); QTest::keyClick(window, Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(QGuiApplication::clipboard()->text(), codeArea->property("text").toString());
        QVERIFY(QMetaObject::invokeMethod(codeArea, "deselect"));
        QTest::mouseMove(window, QPoint(2, 2)); QTest::qWait(850); QTRY_VERIFY(!bar->property("active").toBool());
        auto *scrollContent = qobject_cast<QQuickItem *>(viewport->property("contentItem").value<QObject *>()); QVERIFY(scrollContent);
        const auto widePoint = wideTable->mapToItem(scrollContent, QPointF());
        viewport->setProperty("contentY", qBound(0.0, widePoint.y() - 20, viewport->property("contentHeight").toDouble() - viewport->height()));
        const auto point = wideTable->mapToScene(QPointF(wideTable->width()/2, 12));
        QWheelEvent tableWheel(point, window->mapToGlobal(point.toPoint()), QPoint(), QPoint(-120,0), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(window, &tableWheel); QTRY_VERIFY(wideTable->property("contentX").toDouble() > 0);
        viewport->setProperty("contentY", 0);
        const auto raw = reader->aiState().value("output").toString(); QVERIFY(raw.endsWith(response));
        auto *copy = window->findChild<QObject *>("aiAnswerTextCopy"); QVERIFY(copy);
        QVERIFY(QMetaObject::invokeMethod(copy, "clicked")); QCOMPARE(workspace.copied, raw);
        QCOMPARE(server.requests.size(), 1);
        QCOMPARE(server.requests.first().mid(server.requests.first().indexOf("\r\n\r\n") + 4), wire);
        QVERIFY(settleReaderViewport(window)); QVERIFY(settleRasterWork(reader)); QTest::qWait(40);
        const auto evidence = qEnvironmentVariable("LYRA_READER_AI_REFERENCE_EVIDENCE");
        if (!evidence.isEmpty()) QVERIFY(window->grabWindow().save(evidence + "-markdown-" + theme + ".png"));
    }

void ReaderChecks::aiMathUsesNativeMarkupWithoutChangingTheOriginalResponse_data() {
        QTest::addColumn<bool>("narrow");
        QTest::newRow("light")<<false;
        QTest::newRow("dark-narrow")<<true;
    }

void ReaderChecks::aiMathUsesNativeMarkupWithoutChangingTheOriginalResponse() {
        QFETCH(bool,narrow);
        QTest::failOnWarning(QRegularExpression(QStringLiteral(".*(TypeError:|Binding loop|ReferenceError:).*")));
        MockChatServer server;QVERIFY(server.listen());
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("synthetic-math-response.pdf");
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);
        if(narrow){readerSurfaceForTest(window)->setProperty("appearance","dark");window->resize(736,700);}
        view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_COMPARE(reader->pageCount(),1);QTRY_COMPARE(reader->pendingCommands(),0);
        readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic-math"}});
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,"summary")));
        reader->setAiInput("action",0);
        const auto message=QString::fromUtf8(
            "🧪 **Before \\(\\mathcal J_{fit}=\\frac{\\alpha}{\\beta}\\) after**.\n"
            "Money $5, then $x^2$. \\[\\text{<img src=\"https://example.invalid/no\">}\\tag{3}\\]\n"
            "\\[A=\\begin{bmatrix}\\theta&\\text{<img src=matrix>}\\\\u&v\\end{bmatrix}\\]\n"
            "\\[\\frac{\\text{numerator}}{\\text{denominator}}\\]\n"
            "\\(\\begin{matrix}u\\end{matrix}\\) \\[p.99\\] [p.1] [p.99]");
        server.responses.append({{MockChatServer::delta({{"content",message}}),QByteArray("data: [DONE]\n\n")},6,200});
        auto *panel=window->findChild<QObject *>("aiPanel");QVERIFY(panel);
        QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_COMPARE(reader->pendingCommands(),0);
        const auto plan=reader->aiState().value("plan").toMap();QVERIFY(!plan.isEmpty());
        const auto expectedWire=plan.value("parts").toList().first().toMap().value("wire_body").toString().toUtf8();
        QCOMPARE(server.requests.size(),0);QVERIFY(reader->startAi("local",plan));
        QTRY_VERIFY(!reader->aiState().value("running").toBool());QTRY_COMPARE(reader->pendingCommands(),0);
        QTRY_COMPARE(server.requests.size(),1);
        const auto request=server.requests.first();
        QCOMPARE(request.mid(request.indexOf("\r\n\r\n")+4),expectedWire);
        auto *answer=visualItem(window->contentItem(),"aiAnswerText");QVERIFY(answer);
        const auto markup=[&]{return answer->property("text").toString();};
        const auto math=reader->aiMathMarkup(message);
        QVERIFY(!math.isEmpty());
        const auto expectedMath=QString::fromUtf8("𝒥<sub>fit</sub>=<sup>α</sup>⁄<sub>β</sub>");
        QCOMPARE(math.first().toMap().value("markup").toString(),expectedMath);
        const auto quickDocument=answer->property("textDocument").value<QQuickTextDocument *>();
        QVERIFY(quickDocument && quickDocument->textDocument());
        const auto *document=quickDocument->textDocument();
        QTRY_VERIFY(document->toPlainText().contains(QString::fromUtf8("𝒥fit=α⁄β")));
        QCOMPARE(document->find(QStringLiteral("fit")).charFormat().verticalAlignment(),QTextCharFormat::AlignSubScript);
        QCOMPARE(document->find(QStringLiteral("α")).charFormat().verticalAlignment(),QTextCharFormat::AlignSuperScript);
        QVERIFY(document->find(QStringLiteral("Before")).charFormat().fontWeight()>=QFont::Bold);
        QVERIFY(document->find(QStringLiteral("after")).charFormat().fontWeight()>=QFont::Bold);
        QVERIFY(document->toPlainText().contains("Money $5, then x2"));
        QVERIFY(document->toPlainText().contains("<img src=\"https://example.invalid/no\">") && !markup().contains("<img"));
        const auto containing=[&](const QString &text)->const QTextDocument * {
            const std::function<const QTextDocument *(QQuickItem *)> find=[&](QQuickItem *item)->const QTextDocument * {
                if(item->objectName().startsWith("aiAnswerText") && item->objectName()!="aiAnswerTextReasoning") {
                    const auto *quick=item->property("textDocument").value<QQuickTextDocument *>();
                    if(quick && quick->textDocument() && quick->textDocument()->toPlainText().contains(text))return quick->textDocument();
                }
                for(auto *child:item->childItems())if(const auto *found=find(child))return found;
                return nullptr;
            };return find(window->contentItem());
        };
        const auto *matrixDocument=containing(QStringLiteral("θ"));QVERIFY(matrixDocument);
        const auto *table=matrixDocument->find(QStringLiteral("θ")).currentTable();
        QVERIFY(table);
        QCOMPARE(table->rows(),2);
        QCOMPARE(table->columns(),2);
        QCOMPARE(table->cellAt(matrixDocument->find(QStringLiteral("θ"))).row(),0);
        QCOMPARE(table->cellAt(matrixDocument->find(QStringLiteral("u"))).row(),1);
        QCOMPARE(table->cellAt(matrixDocument->find(QStringLiteral("v"))).column(),1);
        const auto matrixBody=nativeMathGlyphInk(matrixDocument,"θ").united(nativeMathGlyphInk(matrixDocument,"u")).united(nativeMathGlyphInk(matrixDocument,"v"));
        for(const auto &delimiter:{QString("["),QString("]")}) {
            const auto mark=nativeMathGlyphInk(matrixDocument,delimiter);
            QVERIFY(mark.top()<=matrixBody.top()+1 && mark.bottom()>=matrixBody.bottom()-1);
        }
        QVERIFY(nativeMathGlyphInk(matrixDocument,"A").right()<nativeMathGlyphInk(matrixDocument,"[").left());
        QVERIFY(nativeMathGlyphInk(matrixDocument,"[").right()<matrixBody.left());
        QVERIFY(matrixBody.right()<nativeMathGlyphInk(matrixDocument,"]").left());
        QVERIFY(matrixDocument->find(QStringLiteral("[")).charFormat().font().pixelSize()>=30);
        QVERIFY(matrixDocument->toPlainText().contains("<img src=matrix>"));
        const auto *fractionDocument=containing(QStringLiteral("numerator"));QVERIFY(fractionDocument);
        const auto numerator=fractionDocument->find(QStringLiteral("numerator"));
        const auto denominator=fractionDocument->find(QStringLiteral("denominator"));
        const auto *fraction=numerator.currentTable();
        QVERIFY(fraction && denominator.currentTable()==fraction);
        QCOMPARE(fraction->rows(),3);
        QCOMPARE(fraction->cellAt(numerator).row(),0);
        QCOMPARE(fraction->cellAt(denominator).row(),2);
        const auto *lastDocument=containing(QStringLiteral("\\begin{matrix}u\\end{matrix}"));QVERIFY(lastDocument);
        QCOMPARE(lastDocument->find(QStringLiteral("[p.1]")).charFormat().anchorHref(),QString("p.1"));
        QVERIFY(!lastDocument->find(QStringLiteral("[p.99]")).charFormat().isAnchor());
        QVERIFY(reader->aiState().value("output").toString().endsWith(message));
        const auto capture=qEnvironmentVariable("LYRA_READER_MATH_SNAPSHOT");
        if(!capture.isEmpty()){
            QTest::qWait(60);
            const QFileInfo image(capture);
            const auto output=narrow ? image.path()+"/"+image.completeBaseName()+"-narrow."+image.suffix() : capture;
            QVERIFY(window->grabWindow().save(output));
        }
    }

void ReaderChecks::readOnlyAiAnswersRevealTheirKeyboardCursor_data() {
        QTest::addColumn<bool>("unit");QTest::addColumn<QString>("theme");
        for(const auto &theme:{QString("light"),QString("dark")}){QTest::newRow(qPrintable("ordinary-"+theme))<<false<<theme;QTest::newRow(qPrintable("unit-"+theme))<<true<<theme;}
    }

void ReaderChecks::readOnlyAiAnswersRevealTheirKeyboardCursor() {
        QFETCH(bool,unit);QFETCH(QString,theme);MockChatServer server;QVERIFY(server.listen());QString answer="ANSWER_START\n\n",reasoning="REASONING_START\n";for(int i=0;i<100;++i){answer+=QString("Synthetic answer line %1. 合成文本\n").arg(i);reasoning+=QString("Synthetic rationale line %1.\n").arg(i);}answer+="\nANSWER_END 🧭";reasoning+="REASONING_END";
        server.responses.append({{MockChatServer::delta({{"reasoning_content",reasoning}}),MockChatServer::delta({{"content",answer}}),QByteArray("data: [DONE]\n\n")},20});QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("keyboard-answer.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",path));NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;readerSurfaceForTest(window)->setProperty("appearance",theme);window->resize(700,600);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_COMPARE(reader->pageCount(),3);QTRY_COMPARE(reader->pendingCommands(),0);readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic-keyboard-answer"}});QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showAiPanel",Q_ARG(QVariant,true)));auto *panel=window->findChild<QObject *>("aiPanel");QVERIFY(panel);reader->setAiInput("action",0);
        if(unit){reader->loadSummaryCatalog("Page");QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(QMetaObject::invokeMethod(panel,"prepareUnit",Q_ARG(QVariant,"page:1")));}else QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_COMPARE(reader->pendingCommands(),0);const auto plan=reader->aiState().value("plan").toMap();QVERIFY(!plan.isEmpty());QVERIFY(reader->startAi("local",plan));QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("running").toBool(),10000);QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(server.requests.size(),1);
        auto *scroll=window->findChild<QObject *>("aiResponseScroll");QVERIFY(scroll);auto *flick=scroll->property("contentItem").value<QQuickItem *>();QVERIFY(flick);auto *body=window->findChild<QQuickItem *>("aiAnswerText");auto *why=window->findChild<QQuickItem *>("aiReasoningText");auto *toggle=window->findChild<QQuickItem *>("aiReasoningToggle");QVERIFY(body && why && toggle);window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);toggle->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(window,Qt::Key_Space);QTRY_VERIFY(why->isVisible());QTRY_VERIFY(flick->property("contentHeight").toDouble()>flick->height()*2);QVERIFY(settleRasterWork(reader));const auto rasters=RasterJobs::statistics().value("completed");
        const auto cursorVisible=[&](QQuickItem *area){const auto rect=area->mapRectToItem(flick,area->property("cursorRectangle").toRectF());return rect.top()>=-.5 && rect.bottom()<=flick->height()+.5;};
        for(auto *area:{why,body}){QVERIFY(area->property("readOnly").toBool());area->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(window,Qt::Key_End,Qt::ControlModifier);QTRY_COMPARE(area->property("cursorPosition").toInt(),area->property("length").toInt());QTRY_VERIFY(cursorVisible(area));QTest::keyClick(window,Qt::Key_A,Qt::ControlModifier);QVERIFY(area->property("selectedText").toString().contains(area==body?"ANSWER_END":"REASONING_END"));QTest::keyClick(window,Qt::Key_Home,Qt::ControlModifier);QTRY_COMPARE(area->property("cursorPosition").toInt(),0);QTRY_VERIFY(cursorVisible(area));}
        QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),0);QCOMPARE(server.requests.size(),1);QCOMPARE(RasterJobs::statistics().value("completed"),rasters);QVERIFY(!reader->hasUnsavedChanges());body->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(window,Qt::Key_End,Qt::ControlModifier);QTRY_VERIFY(cursorVisible(body));const auto output=qEnvironmentVariable("LYRA_READER_ANSWER_KEYBOARD_EVIDENCE");if(!output.isEmpty())QVERIFY(window->grabWindow().save(output+"-"+(unit?"unit-":"ordinary-")+theme+".png"));
    }

void ReaderChecks::keyboardHistoryInspectionStopsConversationTailFollowing() {
        MockChatServer server;QVERIFY(server.listen());QString answer="HISTORY_START\n\n";for(int i=0;i<100;++i)answer+=QString("Synthetic history line %1.\n").arg(i);answer+="HISTORY_END";server.responses.append({{MockChatServer::delta({{"content",answer}}),QByteArray("data: [DONE]\n\n")},20});QTemporaryDir scratch;const auto path=scratch.filePath("keyboard-history.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",path));NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;window->resize(700,600);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_COMPARE(reader->pageCount(),3);QTRY_COMPARE(reader->pendingCommands(),0);readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic-keyboard-history"}});QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showAiPanel",Q_ARG(QVariant,true)));reader->setAiInput("action",4);reader->setAiInput("question","Explain this synthetic fixture.");auto *panel=window->findChild<QObject *>("aiPanel");QVERIFY(panel);QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(reader->startAi("local",reader->aiState().value("plan").toMap()));QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("running").toBool(),10000);QTRY_COMPARE(reader->pendingCommands(),0);auto *history=window->findChild<QObject *>("aiConversationHistory");QVERIFY(history);QQuickItem *body=nullptr;QTRY_VERIFY((body=visualItem(window->contentItem(),"aiHistoryAnswer0")));auto *flick=history->property("contentItem").value<QQuickItem *>();QVERIFY(flick);QTRY_VERIFY(flick->property("contentY").toDouble()>0);window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);body->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(window,Qt::Key_Home,Qt::ControlModifier);QTRY_VERIFY(!history->property("followTail").toBool());QTest::qWait(80);const auto position=flick->property("contentY").toDouble();QVERIFY(position<flick->property("contentHeight").toDouble()-flick->height()-10);reader->setAiInput("question","Another unsent draft.");QTest::qWait(80);QVERIFY(qAbs(flick->property("contentY").toDouble()-position)<.5);QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),0);QCOMPARE(server.requests.size(),1);
    }

void ReaderChecks::ordinaryQtAiRequestMappingKeepsItsFrozenSyntheticWireBodies() {
        MockChatServer sentinel;QVERIFY(sentinel.listen());QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("qt-ai-request-fixture.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_COMPARE(reader->pageCount(),1);QTRY_COMPARE(reader->pendingCommands(),0);reader->requestText(0);QTRY_VERIFY(!reader->textPages().value("0").toMap().value("chars").toList().isEmpty());
        readerSurfaceForTest(view.window)->setProperty("aiSettings",QVariantMap{{"baseUrl",sentinel.baseUrl()},{"model","synthetic-golden-model"},{"reasoningMode","low"},{"reasoningEncoding","reasoning_effort"}});readerSurfaceForTest(view.window)->setProperty("selection",QVariantMap{{"page",0},{"start",0},{"end",12}});auto *panel=view.window->findChild<QObject *>("aiPanel");QVERIFY(panel);QJsonArray actual;
        for(int action=0;action<6;++action) {
            reader->setAiInput("action",action);if(action==2 || action==4)reader->setAiInput("question","Explain the synthetic fixture text.");if(action==3){reader->setAiInput("language","French");reader->setAiInput("translationScope","selection");}QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);const auto plan=reader->aiState().value("plan").toMap();QVERIFY2(!plan.isEmpty(),qPrintable(reader->aiState().value("status").toString()));QJsonArray bodies;for(const auto &part:plan.value("parts").toList()){const auto body=part.toMap().value("wire_body").toString();QVERIFY(!body.isEmpty());bodies.append(body);}actual.append(QJsonObject{{"action",action},{"wire_bodies",bodies},{"source_pages",QJsonArray::fromVariantList(plan.value("source_pages").toList())}});
        }
        QCOMPARE(sentinel.requests.size(),0);const auto output=qEnvironmentVariable("LYRA_READER_WRITE_QT_AI_GOLDEN");if(!output.isEmpty()){QFile file(output);QVERIFY(file.open(QIODevice::WriteOnly|QIODevice::NewOnly));const auto bytes=QJsonDocument(QJsonObject{{"schema_version",1},{"provenance","Synthetic text-page.pdf; native Qt ordinary requests and shared reading tasks"},{"cases",actual}}).toJson(QJsonDocument::Indented);QCOMPARE(file.write(bytes),bytes.size());return;}
        QFile golden(root+"/tests/fixtures/qt-ai-request-goldens.json");QVERIFY2(golden.open(QIODevice::ReadOnly),"The adopted public synthetic Qt request golden is required");const auto expected=QJsonDocument::fromJson(golden.readAll()).object();QCOMPARE(expected.value("schema_version").toInt(),1);QCOMPARE(actual,expected.value("cases").toArray());
    }

void ReaderChecks::summaryLanguageAppliesOnlyToTheNextExplicitUnitPreview_data() {
        QTest::addColumn<QString>("theme");QTest::newRow("light")<<QString("light");QTest::newRow("dark")<<QString("dark");
    }

void ReaderChecks::summaryLanguageAppliesOnlyToTheNextExplicitUnitPreview() {
        QFETCH(QString,theme);MockChatServer server;QVERIFY(server.listen());server.responses.append({{MockChatServer::delta({{"content","LANGUAGE_ANSWER"}}),QByteArray("data: [DONE]\n\n")},20});server.responses.append({{MockChatServer::delta({{"content","LANGUAGE_PARTIAL"}}),QByteArray("data: [DONE]\n\n")},20,200,true});
        QTemporaryDir scratch;const auto path=scratch.filePath("summary-language.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));QFile source(path);QVERIFY(source.open(QIODevice::ReadOnly));const auto original=source.readAll();source.close();NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;readerSurfaceForTest(window)->setProperty("appearance",theme);window->resize(700,600);QSignalSpy warnings(&view.engine,&QQmlEngine::warnings);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_COMPARE(reader->pageCount(),1);QTRY_COMPARE(reader->pendingCommands(),0);readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic-language"}});QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showAiPanel",Q_ARG(QVariant,true)));auto *panel=window->findChild<QObject *>("aiPanel");QVERIFY(panel);reader->loadSummaryCatalog("Page");QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(QMetaObject::invokeMethod(panel,"prepareUnit",Q_ARG(QVariant,"page:1")));QTRY_COMPARE(reader->pendingCommands(),0);
        QQuickItem *field=nullptr;QTRY_VERIFY((field=visualItem(window->contentItem(),"aiSummaryLanguage")));auto *apply=visualItem(window->contentItem(),"applySummaryLanguage");QVERIFY(apply);const auto generation=reader->documentGeneration();const auto edit=[&](const QString &value,qulonglong gen){bool result=false;return QMetaObject::invokeMethod(reader,"setSummaryLanguageDraft",Q_RETURN_ARG(bool,result),Q_ARG(QString,value),Q_ARG(qulonglong,gen)) && result;};const auto commit=[&](qulonglong gen){bool result=false;return QMetaObject::invokeMethod(reader,"applySummaryLanguage",Q_RETURN_ARG(bool,result),Q_ARG(qulonglong,gen)) && result;};const auto prepared=[&]{return reader->aiState().value("plan").toMap();};const auto wire=[](const QVariantMap &plan){return plan.value("parts").toList().first().toMap().value("wire_body").toString().toUtf8();};const auto defaultPlan=prepared();QVERIFY(!defaultPlan.isEmpty());QVERIFY(settleRasterWork(reader));const auto rasters=RasterJobs::statistics().value("completed");
        QVERIFY(edit(QString::fromUtf8("  Français 日本語  "),generation));QCOMPARE(prepared(),defaultPlan);QCOMPARE(reader->pendingCommands(),0);QCOMPARE(server.requests.size(),0);QCOMPARE(RasterJobs::statistics().value("completed"),rasters);QVERIFY(commit(generation));QVERIFY(prepared().isEmpty());QVERIFY(!reader->startAi("local",defaultPlan));QCOMPARE(reader->pendingCommands(),0);QCOMPARE(server.requests.size(),0);QCOMPARE(reader->aiState().value("input").toMap().value("summaryLanguage").toString(),QString::fromUtf8("Français 日本語"));
        QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_COMPARE(reader->pendingCommands(),0);const auto french=prepared();QVERIFY(!french.isEmpty());QVERIFY(wire(french).contains(QString::fromUtf8("Français 日本語").toUtf8()));QVERIFY(wire(french)!=wire(defaultPlan));QVERIFY(reader->startAi("local",french));QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("running").toBool(),10000);QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(server.requests.size(),1);QCOMPARE(server.requests[0].mid(server.requests[0].indexOf("\r\n\r\n")+4),wire(french));QCOMPARE(reader->aiState().value("unitLanguage").toString(),QString::fromUtf8("Français 日本語"));QCOMPARE(reader->aiState().value("results").toMap().value("summary").toMap().value("unitLanguage").toString(),QString::fromUtf8("Français 日本語"));
        QVERIFY(edit("Japanese",generation));QVERIFY(commit(generation));QCOMPARE(reader->aiState().value("output").toString(),QString("LANGUAGE_ANSWER"));auto *languageLabel=window->findChild<QObject *>("aiAnswerTextLanguage");QVERIFY(languageLabel);QVERIFY(languageLabel->property("text").toString().contains(QString::fromUtf8("Français 日本語")));QVERIFY(!languageLabel->property("text").toString().contains("Japanese"));QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_COMPARE(reader->pendingCommands(),0);const auto japanese=prepared();QVERIFY(wire(japanese).contains("Japanese"));QVERIFY(reader->startAi("local",japanese));QTRY_VERIFY(reader->aiState().value("output").toString().contains("LANGUAGE_PARTIAL"));QVERIFY(edit("  \t  ",generation));QVERIFY(!commit(generation));QCOMPARE(prepared(),japanese);QVERIFY(!apply->property("enabled").toBool());reader->cancelAi();QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("running").toBool(),10000);QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(server.requests.size(),2);QCOMPARE(server.requests[1].mid(server.requests[1].indexOf("\r\n\r\n")+4),wire(japanese));QCOMPARE(reader->aiState().value("unitLanguage").toString(),QString("Japanese"));
        QVERIFY(commit(generation));QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(wire(prepared()),wire(defaultPlan));const auto restored=prepared();QVERIFY(edit("  ",generation));QVERIFY(commit(generation));QCOMPARE(prepared(),restored);QCOMPARE(server.requests.size(),2);QVERIFY(!reader->hasUnsavedChanges());QVERIFY(source.open(QIODevice::ReadOnly));QCOMPARE(source.readAll(),original);QCOMPARE(warnings.size(),0);
        const auto evidence=qEnvironmentVariable("LYRA_READER_SUMMARY_LANGUAGE_EVIDENCE");if(!evidence.isEmpty()){QTest::qWait(80);QVERIFY(window->grabWindow().save(evidence+"-"+theme+".png"));}QVERIFY(field->isVisible());QVERIFY(apply->isVisible());QVERIFY(field->width()>40);QVERIFY(field->mapRectToItem(window->contentItem(),field->boundingRect()).right()<=window->width()+.5);auto *response=window->findChild<QQuickItem *>("aiResponseScroll");QVERIFY(response);QVERIFY2(response->height()>=50,qPrintable(QString::number(response->height())));auto *send=visualItem(window->contentItem(),"sendAiRequest");QVERIFY(send);
        auto *retry=visualItem(window->contentItem(),"retryAiRequest");QVERIFY(retry && retry->isVisible());
        auto *dock=visualItem(window->contentItem(),"aiDock");QVERIFY(dock);
        const auto bounds=dock->mapRectToScene(dock->boundingRect()).intersected(QRectF(QPointF(),QSizeF(window->size())));
        const auto sendRect=send->mapRectToScene(send->boundingRect());
        const auto retryRect=retry->mapRectToScene(retry->boundingRect());
        QVERIFY(bounds.contains(sendRect) && bounds.contains(retryRect));
        QVERIFY(sendRect.bottom()<=retryRect.top());
    }

void ReaderChecks::summaryLanguageEditorRejectsQueuedEditsAfterTabAndDocumentChanges() {
        MockChatServer sentinel;QVERIFY(sentinel.listen());QTemporaryDir scratch;const auto firstPath=scratch.filePath("language-first.pdf"),secondPath=scratch.filePath("language-second.pdf");for(const auto &path:{firstPath,secondPath})QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;QSignalSpy warnings(&view.engine,&QQmlEngine::warnings);view.workspace.openFile(QUrl::fromLocalFile(firstPath));auto *first=view.workspace.activeReader();QTRY_COMPARE(first->pageCount(),1);QTRY_COMPARE(first->pendingCommands(),0);const auto seededInput=first->aiState().value("input").toMap();readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",sentinel.baseUrl()},{"model","synthetic-language-ownership"}});QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showAiPanel",Q_ARG(QVariant,true)));auto *panel=window->findChild<QObject *>("aiPanel");QVERIFY(panel);first->loadSummaryCatalog("Page");QTRY_COMPARE(first->pendingCommands(),0);QVERIFY(QMetaObject::invokeMethod(panel,"prepareUnit",Q_ARG(QVariant,"page:1")));QTRY_COMPARE(first->pendingCommands(),0);auto *field=visualItem(window->contentItem(),"aiSummaryLanguage");QVERIFY(field);window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);field->forceActiveFocus();for(const auto ch:QStringLiteral("French"))QTest::keyClick(window,ch.toLatin1());QCOMPARE(first->aiState().value("input").toMap().value("summaryLanguageDraft").toString(),QString("French"));QInputMethodEvent ime;ime.setCommitString(QString::fromUtf8(" 日本語"));QCoreApplication::sendEvent(field,&ime);QCOMPARE(first->aiState().value("input").toMap().value("summaryLanguageDraft").toString(),QString::fromUtf8("French 日本語"));const auto draft=first->aiState().value("input").toMap().value("summaryLanguageDraft");QPointer<QObject> oldEditor=window->findChild<QObject *>("summaryLanguageEditor");QVERIFY(oldEditor);QVERIFY(QMetaObject::invokeMethod(oldEditor,"commitDraft",Qt::QueuedConnection,Q_ARG(QVariant,"STALE_TAB")));const auto oldGeneration=first->documentGeneration();
        view.workspace.openFile(QUrl::fromLocalFile(secondPath));auto *second=view.workspace.activeReader();QVERIFY(second!=first);QTRY_COMPARE(second->pageCount(),1);QTRY_COMPARE(second->pendingCommands(),0);QCoreApplication::processEvents();QCOMPARE(first->aiState().value("input").toMap().value("summaryLanguageDraft"),draft);QCOMPARE(second->aiState().value("input").toMap().value("summaryLanguageDraft"),seededInput.value("summaryLanguageDraft"));QTRY_VERIFY(oldEditor.isNull());view.workspace.selectTab(0);QCOMPARE(view.workspace.activeReader(),first);QTRY_VERIFY((field=visualItem(window->contentItem(),"aiSummaryLanguage")));QCOMPARE(field->property("text").toString(),draft.toString());
        oldEditor=window->findChild<QObject *>("summaryLanguageEditor");QVERIFY(oldEditor);QVERIFY(QMetaObject::invokeMethod(oldEditor,"commitDraft",Qt::QueuedConnection,Q_ARG(QVariant,"STALE_REOPEN")));first->openFile(QUrl::fromLocalFile(firstPath));QTRY_COMPARE(first->pageCount(),1);QTRY_COMPARE(first->pendingCommands(),0);QVERIFY(first->documentGeneration()!=oldGeneration);first->loadSummaryCatalog("Page");QTRY_COMPARE(first->pendingCommands(),0);QVERIFY(QMetaObject::invokeMethod(panel,"prepareUnit",Q_ARG(QVariant,"page:1")));QTRY_COMPARE(first->pendingCommands(),0);QVERIFY(!first->summaryUnitContext().isEmpty());QCOMPARE(first->aiState().value("input").toMap().value("summaryLanguageDraft"),seededInput.value("summaryLanguageDraft"));bool accepted=true;QVERIFY(QMetaObject::invokeMethod(first,"setSummaryLanguageDraft",Q_RETURN_ARG(bool,accepted),Q_ARG(QString,"STALE_GENERATION"),Q_ARG(qulonglong,oldGeneration)));QVERIFY(!accepted);QVERIFY(QMetaObject::invokeMethod(first,"applySummaryLanguage",Q_RETURN_ARG(bool,accepted),Q_ARG(qulonglong,oldGeneration)));QVERIFY(!accepted);QTRY_VERIFY(oldEditor.isNull());QTRY_VERIFY((field=visualItem(window->contentItem(),"aiSummaryLanguage")));QCOMPARE(field->property("text").toString(),QString{});QCOMPARE(sentinel.requests.size(),0);QCOMPARE(warnings.size(),0);QVERIFY(!first->hasUnsavedChanges());QVERIFY(!second->hasUnsavedChanges());
    }

void ReaderChecks::summaryLanguageApplyRetiresReentrantPreparationWithoutLabellingOrdinaryAnswers() {
        MockChatServer server;QVERIFY(server.listen());server.responses.append({{MockChatServer::delta({{"content","ORDINARY_ANSWER"}}),QByteArray("data: [DONE]\n\n")},20});QTemporaryDir scratch;const auto path=scratch.filePath("reentrant-language.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_COMPARE(reader->pageCount(),1);QTRY_COMPARE(reader->pendingCommands(),0);readerSurfaceForTest(view.window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic-reentrant-language"}});auto *panel=view.window->findChild<QObject *>("aiPanel");QVERIFY(panel);reader->loadSummaryCatalog("Page");QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(QMetaObject::invokeMethod(panel,"prepareUnit",Q_ARG(QVariant,"page:1")));QTRY_COMPARE(reader->pendingCommands(),0);const auto generation=reader->documentGeneration();QVERIFY(reader->setSummaryLanguageDraft("French",generation));bool applied=false;const auto connection=connect(reader,&ReaderController::aiStateChanged,this,[&]{if(!applied && reader->aiState().value("status").toString()==QStringLiteral("Preparing request locally…")){applied=true;reader->applySummaryLanguage(generation);}});QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QVERIFY(applied);QCOMPARE(reader->pendingCommands(),0);QVERIFY(!reader->aiState().contains("plan"));disconnect(connection);QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_COMPARE(reader->pendingCommands(),0);const auto unit=reader->aiState().value("plan").toMap();QVERIFY(!unit.isEmpty());QVERIFY(unit.value("parts").toList().first().toMap().value("wire_body").toString().contains("French"));QCOMPARE(server.requests.size(),0);
        reader->clearSummaryUnit();reader->setAiInput("action",0);QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_COMPARE(reader->pendingCommands(),0);const auto ordinary=reader->aiState().value("plan").toMap();QCOMPARE(ordinary.value("action").toString(),QString("SummarizePage"));QVERIFY(reader->startAi("local",ordinary));QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("running").toBool(),10000);QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(server.requests.size(),1);QVERIFY(!reader->aiState().contains("unitLanguage"));QVERIFY(!reader->aiState().value("results").toMap().value("summary").toMap().contains("unitLanguage"));
    }

void ReaderChecks::summaryCacheReadSurvivesControllerDeletionDuringCommandAdmission() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("synthetic-cache-lifetime.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        auto reader=std::make_unique<ReaderController>();reader->openFile(QUrl::fromLocalFile(path));QTRY_VERIFY(!reader->loading());QTRY_COMPARE(reader->pageCount(),1);QTRY_COMPARE(reader->pendingCommands(),0);reader->loadSummaryCatalog("Page");QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(!reader->summaryCatalog().value("rows").toList().isEmpty());
        QPointer<ReaderController> alive(reader.get());bool armed=true;auto *raw=reader.get();
        const auto connection=connect(raw,&ReaderController::commandsChanged,this,[&]{if(armed && raw->pendingCommands()>0){armed=false;reader.reset();}});
        raw->openCachedSummary("page:1","synthetic-lifetime");QVERIFY(!armed);QVERIFY(alive.isNull());disconnect(connection);
    }

void ReaderChecks::annotationSidebarProjectionKeepsDocumentOrderAndReplyRoots() {
        QQmlEngine engine;QQmlComponent component(&engine);component.setData(R"QML(import QtQml
import "qrc:/qml/AnnotationSidebar.js" as SidebarProjection
QtObject {
    property string currentKey:"current"
    property var result:SidebarProjection.rows([
        {annotation:{id:"own",page:0,foreign:false},rootID:"own",depth:0,sectionPage:0,sectionKey:"1",orphanReason:""},
        {annotation:{id:"own-reply",page:1,foreign:true,is_reply:true},rootID:"own",depth:1,sectionPage:0,sectionKey:"1",orphanReason:""},
        {annotation:{id:"pdf",page:0,foreign:true},rootID:"pdf",depth:0,sectionPage:0,sectionKey:"1",orphanReason:""},
        {annotation:{id:"pdf-reply",page:1,foreign:true,is_reply:true},rootID:"pdf",depth:2,sectionPage:0,sectionKey:"1",orphanReason:""},
        {annotation:{id:"orphan",page:1,foreign:true,is_reply:true},rootID:"orphan",depth:0,sectionPage:1,sectionKey:"2",orphanReason:"missing"}
    ],{"0":{input_key:"current",groups:[{id:"0:0:5",page:0,text:"public",members:[{id:"own",start:0,end:3},{id:"pdf",start:1,end:4}]}]}},{"0":currentKey})
})QML",QUrl("qrc:/projection-fixture.qml"));QScopedPointer<QObject> fixture(component.create());QVERIFY2(fixture,qPrintable(component.errorString()));
        const auto rows=[&]{return fixture->property("result").value<QJSValue>().toVariant().toList();};
        const auto merged=rows();QCOMPARE(merged.size(),4);const auto group=merged.first().toMap();QCOMPARE(group.value("annotation").toMap().value("id").toString(),QString("pdf"));QCOMPARE(group.value("sourceIDs").toStringList(),QStringList({"pdf","own"}));const auto marks=group.value("passage").toMap().value("marks").toList();QCOMPARE(marks.first().toMap().value("source").toMap().value("annotation").toMap().value("id").toString(),QString("pdf"));QCOMPARE(merged[1].toMap().value("annotation").toMap().value("id").toString(),QString("pdf-reply"));QCOMPARE(merged[2].toMap().value("annotation").toMap().value("id").toString(),QString("own-reply"));QCOMPARE(merged[1].toMap().value("sectionPage").toInt(),0);QCOMPARE(merged[1].toMap().value("annotation").toMap().value("page").toInt(),1);QCOMPARE(merged.last().toMap().value("orphanReason").toString(),QString("missing"));
        fixture->setProperty("currentKey","new-source");QCOMPARE(rows().size(),5);for(const auto &row:rows())QVERIFY(row.toMap().value("passage").isNull());
    }

void ReaderChecks::annotationCreatedDatesUseNativeLocaleAndRejectInvalidInstants() {
        ReaderController reader;
        const auto english=reader.formattedAnnotationDate(43200,"en_US");QVERIFY(!english.contains("error"));QVERIFY(english.value("text").toString().contains("2001"));
        const auto chinese=reader.formattedAnnotationDate(43200,"zh_CN");QVERIFY(!chinese.contains("error"));QVERIFY(chinese.value("text").toString()!=english.value("text").toString());
        QVERIFY(reader.formattedAnnotationDate(std::numeric_limits<double>::quiet_NaN(),"en_US").contains("error"));
        QVERIFY(reader.formattedAnnotationDate(1e30,"en_US").contains("error"));QVERIFY(reader.formattedAnnotationDate(43200,QString(129,'x')).contains("error"));
    }

void ReaderChecks::nativePassageOffsetProjectionRejectsOversizedDocumentsBeforeMapping() {
        QTextDocument document;document.setPlainText(QString((1<<20)+1,QLatin1Char('x')));
        QVERIFY(ReadingTextGeometry::sourceBoundaries(&document,document.toPlainText()).isEmpty());
        document.setPlainText(QString::fromUtf8("A\r\n🙂"));const auto offsets=ReadingTextGeometry::sourceBoundaries(&document,QString::fromUtf8("A\r\n🙂"));QCOMPARE(offsets.size(),6);QCOMPARE(offsets[2],-1);QCOMPARE(offsets[4],-1);QCOMPARE(offsets.last(),4);
    }

void ReaderChecks::annotationPassageNativeTextKeepsInkAndSeparateDecorationColours() {
        QQuickWindow window;window.setColor(Qt::white);window.resize(480,300);window.show();
        AnnotationPassageText text(window.contentItem());text.setPosition({30,40});text.setWidth(360);text.setColor(QColor("#302B25"));QFont font=QGuiApplication::font();font.setPixelSize(18);text.setFont(font);const QString source=QString::fromUtf8("alpha beta 中文 👩‍🔬\r\nsecond line");text.setText(source);text.setHeight(100);QTRY_VERIFY(text.implicitHeight()>0);QTest::qWait(40);const auto plain=window.grabWindow();QVERIFY(!plain.isNull());
        text.setMarks({QVariantMap{{"kind","highlight"},{"start",0},{"end",5},{"color",QColor(255,0,0,80)}}});QTest::qWait(40);const auto highlighted=window.grabWindow();QVERIFY(!highlighted.isNull());QVERIFY(highlighted!=plain);QVERIFY(text.warning().isEmpty());const auto box=QTransform::fromScale(double(plain.width())/window.width(),double(plain.height())/window.height()).mapRect(text.mapRectToScene(text.boundingRect()));int ink=0;
        for(int y=int(box.top());y<std::min(int(box.bottom()),plain.height());++y)for(int x=int(box.left());x<std::min(int(box.right()),plain.width());++x){const auto pixel=plain.pixelColor(x,y);if(pixel==text.color()){++ink;QCOMPARE(highlighted.pixelColor(x,y),pixel);}}QVERIFY(ink>20);
        const auto chinese=source.indexOf(QString::fromUtf8("中文"));QVERIFY(chinese>0);text.setMarks({QVariantMap{{"kind","underline"},{"start",0},{"end",10},{"color",QColor(Qt::blue)}},QVariantMap{{"kind","strikeout"},{"start",0},{"end",5},{"color",QColor(Qt::green)}},QVariantMap{{"kind","highlight"},{"start",chinese},{"end",chinese+2},{"color",QColor(255,0,0,80)}}});QTest::qWait(40);const auto decorated=window.grabWindow();int blue=0,green=0;for(int y=int(box.top());y<std::min(int(box.bottom()),decorated.height());++y)for(int x=int(box.left());x<std::min(int(box.right()),decorated.width());++x){const auto c=decorated.pixelColor(x,y);if(c.blue()>180 && c.red()<80 && c.green()<80)++blue;if(c.green()>100 && c.red()<80 && c.blue()<80)++green;}QVERIFY(blue>10);QVERIFY(green>10);QVERIFY(text.warning().isEmpty());
        const auto emoji=source.indexOf(QString::fromUtf8("👩"));text.setMarks({QVariantMap{{"kind","highlight"},{"start",emoji+1},{"end",emoji+2},{"color",QColor(Qt::red)}}});QTRY_VERIFY(!text.warning().isEmpty());text.setMarks({});QTRY_VERIFY(text.warning().isEmpty());QVariantList tooMany;for(int i=0;i<513;++i)tooMany.append(QVariantMap{{"kind","highlight"},{"start",0},{"end",1},{"color",QColor(Qt::red)}});text.setMarks(tooMany);QTRY_VERIFY(text.warning().contains("styles"));text.setMarks({});text.setText(QString(40000,QLatin1Char('x')));QTRY_VERIFY(text.clipped());QVERIFY(text.implicitHeight()<=2048);QCOMPARE(text.text().size(),40000);
        const auto capture=qEnvironmentVariable("LYRA_READER_PASSAGES_CAPTURE");if(!capture.isEmpty()){QVERIFY(QDir().mkpath(capture));QVERIFY(decorated.save(capture+"/passage-native-decorations.png"));}
    }

void ReaderChecks::annotationPassageSidebarGroupsMarksAndKeepsNotesReadOnly_data() {QTest::addColumn<QString>("theme");QTest::newRow("light")<<QString("light");QTest::newRow("dark")<<QString("dark");}

void ReaderChecks::annotationPassageSidebarGroupsMarksAndKeepsNotesReadOnly() {
        QFETCH(QString,theme);QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign).*"));QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto previous=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",previous);});qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",scratch.filePath("cache").toUtf8());const auto path=scratch.filePath("synthetic-grouped-passages.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));QFile file(path);QVERIFY(file.open(QIODevice::ReadOnly));const auto bytes=file.readAll();file.close();
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);window->resize(1100,820);readerSurfaceForTest(window)->setProperty("appearance",theme);readerSurfaceForTest(window)->setProperty("reduceMotion",true);MockChatServer sentinel;QVERIFY(sentinel.listen());readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",sentinel.baseUrl()},{"model","synthetic-sidebar-only"}});view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());reader->requestText(0);QTRY_VERIFY(reader->textPages().contains("0"));
        const auto chars=reader->textPages().value("0").toMap().value("chars").toList();const auto find=[&](const QString &word){const auto codes=word.toUcs4();for(int i=0;i+codes.size()<=chars.size();++i){bool same=true;for(int j=0;j<codes.size();++j)if(chars[i+j].toMap().value("unicode").toUInt()!=codes[j]){same=false;break;}if(same)return i;}return -1;};QStringList ids;const QStringList words{"quick","brown","fox"},kinds{"highlight","underline","strikeout"},colours{"#E8BC5580","#2572CCFF","#3D9860FF"};
        for(int i=0;i<3;++i) {
            const auto start=find(words[i]);QVERIFY(start>=0);
            const QVariantMap entry{{"kind",kinds[i]},{"page",0},{"start",start},{"end",start+words[i].size()-1},{"color",colours[i]},
                {"note",i<2?QString("Synthetic note %1").arg(i):QString{}}};
            reader->submit("mark_create",{{"entry",entry}});QTRY_COMPARE(reader->pendingCommands(),0);
            ids.append(reader->data().value("marks").toMap().value("annotations").toList().last().toMap().value("id").toString());
        }
        const auto before=reader->data().value("marks");QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showSidebar",Q_ARG(QVariant,"annotations")));auto *list=window->findChild<QQuickItem *>("annotationThreadList");QVERIFY(list);QTRY_VERIFY(reader->annotationPassages().value("0").toMap().value("groups").toList().size()==1);QTRY_COMPARE(list->property("count").toInt(),1);AnnotationPassageText *passage=nullptr;const auto visiblePassage=[&]{const auto groups=reader->annotationPassages().value("0").toMap().value("groups").toList();if(groups.isEmpty())return static_cast<AnnotationPassageText *>(nullptr);return qobject_cast<AnnotationPassageText *>(visualItem(window->contentItem(),"annotationPassage_"+groups.first().toMap().value("id").toString()));};QTRY_VERIFY((passage=visiblePassage()));QCOMPARE(passage->marks().size(),3);QVERIFY(passage->text().contains("quick brown fox"));QVERIFY(passage->warning().isEmpty());
        auto *header=visualItem(window->contentItem(),"annotationPageHeader_1");QVERIFY(header);auto *name=QAccessible::queryAccessibleInterface(header);QVERIFY(name && name->text(QAccessible::Name).contains("3 annotations"));window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);header->forceActiveFocus(Qt::TabFocusReason);
        auto *headerFocus=visualItem(header,"annotationPageHeaderFocus_1");QVERIFY(headerFocus);QTRY_VERIFY(headerFocus->isVisible());QCOMPARE(QQmlProperty::read(headerFocus,"border.width").toInt(),2);
        QTest::keyClick(window,Qt::Key_Space);QTRY_VERIFY(!passage->isVisible());QTest::keyClick(window,Qt::Key_Space);QTRY_VERIFY(passage->isVisible());
        auto *focusedRow=visualItem(window->contentItem(),"annotationThreadRow_"+ids.first());QVERIFY(focusedRow);focusedRow->forceActiveFocus(Qt::TabFocusReason);
        auto *rowFocus=visualItem(focusedRow,"annotationThreadFocus_"+ids.first());QVERIFY(rowFocus);QTRY_VERIFY(rowFocus->isVisible());QVERIFY(!headerFocus->isVisible());
        auto *note=visualItem(window->contentItem(),"annotationPassageNote_"+ids[1]);QVERIFY(note && note->isVisible());note->forceActiveFocus(Qt::TabFocusReason);auto *noteFocus=visualItem(note,"annotationPassageNoteFocus_"+ids[1]);QVERIFY(noteFocus);QTRY_VERIFY(noteFocus->isVisible());QVERIFY(!rowFocus->isVisible());QTest::keyClick(window,Qt::Key_Space);auto *body=window->findChild<QQuickItem *>("annotationNoteBody");QVERIFY(body);QTRY_VERIFY(body->isVisible());QVERIFY(body->property("readOnly").toBool());QCOMPARE(body->property("text").toString(),QString("Synthetic note 1"));QCOMPARE(reader->data().value("marks"),before);QCOMPARE(reader->pendingCommands(),0);QTest::keyClick(window,Qt::Key_Escape);QTRY_VERIFY(!body->isVisible());
        const auto capture=qEnvironmentVariable("LYRA_READER_PASSAGES_CAPTURE");if(!capture.isEmpty()){QVERIFY(QDir().mkpath(capture));QVERIFY(window->grabWindow().save(capture+"/passage-grouped-"+theme+".png"));}
        // Supply a long public view-model passage without changing the PDF or the
        // shared query. Extraction/cluster correctness is covered by the Rust fixture.
        auto *rowItem=visualItem(window->contentItem(),"annotationThreadRow_"+ids.first());QVERIFY(rowItem);
        const auto rawPayload=rowItem->property("modelData");auto payload=rawPayload.metaType()==QMetaType::fromType<QJSValue>() ? rawPayload.value<QJSValue>().toVariant().toMap() : rawPayload.toMap();QVERIFY(!payload.isEmpty());
        auto group=payload.value("passage").toMap();
        const auto longText=group.value("text").toString()+QString::fromUtf8("\nLiteral 中文 🙂 ")+QString("<img src='%1/unexpected'> ").arg(sentinel.baseUrl())+QString("bounded passage ").repeated(3000);
        group.insert("text",longText);payload.insert("passage",group);QVERIFY(QQmlProperty::write(rowItem,"modelData",payload));
        QTRY_COMPARE(passage->text(),longText);QTRY_VERIFY(passage->clipped());auto *full=visualItem(rowItem,"annotationFullContext_"+ids.first());QVERIFY(full);QTRY_VERIFY(full->isVisible());QTRY_VERIFY(list->property("contentHeight").toDouble()>list->height());list->setProperty("contentY",std::max(0.,list->property("contentHeight").toDouble()-list->height()));
        full->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(window,Qt::Key_Space);auto *dialog=window->findChild<QObject *>("annotationContextDialog");QVERIFY(dialog);QTRY_VERIFY(dialog->property("visible").toBool());auto *contextText=window->findChild<QQuickItem *>("annotationFullContextText");QVERIFY(contextText);QCOMPARE(contextText->property("text").toString(),longText);QVERIFY(contextText->property("readOnly").toBool() && contextText->property("selectByKeyboard").toBool());contextText->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(window,Qt::Key_A,Qt::ControlModifier);QTest::keyClick(window,Qt::Key_C,Qt::ControlModifier);QCOMPARE(QGuiApplication::clipboard()->text(),longText);QCOMPARE(reader->data().value("marks"),before);QCOMPARE(sentinel.requests.size(),0);
        const auto moved=find("Mixed");QVERIFY(moved>=0);reader->submit("mark_update",{{"id",ids[2]},{"patch",QVariantMap{{"start",moved},{"end",moved+4}}}});QTRY_COMPARE(reader->pendingCommands(),0);QTRY_COMPARE(reader->annotationPassages().value("0").toMap().value("groups").toList().size(),2);QTRY_COMPARE(list->property("count").toInt(),2);QTRY_VERIFY(!dialog->property("visible").toBool());QCOMPARE(sentinel.requests.size(),0);QVERIFY(file.open(QIODevice::ReadOnly));QCOMPARE(file.readAll(),bytes);
        const auto oldGeneration=reader->documentGeneration();reader->openFile(QUrl::fromLocalFile(path));QTRY_VERIFY(!reader->loading() && reader->documentGeneration()!=oldGeneration);QTRY_COMPARE(reader->pendingCommands(),0);const auto reopened=reader->data().value("marks");
        const auto noteRow=payload.value("passage").toMap().value("marks").toList()[1].toMap().value("source");
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openSidebarPassageNote",Q_ARG(QVariant,noteRow),Q_ARG(QVariant,QVariant::fromValue(reader)),Q_ARG(QVariant,oldGeneration)));auto *paper=window->findChild<QObject *>("annotationNotePaperController");QVERIFY(paper && !paper->property("opened").toBool());QCOMPARE(reader->data().value("marks"),reopened);
        const QVariantMap oldContext{{"id",ids.first()},{"page",0},{"context",longText},{"sourceIDs",ids}};auto *sidebar=window->findChild<QObject *>("readerSidebar");QVERIFY(sidebar);QVERIFY(QMetaObject::invokeMethod(sidebar,"openContext",Q_ARG(QVariant,oldContext),Q_ARG(QVariant,QVariant::fromValue(reader)),Q_ARG(QVariant,oldGeneration)));QVERIFY(!dialog->property("visible").toBool());
    }

void ReaderChecks::annotationPassageSidebarKeepsQuotesLocalReadableAndRevisionScoped_data() {
        QTest::addColumn<QString>("theme");QTest::newRow("light")<<QString("light");QTest::newRow("dark")<<QString("dark");
    }

void ReaderChecks::annotationPassageSidebarKeepsQuotesLocalReadableAndRevisionScoped() {
        QFETCH(QString,theme);QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto previous=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",previous);});qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",scratch.filePath("cache").toUtf8());
        const auto path=scratch.filePath("synthetic-passages.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));QFile file(path);QVERIFY(file.open(QIODevice::ReadOnly));const auto original=file.readAll();file.close();MockChatServer sentinel;QVERIFY(sentinel.listen());
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;readerSurfaceForTest(window)->setProperty("appearance",theme);readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",sentinel.baseUrl()},{"model","synthetic-passages"}});view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(!reader->loading() && reader->pageCount()==1 && !reader->pendingCommands());reader->requestText(0);QTRY_VERIFY(reader->textPages().contains("0"));
        const auto chars=reader->textPages().value("0").toMap().value("chars").toList();const auto find=[&](QString word){const auto wanted=word.toUcs4();for(int start=0;start+wanted.size()<=chars.size();++start){bool match=true;for(int j=0;j<wanted.size();++j)if(chars[start+j].toMap().value("unicode").toUInt()!=wanted[j]){match=false;break;}if(match)return start;}return -1;};const int first=find("quick"),second=find("brown");QVERIFY(first>=0 && second>=0);
        reader->submit("mark_create",{{"entry",QVariantMap{{"kind","highlight"},{"page",0},{"start",first},{"end",first+4},{"color","#E8BC5580"},{"note","Synthetic note"}}}});QTRY_COMPARE(reader->pendingCommands(),0);const auto mark=reader->data().value("marks").toMap().value("annotations").toList().first().toMap();const auto id=mark.value("id").toString();const auto before=reader->data().value("marks");
        QVERIFY(reader->annotationPassages().isEmpty());QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showSidebar",Q_ARG(QVariant,"annotations")));
        const auto row=[&]{return reader->annotationPassages().value("0").toMap().value("entries").toMap().value(id).toMap();};QTRY_COMPARE_WITH_TIMEOUT(row().value("quote").toString(),QString("quick"),10000);QVERIFY(row().value("context").toString().contains("brown fox"));QCOMPARE(reader->data().value("marks"),before);QCOMPARE(sentinel.requests.size(),0);
        const auto groups=reader->annotationPassages().value("0").toMap().value("groups").toList();QCOMPARE(groups.size(),1);
        auto *label=qobject_cast<AnnotationPassageText *>(visualItem(window->contentItem(),"annotationPassage_"+groups.first().toMap().value("id").toString()));QVERIFY(label && label->isVisible());QCOMPARE(label->text(),row().value("context").toString());QCOMPARE(label->marks().size(),1);QVERIFY(label->warning().isEmpty());
        const auto capture=qEnvironmentVariable("LYRA_READER_PASSAGES_CAPTURE");if(!capture.isEmpty()){QVERIFY(QDir().mkpath(capture));QTest::qWait(80);QVERIFY(window->grabWindow().save(capture+"/passage-sidebar-"+theme+".png"));}
        auto *full=visualItem(window->contentItem(),"annotationFullContext_"+id);QVERIFY(full && !full->isVisible());
        reader->submit("mark_update",{{"id",id},{"patch",QVariantMap{{"start",second},{"end",second+4}}}});QTRY_COMPARE(reader->pendingCommands(),0);QTRY_COMPARE_WITH_TIMEOUT(row().value("quote").toString(),QString("brown"),10000);QCOMPARE(sentinel.requests.size(),0);QVERIFY(file.open(QIODevice::ReadOnly));QCOMPARE(file.readAll(),original);file.close();
        const auto generation=reader->documentGeneration();reader->openFile(QUrl::fromLocalFile(root+"/tests/fixtures/multipage.pdf"));QTRY_VERIFY(!reader->loading() && reader->documentGeneration()!=generation && reader->pageCount()==3);QTRY_VERIFY(reader->annotationPassages().isEmpty());QCOMPARE(sentinel.requests.size(),0);
    }

void ReaderChecks::annotationPassageQueriesRejectLateReadersAndKeepTheDocumentModelPrivate() {
        ReaderController reader;reader.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));QTRY_VERIFY(!reader.loading() && reader.pageCount()==1 && !reader.pendingCommands());const auto before=reader.data();
        reader.requestAnnotationPassages(0,QVariantList{QVariantMap{{"id","synthetic"},{"start",0},{"end",5},{"regions",QVariantList{}}}});QTRY_VERIFY_WITH_TIMEOUT(reader.annotationPassages().value("0").toMap().value("entries").toMap().contains("synthetic"),10000);QCOMPARE(reader.data(),before);
        std::weak_ptr<NativeRasterSource> weak=reader.renderSource();reader.requestAnnotationPassages(0,QVariantList{QVariantMap{{"id","old"},{"start",2},{"end",7},{"regions",QVariantList{}}}});reader.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/multipage.pdf"));QTRY_VERIFY(!reader.loading() && reader.pageCount()==3);QVERIFY(reader.annotationPassages().isEmpty());QTRY_VERIFY_WITH_TIMEOUT(weak.expired(),10000);
    }

void ReaderChecks::inplaceTranslationChipsKeepMacSurfacesAndIndependentActions_data() {
        QTest::addColumn<QString>("theme");QTest::newRow("light")<<QString("light");QTest::newRow("dark")<<QString("dark");
    }

void ReaderChecks::inplaceTranslationChipsKeepMacSurfacesAndIndependentActions() {
        QFETCH(QString,theme);QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign).*"));
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);window->resize(900,650);readerSurfaceForTest(window)->setProperty("appearance",theme);
        QQmlComponent component(&view.engine,QUrl("qrc:/qml/TranslationChip.qml"));QScopedPointer<QObject> object(component.createWithInitialProperties({{"app",QVariant::fromValue(readerSurfaceForTest(window))}}));QVERIFY2(object,qPrintable(component.errorString()));auto *chip=qobject_cast<QQuickItem *>(object.data());QVERIFY(chip);chip->setParentItem(window->contentItem());chip->setPosition({40,220});chip->setZ(1000);
        auto *primary=visualItem(chip,"translationPrimary"),*full=visualItem(chip,"translationDisclosure");auto *colors=readerSurfaceForTest(window)->property("colors").value<QObject *>();QVERIFY(primary && full && colors);
        QCOMPARE(chip->height(),22.);QVERIFY(chip->width()>=48);QCOMPARE(chip->property("radius").toDouble(),5.);QCOMPARE(QQmlProperty(chip,"border.width").read().toDouble(),1.);QCOMPARE(primary->position(),QPointF(7,1));QCOMPARE(primary->height(),20.);QCOMPARE(QQmlProperty(primary,"font.pixelSize").read().toInt(),10);QCOMPARE(QQmlProperty(primary,"font.weight").read().toInt(),int(QFont::Medium));QVERIFY(!full->isVisible());
        QTest::mouseMove(window,QPoint(5,5),20);QCOMPARE(chip->property("color").value<QColor>(),colors->property("accentSoft").value<QColor>());
        const auto plainWidth=chip->width();chip->setProperty("clipped",true);QTRY_VERIFY(full->isVisible());QCOMPARE(chip->width(),plainWidth+18);const auto disclosedWidth=chip->width();chip->setVisible(false);QCOMPARE(chip->width(),disclosedWidth);chip->setVisible(true);QCOMPARE(chip->width(),disclosedWidth);
        QSignalSpy toggles(chip,SIGNAL(toggleRequested())),disclosures(chip,SIGNAL(disclosureRequested()));QVERIFY(toggles.isValid() && disclosures.isValid());window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);primary->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(window,Qt::Key_Space);QCOMPARE(toggles.size(),1);QCOMPARE(disclosures.size(),0);
        auto *accessible=QAccessible::queryAccessibleInterface(primary);QVERIFY(accessible);QCOMPARE(accessible->text(QAccessible::Name),QString("Show original text"));chip->setProperty("original",true);QVERIFY(!full->isVisible());QCOMPARE(primary->property("text").toString(),QString("Translate"));QCOMPARE(accessible->text(QAccessible::Name),QString("Show the cached translation"));QCOMPARE(chip->property("color").value<QColor>(),colors->property("raisedBg").value<QColor>());QTest::keyClick(window,Qt::Key_Space);QCOMPARE(toggles.size(),2);QCOMPARE(disclosures.size(),0);
        chip->setProperty("original",false);QTRY_VERIFY(full->isVisible());full->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(window,Qt::Key_Space);QCOMPARE(disclosures.size(),1);QCOMPARE(toggles.size(),2);auto *disclosureAccessible=QAccessible::queryAccessibleInterface(full);QVERIFY(disclosureAccessible);QCOMPARE(disclosureAccessible->text(QAccessible::Name),QString("Show full translation"));
        QTest::mouseMove(window,primary->mapToScene({primary->width()/2,10}).toPoint(),20);QTRY_VERIFY(primary->property("hovered").toBool());QCOMPARE(chip->property("color").value<QColor>(),colors->property("hoverBg").value<QColor>());QVERIFY(qAbs(QQmlProperty(chip,"border.color").read().value<QColor>().alphaF()-.8)<.01);
        const auto evidence=qEnvironmentVariable("LYRA_READER_INLINE_CHIP_EVIDENCE");if(!evidence.isEmpty()){QVERIFY(QDir().mkpath(evidence));QVERIFY(window->grabWindow().save(evidence+"/chip-controls-"+theme+".png"));}
    }

void ReaderChecks::inplaceTranslationChipsShowPendingAndFailureWithoutImplicitSend_data() {
        QTest::addColumn<QString>("theme");QTest::newRow("light")<<QString("light");QTest::newRow("dark")<<QString("dark");
    }

void ReaderChecks::inplaceTranslationChipsShowPendingAndFailureWithoutImplicitSend() {
        QFETCH(QString,theme);QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign).*"));NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);window->resize(900,650);readerSurfaceForTest(window)->setProperty("appearance",theme);
        QQmlComponent component(&view.engine,QUrl("qrc:/qml/TranslationChip.qml"));QScopedPointer<QObject> object(component.createWithInitialProperties({{"app",QVariant::fromValue(readerSurfaceForTest(window))}}));QVERIFY2(object,qPrintable(component.errorString()));auto *chip=qobject_cast<QQuickItem *>(object.data());QVERIFY(chip);chip->setParentItem(window->contentItem());chip->setPosition({40,220});chip->setZ(1000);QVERIFY(chip->setProperty("phase","translating"));chip->setProperty("clipped",true);
        auto *primary=visualItem(chip,"translationPrimary"),*cancel=visualItem(chip,"translationCancel"),*full=visualItem(chip,"translationDisclosure");auto *colors=readerSurfaceForTest(window)->property("colors").value<QObject *>();QVERIFY(primary && cancel && full && colors);QTest::mouseMove(window,QPoint(5,5),20);QCOMPARE(chip->property("color").value<QColor>(),colors->property("raisedBg").value<QColor>());QVERIFY(!primary->isEnabled());QCOMPARE(primary->property("text").toString(),QString("Translating…"));QVERIFY(cancel->isVisible() && cancel->isEnabled());QVERIFY(!full->isVisible());QCOMPARE(chip->height(),22.);QCOMPARE(cancel->height(),20.);QCOMPARE(cancel->width(),16.);
        QSignalSpy cancelled(chip,SIGNAL(cancelRequested())),retried(chip,SIGNAL(retryRequested())),toggled(chip,SIGNAL(toggleRequested()));QVERIFY(cancelled.isValid() && retried.isValid() && toggled.isValid());window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);cancel->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(window,Qt::Key_Space);QCOMPARE(cancelled.size(),1);QCOMPARE(retried.size(),0);QCOMPARE(toggled.size(),0);QVERIFY(chip->setProperty("cancelPending",true));QVERIFY(!cancel->isEnabled());QTest::keyClick(window,Qt::Key_Space);QCOMPARE(cancelled.size(),1);
        QVERIFY(chip->setProperty("phase","failed"));chip->setProperty("cancelPending",false);chip->setProperty("errorMessage","Synthetic failure; no answer was cached.");QVERIFY(!cancel->isVisible() && !full->isVisible() && primary->isEnabled());QCOMPARE(primary->property("text").toString(),QString("Retry translation"));auto *accessible=QAccessible::queryAccessibleInterface(primary);QVERIFY(accessible);QVERIFY(accessible->text(QAccessible::Description).contains("Synthetic failure"));primary->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(window,Qt::Key_Space);QCOMPARE(retried.size(),1);QCOMPARE(toggled.size(),0);QCOMPARE(cancelled.size(),1);
        const auto evidence=qEnvironmentVariable("LYRA_READER_INLINE_CHIP_EVIDENCE");if(!evidence.isEmpty()){QVERIFY(QDir().mkpath(evidence));QVERIFY(window->grabWindow().save(evidence+"/chip-failed-"+theme+".png"));}
    }

void ReaderChecks::inplaceTranslationRowsCancelIndividuallyAndRetryOnlyAfterPreview() {
        QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign).*"));QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto previous=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",previous);});qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",scratch.filePath("cache").toUtf8());const auto path=scratch.filePath("synthetic-six-translations.pdf");
        {QPdfWriter writer(path);writer.setResolution(72);writer.setPageSize(QPageSize(QSizeF(612,792),QPageSize::Point));writer.setPageMargins(QMarginsF(0,0,0,0));QPainter painter(&writer);QVERIFY(painter.isActive());auto font=QGuiApplication::font();font.setPixelSize(12);painter.setFont(font);for(int i=0;i<6;++i)painter.drawText(QPointF(40,80+i*70),QString("Public synthetic paragraph %1 for an independent translation.").arg(i));QVERIFY(painter.end());}
        QFile pdf(path);QVERIFY(pdf.open(QIODevice::ReadOnly));const auto original=pdf.readAll();pdf.close();MockChatServer server;QVERIFY(server.listen());QByteArray firstBody,failedBody;bool retrying=false;
        server.responder=[&](const QByteArray &body){if(retrying || body==firstBody)return MockChatServer::Response{{MockChatServer::delta({{"content","Complete cached synthetic answer."}}),QByteArray("data: [DONE]\n\n")},0};if(body==failedBody)return MockChatServer::Response{{QByteArray(R"({"error":{"message":"Synthetic retryable failure."}})")},0,503};return MockChatServer::Response{{MockChatServer::delta({{"content","Partial answer must not replace the source."}}),QByteArray("data: [DONE]\n\n")},0,200,true};};
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);window->resize(1200,900);readerSurfaceForTest(window)->setProperty("reduceMotion",true);readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic-single-row"},{"language","French"}});view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());reader->requestText(0);QTRY_VERIFY(reader->textPages().contains("0"));QTRY_COMPARE(reader->pendingCommands(),0);reader->setAiInput("language","French");const auto chars=reader->textPages().value("0").toMap().value("chars").toList();QVERIFY(!chars.isEmpty());
        const QVariantMap request{{"action","TranslateSelection"},{"current_page",0},{"selection",QVariantMap{{"page",0},{"start",0},{"end",chars.size()-1}}},{"question",QVariant{}},{"language","French"},{"history",QVariantList{}},{"region",QVariant{}},{"base_url",server.baseUrl()},{"model","synthetic-single-row"},{"temperature",QVariant{}},{"max_tokens",QVariant{}},{"reasoning_mode","default"},{"reasoning_encoding","none"},{"document_knowledge",false},{"document_knowledge_text",QVariant{}},{"document_knowledge_pages",QVariantList{}}};
        QVERIFY(reader->prepareInplaceTranslation(request));QTRY_COMPARE(reader->pendingCommands(),0);const auto plan=reader->aiState().value("plan").toMap();const auto parts=plan.value("parts").toList();const auto initial=reader->translationState().value("rows").toList();QCOMPARE(parts.size(),6);QCOMPARE(initial.size(),6);QStringList ids;for(const auto &row:initial)ids.append(row.toMap().value("id").toString());firstBody=parts[0].toMap().value("wire_body").toString().toUtf8();failedBody=parts[1].toMap().value("wire_body").toString().toUtf8();QVERIFY(server.requests.isEmpty());QVERIFY(!visualItem(window->contentItem(),"translationCancel"));QVERIFY(reader->startAi("local",plan));
        const auto state=[&](int index){for(const auto &value:reader->translationState().value("rows").toList()){const auto row=value.toMap();if(row.value("id").toString()==ids[index])return row.value("state").toString();}return QString{};};
        const auto entry=[&](int index){return visualItem(window->contentItem(),"translationEntry_"+ids[index]);};
        QTRY_COMPARE_WITH_TIMEOUT(state(0),QString("ready"),15000);QTRY_COMPARE(state(1),QString("failed"));QTRY_COMPARE(server.requests.size(),5);QCOMPARE(state(5),QString("queued"));QCOMPARE(state(2),QString("sending"));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"applyFit",Q_ARG(QVariant,"page"),Q_ARG(QVariant,0)));QVERIFY(settleReaderViewport(window));QVERIFY(settleRasterWork(reader));
        auto *pending=entry(2);QVERIFY(pending);auto *pendingChip=visualItem(pending,"translationChip");QVERIFY(pendingChip && pendingChip->isVisible());QCOMPARE(pendingChip->property("stage").toString(),QString("translating"));QVERIFY(!visualItem(pending,"inplaceTranslationText"));auto *failed=entry(1);QVERIFY(failed);auto *failedChip=visualItem(failed,"translationChip");QVERIFY(failedChip && !visualItem(failedChip,"translationPrimary")->isEnabled());const auto snapshots=qEnvironmentVariable("LYRA_READER_INLINE_CHIP_EVIDENCE");if(!snapshots.isEmpty()){QVERIFY(QDir().mkpath(snapshots));QVERIFY(window->grabWindow().save(snapshots+"/single-row-pending.png"));}
        const auto wholeAction=reader->translationSelectionAction(0,0,chars.size()-1,"French","synthetic-single-row");QCOMPARE(wholeAction.value("kind").toInt(),int(ReaderController::CancelSelectionTranslation));QCOMPARE(wholeAction.value("ids").toStringList().size(),4);
        const auto failedTarget=initial[1].toMap().value("target").toMap();QCOMPARE(reader->translationSelectionAction(0,failedTarget.value("start").toInt(),failedTarget.value("end").toInt(),"French","synthetic-single-row").value("kind").toInt(),int(ReaderController::RetrySelectionTranslation));
        const auto queuedTarget=initial[5].toMap().value("target").toMap();readerSurfaceForTest(window)->setProperty("selection",QVariantMap{{"page",0},{"start",queuedTarget.value("start")},{"end",queuedTarget.value("end")}});QCOMPARE(readerSurfaceForTest(window)->property("translationSelectionTitle").toString(),QString("Cancel Translation"));QVariant queuedCancelled;QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"performTranslationAction",Q_RETURN_ARG(QVariant,queuedCancelled),Q_ARG(QVariant,readerSurfaceForTest(window)->property("translationSelectionContext").value<QJSValue>().toVariant())));QVERIFY(queuedCancelled.toBool());QTRY_COMPARE(state(5),QString("cancelled"));QCOMPARE(server.requests.size(),5);
        QVERIFY(entry(0));QPointer<QQuickItem> nativeText(visualItem(entry(0),"inplaceTranslationText"));QVERIFY(nativeText);window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);nativeText->forceActiveFocus(Qt::MouseFocusReason);QTest::keyClick(window,Qt::Key_A,Qt::ControlModifier);const auto selected=nativeText->property("selectedText").toString();QCOMPARE(selected,QString("Complete cached synthetic answer."));
        QVERIFY(!reader->cancelTranslation(ids[5]));QVERIFY(reader->cancelTranslation(ids[2]));QVERIFY(!reader->cancelTranslation(ids[2]));QTRY_COMPARE(state(2),QString("cancelled"));QTRY_VERIFY(!entry(2));QVERIFY(nativeText && nativeText->hasActiveFocus());QCOMPARE(nativeText->property("selectedText").toString(),selected);QCOMPARE(state(3),QString("sending"));QCOMPARE(state(4),QString("sending"));QCOMPARE(server.requests.size(),5);
        QVERIFY(entry(3));auto *cancel=visualItem(entry(3),"translationCancel");QVERIFY(cancel && cancel->isVisible());cancel->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(window,Qt::Key_Space);QTRY_COMPARE(state(3),QString("cancelled"));QCOMPARE(state(4),QString("sending"));QVERIFY(reader->cancelTranslation(ids[4]));QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("running").toBool(),15000);QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(reader->translationCancellingRows().isEmpty());QCOMPARE(reader->translationOverlays().size(),1);if(!snapshots.isEmpty())QVERIFY(window->grabWindow().save(snapshots+"/single-row-failed.png"));QCOMPARE(server.requests.size(),5);QVERIFY(server.maximumActiveRequests<=3);
        QVERIFY(entry(1));failedChip=visualItem(entry(1),"translationChip");QVERIFY(failedChip);auto *retry=visualItem(failedChip,"translationPrimary");QVERIFY(retry && retry->isEnabled());retry->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(window,Qt::Key_Space);QTRY_VERIFY(readerSurfaceForTest(window)->property("aiPanelVisible").toBool());QTRY_COMPARE(reader->pendingCommands(),0);const auto retryPlan=reader->aiState().value("plan").toMap();QCOMPARE(retryPlan.value("kind").toString(),QString("inplace_translation"));QCOMPARE(retryPlan.value("parts").toList().size(),1);QCOMPARE(server.requests.size(),5);const auto retryBody=retryPlan.value("parts").toList().first().toMap().value("wire_body").toString().toUtf8();QVERIFY(!retryBody.isEmpty());
        retrying=true;QVERIFY(reader->startAi("local",retryPlan));QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("running").toBool(),15000);QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(server.requests.size(),6);const auto sent=server.requests.last();QCOMPARE(sent.mid(sent.indexOf("\r\n\r\n")+4),retryBody);QCOMPARE(reader->translationOverlays().size(),2);QVERIFY(!reader->hasUnsavedChanges());QVERIFY(pdf.open(QIODevice::ReadOnly));QCOMPARE(pdf.readAll(),original);
        const auto evidence=qEnvironmentVariable("LYRA_READER_INLINE_CHIP_EVIDENCE");if(!evidence.isEmpty()){QVERIFY(QDir().mkpath(evidence));QVERIFY(window->grabWindow().save(evidence+"/single-row-retry.png"));}
        // A direct observer may reopen the document while cancellation is being
        // announced, before a worker command can acquire ownership of the old row.
        retrying=false;firstBody.clear();failedBody.clear();QVERIFY(reader->prepareInplaceTranslation(request));QTRY_COMPARE(reader->pendingCommands(),0);const auto ownerPlan=reader->aiState().value("plan").toMap();QCOMPARE(ownerPlan.value("parts").toList().size(),4);QVERIFY(reader->startAi("local",ownerPlan));QTRY_COMPARE(state(2),QString("sending"));const auto oldGeneration=reader->documentGeneration();bool replaced=false;
        const auto connection=connect(reader,&ReaderController::translationsChanged,this,[&]{if(!replaced && reader->translationCancellingRows().contains(ids[2])){replaced=true;reader->openFile(QUrl::fromLocalFile(path));}});
        QVERIFY(!reader->cancelTranslation(ids[2]));disconnect(connection);QVERIFY(replaced);QTRY_VERIFY(reader->documentGeneration()!=oldGeneration && !reader->loading());QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(reader->translationCancellingRows().isEmpty());QVERIFY(!reader->aiState().value("running").toBool());QTRY_COMPARE_WITH_TIMEOUT(server.activeRequests,0,15000);reader->inspectTranslations(0);QTRY_COMPARE(reader->pendingCommands(),0);QTRY_COMPARE(reader->translationOverlays().size(),2);
    }
