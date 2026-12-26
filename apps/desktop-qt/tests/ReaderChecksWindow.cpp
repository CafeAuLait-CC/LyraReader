#include "ReaderChecks.h"
#include "ReaderChecksSupport.h"
#include <QLockFile>
#include <QInputMethodEvent>

void ReaderChecks::securePdfPasswordPromptRetriesTheSharedTypedFailure_data() {
    QTest::addColumn<bool>("dark");QTest::addColumn<QString>("fixture");
    QTest::newRow("rc4-light")<<false<<QString("password-protected.pdf");
    QTest::newRow("rc4-dark-narrow")<<true<<QString("password-protected.pdf");
    QTest::newRow("aes256-light")<<false<<QString("password-inline-aes256.pdf");
    QTest::newRow("aes256-dark-narrow")<<true<<QString("password-inline-aes256.pdf");
}
void ReaderChecks::securePdfPasswordPromptRetriesTheSharedTypedFailure() {
    QFETCH(bool,dark);QFETCH(QString,fixture);
    QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign|Cannot assign).*"));
    ReadingPreferenceGuard preferences;QTemporaryDir scratch;QVERIFY(scratch.isValid());
    const auto path=scratch.filePath("synthetic-password.pdf");
    QVERIFY(QFile::copy(root+"/tests/fixtures/"+fixture,path));
    QFile source(path);QVERIFY(source.open(QIODevice::ReadOnly));const auto original=source.readAll();source.close();
    NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;
    readerSurfaceForTest(window)->setProperty("reduceMotion",true);readerSurfaceForTest(window)->setProperty("appearance",dark?"dark":"light");
    if(dark)window->resize(640,520);
    view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/multipage.pdf"));
    auto *prior=view.workspace.activeReader();QTRY_VERIFY(prior->pageCount()==3 && !prior->pendingCommands());
    view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
    QTRY_VERIFY(reader->passwordRequired() && !reader->loading());QVERIFY(!reader->wrongPassword());
    auto *prompt=window->findChild<QObject *>("pdfPasswordScreen");
    auto *field=window->findChild<QQuickItem *>("pdfPasswordField");
    auto *error=window->findChild<QObject *>("pdfPasswordInlineError");QVERIFY(prompt && field && error);
    QTRY_VERIFY(prompt->property("visible").toBool());QCOMPARE(field->property("echoMode").toInt(),2);
    auto *unlock=window->findChild<QQuickItem *>("pdfPasswordUnlock");QVERIFY(unlock);
    auto *layout=window->findChild<QQuickItem *>("pdfPasswordLayout");QVERIFY(layout);
    QCOMPARE(unlock->property("text").toString(),QString("Unlock"));
    QTRY_COMPARE(prompt->property("width").toInt(),window->width());
    QTRY_COMPARE(prompt->property("height").toInt(),window->height());
    QCOMPARE(field->width(),352.);QCOMPARE(field->height(),42.);
    QVERIFY(!readerSurfaceForTest(window)->property("readerKeyboardEnabled").toBool());
    QVERIFY(!window->findChild<QObject *>("pdfPasswordCancel"));
    QSignalSpy opened(prompt,SIGNAL(opened()));QVERIFY(opened.isValid());
    const auto generation=reader->documentGeneration();
    QVERIFY(QMetaObject::invokeMethod(prompt,"submitPassword"));
    QTRY_VERIFY(!error->property("text").toString().isEmpty());QCOMPARE(reader->documentGeneration(),generation);
    field->setProperty("text","synthetic-wrong");QVERIFY(QMetaObject::invokeMethod(prompt,"submitPassword"));
    QTRY_VERIFY(reader->wrongPassword() && !reader->loading());
    QVERIFY(reader->passwordRequired());QCOMPARE(reader->pageCount(),0);
    QVERIFY(prompt->property("visible").toBool());QCOMPARE(opened.count(),0);
    QTRY_COMPARE(prompt->property("inlineError").toString(),QString("Invalid password"));
    QCOMPARE(field->property("text").toString(),QString("synthetic-wrong"));QCOMPARE(view.workspace.tabs().size(),2);
    // A secure Qt editor deliberately withholds selectedText; indices prove replacement.
    QTRY_COMPARE(field->property("selectionStart").toInt(),0);
    QTRY_COMPARE(field->property("selectionEnd").toInt(),QString("synthetic-wrong").size());
    // Public committed synthetic fixture value; never a user or provider credential.
    QInputMethodEvent committed;committed.setCommitString("lyra-reader-test-password");
    QCoreApplication::sendEvent(field,&committed);
    QTRY_VERIFY(prompt->property("inlineError").toString().isEmpty());
    QTest::keyClick(window,Qt::Key_Return);
    QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());
    QTRY_VERIFY(!prompt->property("visible").toBool());QVERIFY(!reader->passwordRequired());
    QVERIFY(field->property("text").toString().isEmpty());QCOMPARE(prior->pageCount(),3);
    reader->submit("document_info");QTRY_VERIFY(!reader->pendingCommands());
    QVERIFY(reader->data().value("document_info").toMap().value("is_encrypted").toBool());
    QTRY_VERIFY(reader->completedRasters()>0);
    QVERIFY(source.open(QIODevice::ReadOnly));QCOMPARE(source.readAll(),original);
    QSettings settings;QFile saved(settings.fileName());
    if(saved.open(QIODevice::ReadOnly))QVERIFY(!saved.readAll().contains("lyra-reader-test-password"));
}
void ReaderChecks::securePdfPasswordPromptRetiresItsOwnerAndLateResults_data() {
    QTest::addColumn<QString>("action");
    for(const auto *action:{"cancel","retry-cancel","tab","replace","close"})QTest::newRow(action)<<QString(action);
}
void ReaderChecks::securePdfPasswordPromptRetiresItsOwnerAndLateResults() {
    QFETCH(QString,action);
    QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign|Cannot assign).*"));
    ReadingPreferenceGuard preferences;QTemporaryDir scratch;QVERIFY(scratch.isValid());
    const auto path=scratch.filePath("synthetic-password.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/password-protected.pdf",path));
    NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;readerSurfaceForTest(window)->setProperty("reduceMotion",true);
    view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/multipage.pdf"));auto *prior=view.workspace.activeReader();
    QTRY_VERIFY(prior->pageCount()==3 && !prior->pendingCommands());
    view.workspace.openFile(QUrl::fromLocalFile(path));QPointer<ReaderController> reader=view.workspace.activeReader();
    QTRY_VERIFY(reader->passwordRequired() && !reader->loading());const auto generation=reader->documentGeneration();
    auto *prompt=window->findChild<QObject *>("pdfPasswordScreen");auto *field=window->findChild<QQuickItem *>("pdfPasswordField");
    QVERIFY(prompt && field);QTRY_VERIFY(prompt->property("visible").toBool());field->setProperty("text","synthetic-unsent");
    if(action=="tab") {
        view.workspace.selectTab(0);QTRY_VERIFY(!prompt->property("visible").toBool());
        QVERIFY(field->property("text").toString().isEmpty());
        QVERIFY(QMetaObject::invokeMethod(prompt,"submitPassword"));QCOMPARE(reader->documentGeneration(),generation);
        view.workspace.selectTab(1);QTRY_VERIFY(prompt->property("visible").toBool());
        QVERIFY(field->property("text").toString().isEmpty());
    } else if(action=="replace") {
        reader->openFile(QUrl::fromLocalFile(root+"/tests/fixtures/multipage.pdf"));
        QTRY_VERIFY(reader->pageCount()==3 && !reader->loading());
        QVERIFY(!reader->retryPassword("synthetic-stale",generation));
        QTRY_VERIFY(!prompt->property("visible").toBool());QVERIFY(field->property("text").toString().isEmpty());
        QCOMPARE(view.workspace.activeReader(),reader.data());return;
    } else if(action=="close") {
        window->close();QTRY_VERIFY(!window->isVisible());
        QTRY_VERIFY(field->property("text").toString().isEmpty());return;
    } else if(action=="retry-cancel") {
        field->setProperty("text","lyra-reader-test-password");QVERIFY(QMetaObject::invokeMethod(prompt,"submitPassword"));
        QVERIFY(reader->loading());
    }
    // Closing the in-window screen is the Escape path; there is deliberately one button.
    QVERIFY(QMetaObject::invokeMethod(prompt,"close"));
    QTRY_COMPARE(view.workspace.tabs().size(),1);QCOMPARE(view.workspace.activeReader(),prior);
    QTRY_VERIFY(reader.isNull());QVERIFY(!prompt->property("visible").toBool());
    QVERIFY(field->property("text").toString().isEmpty());
    QTest::qWait(50);QCOMPARE(view.workspace.tabs().size(),1);QCOMPARE(prior->pageCount(),3);
}

void ReaderChecks::securePasswordScreenAttachesAfterLaunchAndKeepsOtherWindowsReadable() {
    ReadingPreferenceGuard preferences;QTemporaryDir scratch;QVERIFY(scratch.isValid());
    const auto path=scratch.filePath("launch-password.pdf");
    QVERIFY(QFile::copy(root+"/tests/fixtures/password-inline-aes256.pdf",path));
    WorkspaceController workspace;workspace.openFile(QUrl::fromLocalFile(path));
    auto *reader=workspace.activeReader();QTRY_VERIFY(reader->passwordRequired() && !reader->loading());
    QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);
    engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",reader);
    engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
    auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
    auto *screen=window->findChild<QObject *>("pdfPasswordScreen");QVERIFY(screen);
    QTRY_VERIFY(screen->property("visible").toBool());QCOMPARE(screen->property("popupType").toInt(),0);
    NativeCorpus::Viewer other;QVERIFY(other.window);
    other.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/multipage.pdf"));
    auto *otherReader=other.workspace.activeReader();QTRY_VERIFY(otherReader->pageCount()==3 && !otherReader->pendingCommands());
    QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(other.window),"navigate",Q_ARG(QVariant,2),Q_ARG(QVariant,0)));
    QTRY_COMPARE(readerSurfaceForTest(other.window)->property("currentPage").toInt(),2);
    QVERIFY(screen->property("visible").toBool());QVERIFY(reader->passwordRequired());
    auto *otherScreen=other.window->findChild<QObject *>("pdfPasswordScreen");QVERIFY(otherScreen);
    QVERIFY(!otherScreen->property("visible").toBool());
    QVERIFY(QMetaObject::invokeMethod(screen,"close"));QTRY_VERIFY(!screen->property("visible").toBool());
    QVERIFY(workspace.activeReader()->fileUrl().isEmpty());QCOMPARE(otherReader->pageCount(),3);
}

void ReaderChecks::nativeHandoffInteractiveSmoke() {
        if(!interactiveHandoff)QSKIP("Opt-in native interactive handoff; use --interactive-handoff and close its isolated fixture window when finished.");
        QVERIFY(QGuiApplication::platformName()=="wayland" || QGuiApplication::platformName()=="xcb");
        QTemporaryDir scratch;QVERIFY(scratch.isValid());
        const auto path=scratch.filePath("handoff-synthetic.pdf");
        QVERIFY(QFile::copy(root+"/tests/fixtures/annotated.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);
        view.workspace.openFile(QUrl::fromLocalFile(path));
        auto *reader=view.workspace.activeReader();
        QTRY_VERIFY_WITH_TIMEOUT(reader->pageCount()==2 && !reader->pendingCommands() && !reader->loading(),15000);
        QTRY_VERIFY(view.window->isVisible());
        const auto api=view.window->rendererInterface()->graphicsApi();
        if(graphicsBackend=="vulkan")QCOMPARE(api,QSGRendererInterface::Vulkan);
        if(graphicsBackend=="opengl")QCOMPARE(api,QSGRendererInterface::OpenGL);
        qInfo()<<"Native handoff fixture ready; actual graphics API:"<<api<<"window:"<<view.window->size()<<"DPR:"<<view.window->devicePixelRatio();
        // Same Main.qml and controller as the app, with scratch settings/cache and no real account.
        // This manual entry does not claim which input or accessibility steps an operator performed.
        bool closed=false;QEventLoop loop;QTimer deadline;deadline.setSingleShot(true);
        connect(view.window,&QWindow::visibleChanged,&loop,[&](bool visible){if(!visible){closed=true;loop.quit();}});
        connect(&deadline,&QTimer::timeout,&loop,&QEventLoop::quit);
        deadline.start(8*60*1000);loop.exec();
        QVERIFY2(closed,"The interactive handoff was not closed within eight minutes; manual acceptance is incomplete.");
    }

void ReaderChecks::prereadingPoliciesConsumeTheExplicitTaskWithoutSendingItOnCompletion_data() {
        QTest::addColumn<QVariant>("policy");QTest::addColumn<QString>("route");QTest::addColumn<bool>("review");
        QTest::newRow("default-ask-skip")<<QVariant{}<<QString("skip")<<true;
        QTest::newRow("ask-skip")<<QVariant("ask")<<QString("skip")<<false;
        QTest::newRow("ask-start")<<QVariant("ask")<<QString("read")<<false;
        QTest::newRow("always-direct")<<QVariant("always")<<QString("read")<<false;
        QTest::newRow("always-review")<<QVariant("always")<<QString("read")<<true;
        QTest::newRow("never")<<QVariant("never")<<QString("direct")<<false;
        QTest::newRow("ask-close")<<QVariant("ask")<<QString("close")<<false;
        QTest::newRow("ask-late-question")<<QVariant("ask")<<QString("question")<<false;
        for(const auto &change:{"policy","language","tab","reopen","credential","replacement","window-close"})
            QTest::newRow(qPrintable(QString("ask-")+change))<<QVariant("ask")<<QString(change)<<false;
        QTest::newRow("ask-summary-needs-no-prior")<<QVariant("ask")<<QString("summary")<<false;
        QTest::newRow("ask-translation-needs-no-prior")<<QVariant("ask")<<QString("translation")<<false;
        QTest::newRow("future-summary-needs-no-prior")<<QVariant("future-policy")<<QString("summary")<<false;
        QTest::newRow("future-object-translation-needs-no-prior")<<QVariant(QVariantMap{{"future",true}})<<QString("translation")<<false;
        QTest::newRow("unknown-is-kept")<<QVariant("future-policy")<<QString("invalid")<<false;
    }

void ReaderChecks::prereadingPoliciesConsumeTheExplicitTaskWithoutSendingItOnCompletion() {
        QFETCH(QVariant,policy);QFETCH(QString,route);QFETCH(bool,review);
        QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign|Required property|Cannot assign).*"));
        ReadingPreferenceGuard preferences;ChatGptPreferenceGuard profiles;QSettings saved;
        const QString key="reader/preferences/aiPrereadingPolicy";
        if(policy.isValid())saved.setValue(key,policy);else saved.remove(key);
        saved.setValue("reader/preferences/aiReviewBeforeSending",review);
        saved.setValue("chatGptPlan/connectionMode","apiKey");saved.remove("chatGptPlan/accounts");saved.sync();
        QVERIFY(ChatGptAccounts::instance()->refreshConnection());
        MockChatServer server;QVERIFY(server.listen());
        if(route=="read")server.responses.append({{MockChatServer::delta({{"content","SYNTHETIC_PREREADING [p.1]"}}),QByteArray("data: [DONE]\n\n")},15,200});
        server.responses.append({{MockChatServer::delta({{"content","SYNTHETIC_QUESTION_ANSWER [p.1]"}}),QByteArray("data: [DONE]\n\n")},15,200});
        QTemporaryDir scratch;const auto path=scratch.filePath("synthetic-prereading.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;
        view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());
        QCOMPARE(view.workspace.aiPrereadingPolicy(),policy.isValid()?policy:QVariant("ask"));
        readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic-prereading"}});
        readerSurfaceForTest(window)->setProperty("reduceMotion",true);
        if(policy.toString()=="always" && review)readerSurfaceForTest(window)->setProperty("appearance","dark");
        QVERIFY(view.workspace.chatGptAccounts()->refreshConnection());
        const bool noPrior=route=="summary" || route=="translation";
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,noPrior?route:QString("chat"))));
        if(route=="translation")readerSurfaceForTest(window)->setProperty("selection",QVariantMap{{"page",0},{"start",0},{"end",20}});
        reader->setAiInput("question","What is the synthetic contribution?");
        auto *panel=window->findChild<QObject *>("aiPanel");auto *choice=window->findChild<QObject *>("documentReadingPopup");
        auto *taskReview=window->findChild<QQuickWindow *>("aiTaskReviewWindow");QVERIFY(panel && choice && taskReview);
        QVERIFY(QMetaObject::invokeMethod(panel,"prepareFromUi"));
        if(route=="invalid") {
            QTRY_VERIFY(readerSurfaceForTest(window)->property("operationStatus").toString().contains("prereading preference"));
            QVERIFY(!choice->property("visible").toBool());QCOMPARE(server.requests.size(),0);QCOMPARE(saved.value(key),policy);return;
        }
        const auto sendReview=[&] {
            QTRY_VERIFY(taskReview->isVisible());QTRY_VERIFY(taskReview->property("canSend").toBool());
            const auto evidence=qEnvironmentVariable("LYRA_READER_PREREADING_EVIDENCE");
            if(!evidence.isEmpty()) {
                QVERIFY(QDir().mkpath(evidence));taskReview->setProperty("bodyExpanded",true);
                QSignalSpy frames(taskReview,&QQuickWindow::frameSwapped);taskReview->update();QTRY_VERIFY(!frames.isEmpty());
                QVERIFY(taskReview->grabWindow().save(evidence+"/"+QString::fromLatin1(QTest::currentDataTag())+QString("-review-%1.png").arg(server.requests.size())));
            }
            QVERIFY(QMetaObject::invokeMethod(taskReview,"send"));
        };
        if(route!="direct" && !noPrior) {
            if(policy.toString()!="always") {
                QTRY_VERIFY(choice->property("opened").toBool());
                QTRY_COMPARE(reader->documentReading().value("phase").toString(),QString("preview"));
                QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(server.requests.size(),0);
                const auto evidence=qEnvironmentVariable("LYRA_READER_PREREADING_EVIDENCE");
                if(route=="skip" && !policy.isValid() && !evidence.isEmpty()) {
                    QVERIFY(QDir().mkpath(evidence));QSignalSpy frames(window,&QQuickWindow::frameSwapped);window->update();QTRY_VERIFY(!frames.isEmpty());
                    QVERIFY(window->grabWindow().save(evidence+"/ask-choice.png"));
                }
            }
            if(route=="close" || route=="question" || route=="policy" || route=="language"
                    || route=="tab" || route=="reopen" || route=="credential" || route=="replacement" || route=="window-close") {
                if(route=="close")QVERIFY(QMetaObject::invokeMethod(choice,"close"));
                else if(route=="question")reader->setAiInput("question","A different late synthetic question");
                else if(route=="policy")QVERIFY(view.workspace.setAiPrereadingPolicy("never"));
                else if(route=="language")QVERIFY(view.workspace.setAiOutputLanguage("French"));
                else if(route=="tab")view.workspace.newTab();
                else if(route=="window-close") {
                    reader->flushAiChatDraft();QTRY_VERIFY(!reader->chatDraftPending());
                    // The first close can wait for a local command. Verify the
                    // completed closure instead of requiring synchronous approval.
                    window->close();QTRY_VERIFY(!window->isVisible());
                }
                else if(route=="reopen") {
                    reader->flushAiChatDraft();QTRY_VERIFY(!reader->chatDraftPending());
                    const auto generation=reader->documentGeneration();reader->openFile(QUrl::fromLocalFile(path));
                    QTRY_VERIFY(reader->documentGeneration()!=generation);
                }
                else if(route=="replacement")reader->prepareDocumentReading({{"action","SummarizeDocument"},{"current_page",0},{"base_url",server.baseUrl()},{"model","synthetic-replacement"},{"document_knowledge",true},
                    {"selection",QVariant{}},{"question",QVariant{}},{"language",QVariant{}},{"history",QVariantList{}},{"region",QVariant{}},
                    {"temperature",QVariant{}},{"max_tokens",QVariant{}},{"reasoning_mode","default"},{"reasoning_encoding","none"},
                    {"document_knowledge_text",QVariant{}},{"document_knowledge_pages",QVariantList{}}});
                else {
                    const auto state=reader->documentReading();
                    readerSurfaceForTest(window)->setProperty("credentialReadId",12345.);readerSurfaceForTest(window)->setProperty("pendingAiReader",QVariant::fromValue(reader));
                    readerSurfaceForTest(window)->setProperty("pendingAiPlan",state.value("plan"));readerSurfaceForTest(window)->setProperty("pendingAiPurpose","document-reading");readerSurfaceForTest(window)->setProperty("pendingAiToken",state.value("token"));
                    QVERIFY(QMetaObject::invokeMethod(choice,"close"));
                    QCOMPARE(readerSurfaceForTest(window)->property("credentialReadId").toDouble(),-1.);
                    emit view.workspace.credentials()->finished(12345,"read","synthetic-unused-secret",{});
                }
                QTRY_VERIFY(!choice->property("visible").toBool());QTRY_VERIFY(!reader->loading() && !reader->pendingCommands());
                QVERIFY(!taskReview->isVisible());QCOMPARE(server.requests.size(),0);
                QCOMPARE(reader->documentReading().value("phase").toString(),QString(route=="replacement"?"preview":"idle"));
                if(route=="replacement")QCOMPARE(reader->documentReading().value("plan").toMap().value("model").toString(),QString("synthetic-replacement"));
                return;
            }
            if(route=="skip") {
                QVERIFY(QMetaObject::invokeMethod(choice,"continueWithout"));
                QTRY_COMPARE(reader->documentReading().value("phase").toString(),QString("skipped"));
            } else {
                if(policy.toString()!="always")QVERIFY(QMetaObject::invokeMethod(choice,"startReading"));
                if(review)sendReview();
                QTRY_COMPARE(server.requests.size(),1);
                QTRY_VERIFY(reader->documentReading().value("ready").toBool());QTRY_COMPARE(reader->pendingCommands(),0);
                QVERIFY(!reader->aiState().value("running").toBool());
                QTest::qWait(80);QCOMPARE(server.requests.size(),1);
                QVERIFY(QMetaObject::invokeMethod(panel,"prepareFromUi"));
            }
        }
        if(review)sendReview();
        QTRY_COMPARE(server.requests.size(),route=="read"?2:1);
        QTRY_VERIFY(!reader->aiState().value("running").toBool());QTRY_COMPARE(reader->pendingCommands(),0);
        const auto plan=reader->aiState().value("responsePlan").toMap();
        const auto wire=server.requests.last().mid(server.requests.last().indexOf("\r\n\r\n")+4);
        QCOMPARE(wire,plan.value("parts").toList().first().toMap().value("wire_body").toString().toUtf8());
        if(!noPrior)QVERIFY(wire.contains("What is the synthetic contribution?"));
        // The shared chat builder uses a complete original for this small PDF
        // once understanding exists, and deliberately omits a duplicate digest.
        if(route=="read") {
            QVERIFY(wire.contains("using the original sources above."));
            QVERIFY(!wire.contains("SYNTHETIC_PREREADING"));
        } else if(!noPrior)QVERIFY(wire.contains("using the retrieved passages below."));
        QVERIFY(!choice->property("visible").toBool());QVERIFY(!taskReview->isVisible());
    }

void ReaderChecks::failedPrereadingNeedsAnotherExplicitChoiceAndNeverReplaysTheQuestion_data() {
        QTest::addColumn<bool>("retry");QTest::newRow("skip-failed")<<false;QTest::newRow("retry-failed")<<true;
    }

void ReaderChecks::failedPrereadingNeedsAnotherExplicitChoiceAndNeverReplaysTheQuestion() {
        QFETCH(bool,retry);ReadingPreferenceGuard preferences;ChatGptPreferenceGuard profiles;QSettings stored;
        stored.setValue("reader/preferences/aiPrereadingPolicy","always");stored.setValue("reader/preferences/aiReviewBeforeSending",false);
        stored.setValue("chatGptPlan/connectionMode","apiKey");stored.remove("chatGptPlan/accounts");stored.sync();QVERIFY(ChatGptAccounts::instance()->refreshConnection());
        MockChatServer server;QVERIFY(server.listen());server.responses.append({{QByteArray("{\"error\":{\"message\":\"synthetic prerequisite failure\"}}")},0,400});
        if(retry)server.responses.append({{MockChatServer::delta({{"content","SYNTHETIC_RETRIED_UNDERSTANDING [p.1]"}}),QByteArray("data: [DONE]\n\n")},15,200});
        server.responses.append({{MockChatServer::delta({{"content","SYNTHETIC_EXPLICIT_ANSWER [p.1]"}}),QByteArray("data: [DONE]\n\n")},15,200});
        QTemporaryDir scratch;const auto path=scratch.filePath("synthetic-prereading-failure.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_VERIFY(reader->pageCount()==1 && !reader->pendingCommands());readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic-failure"}});
        QVERIFY(view.workspace.chatGptAccounts()->refreshConnection());QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,"chat")));
        reader->setAiInput("question","An explicitly retained synthetic question");auto *panel=window->findChild<QObject *>("aiPanel");QVERIFY(panel);
        QVERIFY(QMetaObject::invokeMethod(panel,"prepareFromUi"));QTRY_COMPARE(reader->documentReading().value("phase").toString(),QString("failed"));
        QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(server.requests.size(),1);QTest::qWait(60);QCOMPARE(server.requests.size(),1);
        QVERIFY(reader->error().isEmpty());QCOMPARE(reader->aiState().value("input").toMap().value("question").toString(),QString("An explicitly retained synthetic question"));
        QVERIFY(QMetaObject::invokeMethod(panel,"prepareFromUi"));auto *choice=window->findChild<QObject *>("documentReadingPopup");QVERIFY(choice);
        QTRY_VERIFY(choice->property("opened").toBool());QCOMPARE(server.requests.size(),1);
        if(retry) {
            auto *retryButton=window->findChild<QQuickItem *>("previewDocumentReading");QVERIFY(retryButton);
            // The real Retry control stays disabled while deferred local work is
            // pending. Do not bypass its admission by invoking prepare directly.
            QTRY_VERIFY2(retryButton->isVisible() && retryButton->isEnabled(),qPrintable(QString("Retry admission: %1; pending=%2; %3")
                .arg(reader->documentReading().value("phase").toString()).arg(reader->pendingCommands()).arg(readerSurfaceForTest(window)->property("operationStatus").toString())));
            QVERIFY(QMetaObject::invokeMethod(retryButton,"clicked"));
            QTRY_VERIFY2(reader->documentReading().value("ready").toBool(),qPrintable(QString("Retry result: %1; pending=%2; %3; %4")
                .arg(reader->documentReading().value("phase").toString()).arg(reader->pendingCommands())
                .arg(reader->documentReading().value("message").toString()).arg(readerSurfaceForTest(window)->property("operationStatus").toString())));
            QTRY_COMPARE(reader->pendingCommands(),0);
            QTest::qWait(60);QCOMPARE(server.requests.size(),2);QVERIFY(QMetaObject::invokeMethod(panel,"prepareFromUi"));
        } else QVERIFY(QMetaObject::invokeMethod(choice,"continueWithout"));
        QTRY_COMPARE(server.requests.size(),retry?3:2);QTRY_VERIFY(!reader->aiState().value("running").toBool() && !reader->pendingCommands());
        const auto wire=server.requests.last().mid(server.requests.last().indexOf("\r\n\r\n")+4);
        QVERIFY(wire.contains("An explicitly retained synthetic question"));QVERIFY(!wire.contains("synthetic prerequisite failure"));
        const auto plan=reader->aiState().value("responsePlan").toMap();QCOMPARE(wire,plan.value("parts").toList().first().toMap().value("wire_body").toString().toUtf8());
        QVERIFY(!choice->property("visible").toBool());
    }

void ReaderChecks::captureChatGptUrl(const QUrl &url) {
        capturedChatGptUrl = url;
    }

void ReaderChecks::chatGptSignInIsExplicitAndCancellationSavesNoAccount() {
        ChatGptPreferenceGuard profileGuard;QSettings saved;
        for(const auto &key:ChatGptPreferenceGuard::keys())saved.remove(key);
        saved.sync();QVERIFY(ChatGptAccounts::instance()->refreshConnection());
        NativeCorpus::Viewer view;
        QVERIFY(view.window);
        auto *accounts = view.workspace.chatGptAccounts();
        QVERIFY(accounts);
        QVERIFY(!accounts->useForChat());
        accounts->setUseForSelection(true);
        QVERIFY(!accounts->useForSelection());
        accounts->setUseForLayeredSummaries(true);
        QVERIFY(!accounts->useForLayeredSummaries());
        QVERIFY(accounts->accounts().isEmpty());
        accounts->reloadModels();
        QVERIFY(!accounts->busy());
        QVERIFY(accounts->status().isEmpty());
        capturedChatGptUrl.clear();
        QDesktopServices::setUrlHandler("https", this, "captureChatGptUrl");
        const auto cleanup = qScopeGuard([&] {
            accounts->cancelSignIn();
            QDesktopServices::unsetUrlHandler("https");
            capturedChatGptUrl.clear();
        });

        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window), "showSettings"));
        auto *settings = view.window->findChild<QQuickWindow *>("settingsWindow");
        QVERIFY(settings);
        QTRY_VERIFY(settings->isVisible());
        QVERIFY(capturedChatGptUrl.isEmpty());
        auto *reload=settings->findChild<QQuickItem *>("reloadChatGptModels");
        QVERIFY(reload && !reload->isVisible());
        auto *choice=visualItem(settings->contentItem(),"settingsAiConnectionModeSegment1");
        QVERIFY(choice);QVERIFY(!accounts->signingIn());
        QVERIFY(QMetaObject::invokeMethod(choice,"clicked"));
        QCOMPARE(accounts->connectionMode(),QString("chatGPT"));
        QVERIFY(!accounts->signingIn());QVERIFY(capturedChatGptUrl.isEmpty());
        auto *button = settings->findChild<QObject *>("continueWithChatGpt");
        QVERIFY(button && button->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(button, "clicked"));
        QTRY_VERIFY(accounts->signingIn());
        QTRY_VERIFY(capturedChatGptUrl.isValid());
        const auto pendingSignIn=capturedChatGptUrl;
        accounts->reloadModels();
        QVERIFY(accounts->signingIn());
        QCOMPARE(capturedChatGptUrl,pendingSignIn);
        QCOMPARE(capturedChatGptUrl.scheme(), QString("https"));
        QCOMPARE(capturedChatGptUrl.host(), QString("auth.openai.com"));
        QCOMPARE(capturedChatGptUrl.path(), QString("/api/accounts/authorize"));
        const QUrlQuery query(capturedChatGptUrl);
        const QUrl callback(query.queryItemValue("redirect_uri", QUrl::FullyDecoded));
        QCOMPARE(callback.scheme(), QString("http"));
        QCOMPARE(callback.host(), QString("127.0.0.1"));
        QVERIFY(callback.port() > 0);
        QCOMPARE(callback.path(), QString("/auth/callback"));
        QCOMPARE(query.queryItemValue("code_challenge_method"), QString("S256"));
        for (const auto &field : {"code_challenge", "state", "nonce"})
            QVERIFY(!query.queryItemValue(QString::fromLatin1(field)).isEmpty());

        accounts->cancelSignIn();
        QVERIFY(!accounts->busy());
        QVERIFY(accounts->useForChat());
        QVERIFY(!accounts->connected());
        QVERIFY(accounts->accounts().isEmpty());
        QVERIFY(settings->close());
    }

void ReaderChecks::chatGptPreferencesKeepChangesFromASecondProcess() {
        const auto role = qEnvironmentVariable("LYRA_READER_CHECK_CHATGPT_PREFS");
        const auto run = [&](const QString &childRole, const QString &configDirectory) {
            auto environment = QProcessEnvironment::systemEnvironment();
            environment.insert("LYRA_READER_CHECK_CHATGPT_PREFS", childRole);
            environment.insert("LYRA_READER_CHECK_SETTINGS_ROOT", configDirectory);
            environment.insert("XDG_CONFIG_HOME", configDirectory);
            QProcess child;
            child.setProcessEnvironment(environment);
            child.setProcessChannelMode(QProcess::MergedChannels);
            child.start(QCoreApplication::applicationFilePath(),
                        {root, "chatGptPreferencesKeepChangesFromASecondProcess"});
            QVERIFY(child.waitForFinished(20000));
            QCOMPARE(child.exitStatus(), QProcess::NormalExit);
            const auto output = child.readAll();
            QVERIFY2(child.exitCode() == 0, output.constData());
        };
        if (role.isEmpty()) {
            QTemporaryDir config;
            QVERIFY(config.isValid());
            run("reader", config.path());
            return;
        }
        const auto connection = [](const QString &key) {
            const QVariantList models{QVariantMap{{"id", "first"}, {"name", "First synthetic model"}},
                                      QVariantMap{{"id", "second"}, {"name", "Second synthetic model"}}};
            return QVariantMap{{"id", key}, {"model", "first"}, {"connected", true},
                               {"models", models}, {"new_metadata", "keep this field"}};
        };
        const auto a = connection("synthetic-one");
        auto b = connection("synthetic-two");
        b.insert("new_metadata", "written by the other process");
        QSettings settings;
        const QString roster = "chatGptPlan/accounts";
        const QString selected = "chatGptPlan/selected";
        const QString selection = "chatGptPlan/useForSelection";
        const QString useForChat = "chatGptPlan/useForChat";
        if (role == "writer") {
            settings.setValue(roster, QVariantList{a, b});
            settings.setValue(selected, "synthetic-two");
            settings.setValue(selection, false);
            settings.sync();
            QCOMPARE(settings.status(), QSettings::NoError);
            return;
        }
        QCOMPARE(role, QString("reader"));
        settings.setValue(roster, QVariantList{a});
        settings.setValue(selected, "synthetic-one");
        settings.setValue(selection, true);
        settings.sync();
        QCOMPARE(settings.status(), QSettings::NoError);
        auto *accounts = ChatGptAccounts::instance();
        QCOMPARE(accounts->accountId(), QString("synthetic-one"));
        QVERIFY(accounts->useForSelection());
        QVERIFY(!accounts->useForChat());
        QSignalSpy profileChanged(accounts, &ChatGptAccounts::profileChanged);

        run("writer", qEnvironmentVariable("LYRA_READER_CHECK_SETTINGS_ROOT"));
        accounts->setUseForChat(true);
        QVERIFY(accounts->useForChat());
        QVERIFY(!accounts->useForSelection());
        QCOMPARE(accounts->accountId(), QString("synthetic-two"));
        QVERIFY(profileChanged.count() > 0);
        settings.sync();
        QCOMPARE(settings.value(roster).toList(), QVariantList({a, b}));
        QCOMPARE(settings.value(selected).toString(), QString("synthetic-two"));
        QVERIFY(!settings.value(selection).toBool());
        QVERIFY(settings.value(useForChat).toBool());

        accounts->selectModel("second");
        QCOMPARE(accounts->model(), QString("second"));
        settings.sync();
        b.insert("model", "second");
        QCOMPARE(settings.value(roster).toList(), QVariantList({a, b}));
        QCOMPARE(settings.value(selected).toString(), QString("synthetic-two"));
        QVERIFY(!settings.value(selection).toBool());
        QVERIFY(settings.value(useForChat).toBool());
    }

void ReaderChecks::connectionModesKeepLegacyGrantsUntilAnExplicitChoice() {
        ChatGptPreferenceGuard restore;QSettings settings;
        for(const auto &key:ChatGptPreferenceGuard::keys())settings.remove(key);
        settings.sync();auto *accounts=ChatGptAccounts::instance();QVERIFY(accounts->refreshConnection());
        QCOMPARE(accounts->connectionMode(),QString("apiKey"));QVERIFY(accounts->connectionReady());
        QVERIFY(!accounts->useForChat() && !accounts->useForSelection());QVERIFY(!settings.contains("chatGptPlan/connectionMode"));
        const QVariantList roster{QVariantMap{{"id","synthetic-mode-account"},{"connected",true},{"model","synthetic-mode-model"},
            {"future_metadata",QVariantMap{{"opaque","retained"}}}}};
        settings.setValue("chatGptPlan/accounts",roster);settings.setValue("chatGptPlan/selected","synthetic-mode-account");
        settings.setValue("chatGptPlan/useForSelection",true);settings.setValue("chatGptPlan/useForChat",false);settings.sync();
        QSignalSpy modes(accounts,&ChatGptAccounts::connectionModeChanged);QVERIFY(accounts->refreshConnection());
        QCOMPARE(accounts->connectionMode(),QString("legacy"));QVERIFY(accounts->connectionReady());QVERIFY(accounts->useForSelection());
        QVERIFY(!accounts->useForChat() && !accounts->useForLayeredSummaries() && !accounts->useForWholeDocument());
        QVERIFY(!accounts->connectionModeNote().isEmpty());settings.sync();QVERIFY(!settings.contains("chatGptPlan/connectionMode"));
        QVERIFY(accounts->selectConnectionMode("chatGPT"));QCOMPARE(accounts->connectionMode(),QString("chatGPT"));
        QVERIFY(accounts->useForChat() && accounts->useForSelection() && accounts->useForLayeredSummaries() && accounts->useForWholeDocument());
        settings.sync();QCOMPARE(settings.value("chatGptPlan/accounts").toList(),roster);
        QVERIFY(settings.value("chatGptPlan/useForSelection").toBool());QVERIFY(!settings.value("chatGptPlan/useForChat").toBool());
        QVERIFY(!settings.contains("chatGptPlan/useForWholeDocument"));
        QVERIFY(accounts->selectConnectionMode("apiKey"));QVERIFY(!accounts->useForChat() && !accounts->useForSelection());
        const QVariantMap unknown{{"future_mode",true}};settings.setValue("chatGptPlan/connectionMode",unknown);settings.sync();
        QVERIFY(accounts->refreshConnection());QCOMPARE(accounts->connectionMode(),QString("invalid"));QVERIFY(!accounts->connectionReady());
        QVERIFY(!accounts->useForSelection());QVERIFY(!accounts->selectConnectionMode("legacy"));
        settings.sync();QCOMPARE(settings.value("chatGptPlan/connectionMode").toMap(),unknown);
        QVERIFY(accounts->selectConnectionMode("apiKey"));QVERIFY(accounts->connectionReady());
        settings.sync();QCOMPARE(settings.value("chatGptPlan/accounts").toList(),roster);QVERIFY(settings.value("chatGptPlan/useForSelection").toBool());
        QVERIFY(modes.count()>=5);
    }

void ReaderChecks::connectionModeWritesKeepFreshMetadataFromAnotherProcess() {
        const auto role=qEnvironmentVariable("LYRA_READER_MODE_CHECK_ROLE");
        const auto run=[&](const QString &next,const QString &folder) {
            auto env=QProcessEnvironment::systemEnvironment();env.insert("LYRA_READER_MODE_CHECK_ROLE",next);env.insert("LYRA_READER_CHECK_SETTINGS_ROOT",folder);
            QProcess child;child.setProcessEnvironment(env);child.setProcessChannelMode(QProcess::MergedChannels);
            child.start(QCoreApplication::applicationFilePath(),{root,"connectionModeWritesKeepFreshMetadataFromAnotherProcess"});
            QVERIFY(child.waitForFinished(20000));QCOMPARE(child.exitStatus(),QProcess::NormalExit);const auto output=child.readAll();QVERIFY2(child.exitCode()==0,output.constData());
        };
        if(role.isEmpty()){QTemporaryDir config;QVERIFY(config.isValid());run("reader",config.path());return;}
        QSettings settings;
        const auto profile=[](const QString &id,const QString &opaque){return QVariantMap{{"id",id},{"connected",true},{"model","synthetic-model"},{"future_metadata",opaque}};};
        const QVariantList first{profile("synthetic-one","first")};
        const QVariantList latest{profile("synthetic-one","written elsewhere"),profile("synthetic-two","keep newest")};
        if(role=="writer") {
            settings.setValue("chatGptPlan/accounts",latest);settings.setValue("chatGptPlan/selected","synthetic-two");
            settings.setValue("chatGptPlan/useForSelection",false);settings.sync();QCOMPARE(settings.status(),QSettings::NoError);return;
        }
        QCOMPARE(role,QString("reader"));settings.setValue("chatGptPlan/accounts",first);settings.setValue("chatGptPlan/selected","synthetic-one");
        settings.setValue("chatGptPlan/useForSelection",true);settings.sync();auto *accounts=ChatGptAccounts::instance();QVERIFY(accounts->refreshConnection());
        QCOMPARE(accounts->connectionMode(),QString("legacy"));QVERIFY(accounts->useForSelection());
        run("writer",qEnvironmentVariable("LYRA_READER_CHECK_SETTINGS_ROOT"));
        QVERIFY(accounts->selectConnectionMode("apiKey"));QCOMPARE(accounts->accountId(),QString("synthetic-two"));
        settings.sync();QCOMPARE(settings.value("chatGptPlan/accounts").toList(),latest);QVERIFY(!settings.value("chatGptPlan/useForSelection").toBool());
        QCOMPARE(settings.value("chatGptPlan/connectionMode").toString(),QString("apiKey"));QCOMPARE(settings.status(),QSettings::NoError);
    }

void ReaderChecks::settingsConnectionChoiceKeepsHiddenProviderDraftsAndCredentialsLocal_data() {
        QTest::addColumn<bool>("dark");QTest::newRow("light")<<false;QTest::newRow("narrow-dark")<<true;
    }

void ReaderChecks::settingsConnectionChoiceKeepsHiddenProviderDraftsAndCredentialsLocal() {
        QFETCH(bool,dark);QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign|Required property).*"));
        ReadingPreferenceGuard preferences;ChatGptPreferenceGuard profileGuard;QSettings saved;
        saved.remove("chatGptPlan/connectionMode");
        const QVariantList roster{QVariantMap{{"id","synthetic-settings-account"},{"label","Synthetic connection"},{"email","reader@example.invalid"},
            {"connected",true},{"model","synthetic-saved-model"},{"models",QVariantList{QVariantMap{{"id","synthetic-saved-model"},{"name","Synthetic saved model"}}}},
            {"future_metadata","keep"}}};
        saved.setValue("chatGptPlan/accounts",roster);saved.setValue("chatGptPlan/selected","synthetic-settings-account");
        saved.setValue("chatGptPlan/useForSelection",true);saved.setValue("chatGptPlan/useForChat",false);saved.sync();
        auto *accounts=ChatGptAccounts::instance();QVERIFY(accounts->refreshConnection());QCOMPARE(accounts->connectionMode(),QString("legacy"));
        auto *vault=new FakeCredentialStore;WorkspaceController workspace(nullptr,vault);QQmlApplicationEngine engine;
        const QVariantMap initial{{"baseUrl","http://127.0.0.1:1/v1"},{"model","synthetic-api-model"},{"future_provider_field","keep"}};
        workspace.setPreference("ai",initial);workspace.setPreference("auxiliarySettingsGeometry",QVariantMap{{"width",dark?360:560},{"height",dark?580:650}});
        engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());
        engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
        const auto close=qScopeGuard([&]{window->close();});readerSurfaceForTest(window)->setProperty("appearance",dark?"dark":"light");readerSurfaceForTest(window)->setProperty("reduceMotion",dark);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showSettings"));auto *settings=window->findChild<QQuickWindow *>("settingsWindow");QVERIFY(settings);QVERIFY(QMetaObject::invokeMethod(settings,"selectPage",Q_ARG(QVariant,"ai")));QTRY_VERIFY(settings->isVisible());
        auto *picker=visualItem(settings->contentItem(),"settingsAiConnectionMode");QVERIFY(picker);QCOMPARE(picker->property("currentIndex").toInt(),-1);
        auto *indicator=visualItem(picker,"settingsAiConnectionModeIndicator");QVERIFY(indicator && !indicator->isVisible());
        auto *provider=visualItem(settings->contentItem(),"settingsApiProvider"),*cloud=visualItem(settings->contentItem(),"settingsChatGptProvider");QVERIFY(provider && cloud);QVERIFY(provider->isVisible() && cloud->isVisible());
        auto *notice=visualItem(settings->contentItem(),"settingsAiConnectionNotice");QVERIFY(notice && notice->isVisible());
        auto *base=visualItem(settings->contentItem(),"settingsBaseUrl"),*model=visualItem(settings->contentItem(),"settingsAiModel"),*secret=visualItem(settings->contentItem(),"settingsApiKey");QVERIFY(base && model && secret);
        base->setProperty("text","http://127.0.0.1:1/unsaved");model->setProperty("text","unsaved-provider-draft");secret->setProperty("text","SYNTHETIC_UNSUBMITTED_KEY");
        auto *chat=visualItem(picker,"settingsAiConnectionModeSegment1");QVERIFY(chat);settings->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),settings);chat->forceActiveFocus();QTest::keyClick(settings,Qt::Key_Space);
        QTRY_COMPARE(accounts->connectionMode(),QString("chatGPT"));QTRY_VERIFY(!provider->isVisible() && cloud->isVisible());QVERIFY(secret->property("text").toString().isEmpty());
        QTRY_VERIFY(indicator->isVisible());QTRY_VERIFY(qAbs(indicator->x()-(3+picker->property("cellWidth").toDouble()+4))<.5);
        QCOMPARE(vault->requests.size(),0);QVERIFY(QMetaObject::invokeMethod(settings,"save"));QTRY_VERIFY(!settings->isVisible());
        const auto value=readerSurfaceForTest(window)->property("aiSettings");const auto current=value.metaType()==QMetaType::fromType<QJSValue>()?value.value<QJSValue>().toVariant().toMap():value.toMap();
        QCOMPARE(current,initial);QCOMPARE(workspace.preference("ai",{}).toMap(),initial);QCOMPARE(vault->requests.size(),0);
        saved.sync();QCOMPARE(saved.value("chatGptPlan/accounts").toList(),roster);QVERIFY(saved.value("chatGptPlan/useForSelection").toBool());QVERIFY(!saved.value("chatGptPlan/useForChat").toBool());
        QSignalSpy reopenedFrames(settings,&QQuickWindow::frameSwapped);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showSettings"));QTRY_VERIFY(settings->isVisible());
        // A remapped Wayland window can be visible before its new swapchain exists.
        // Capture only after an exposed frame, rather than forcing grabWindow into
        // the surface teardown/recreation boundary.
        QTRY_VERIFY(settings->isExposed());QTRY_VERIFY(!reopenedFrames.isEmpty());
        auto *scroll=visualItem(settings->contentItem(),"settingsScroll");QVERIFY(scroll);auto *flick=scroll->property("contentItem").value<QQuickItem *>();QVERIFY(flick);
        flick->setProperty("contentY",std::max(0.,picker->mapToItem(flick,QPointF(0,0)).y()-20));
        const auto evidence=qEnvironmentVariable("LYRA_READER_AI_REFERENCE_EVIDENCE");if(!evidence.isEmpty())QVERIFY(settings->grabWindow().save(evidence+(dark?"-connection-chat-dark.png":"-connection-chat-light.png")));
        auto *api=visualItem(picker,"settingsAiConnectionModeSegment0");QVERIFY(api);settings->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),settings);api->forceActiveFocus();QTest::keyClick(settings,Qt::Key_Space);
        QCOMPARE(accounts->connectionMode(),QString("apiKey"));QTRY_VERIFY(provider->isVisible() && !cloud->isVisible());
        if(dark)QCOMPARE(indicator->x(),3.);
        else QTRY_VERIFY_WITH_TIMEOUT(indicator->x()>3.5 && indicator->x()<3+picker->property("cellWidth").toDouble()+3.5,150);
        QTRY_VERIFY(qAbs(indicator->x()-3)<.5);
        QVERIFY(!accounts->useForSelection());saved.sync();QVERIFY(saved.value("chatGptPlan/useForSelection").toBool());
        if(!evidence.isEmpty())QVERIFY(settings->grabWindow().save(evidence+(dark?"-connection-api-dark.png":"-connection-api-light.png")));
        QVERIFY(settings->close());QCOMPARE(accounts->connectionMode(),QString("apiKey"));QCOMPARE(vault->requests.size(),0);
    }

void ReaderChecks::unifiedConnectionRoutesEveryPreviewWithoutSendingOrFallingBack() {
        ReadingPreferenceGuard preferences;ChatGptPreferenceGuard profileGuard;QSettings saved;
        for(const auto &key:ChatGptPreferenceGuard::keys())saved.remove(key);
        saved.setValue("chatGptPlan/accounts",QVariantList{QVariantMap{{"id","synthetic-unified"},{"connected",true},{"model","synthetic-plan-model"}}});
        saved.setValue("chatGptPlan/selected","synthetic-unified");saved.setValue("chatGptPlan/connectionMode","chatGPT");saved.sync();
        auto *accounts=ChatGptAccounts::instance();QVERIFY(accounts->refreshConnection());
        MockChatServer server;QVERIFY(server.listen());QTemporaryDir scratch;QVERIFY(scratch.isValid());
        const auto path=scratch.filePath("synthetic-unified-preview.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;
        view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());
        readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic-api-model"},{"imageInput",true},{"temperature",std::numeric_limits<double>::quiet_NaN()},{"maxTokens",QVariantMap{{"future",true}}},{"reasoningMode","high"},{"reasoningEncoding","thinking"}});
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showAiPanel",Q_ARG(QVariant,true)));auto *panel=window->findChild<QObject *>("aiPanel");QVERIFY(panel);
        readerSurfaceForTest(window)->setProperty("selection",QVariantMap{{"page",0},{"start",0},{"end",17}});
        struct Case {QString view;int action;QString scope;bool inplace=false;};
        for(const auto &entry:QList<Case>{{"summary",1,{}},{"summary",5,{}},{"summary",2,{}},{"summary",0,{}},{"chat",4,{}},{"translation",3,"selection"},{"translation",3,"document"},{"translation",3,"selection",true}}) {
            reader->setAiInput("view",entry.view);reader->setAiInput("action",entry.action);
            reader->setAiInput("question","What does LyraReader fixture say?");
            if(!entry.scope.isEmpty()){reader->setAiInput("translationScope",entry.scope);reader->setAiInput("inplace",entry.inplace);}
            QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
            const auto state=reader->aiState(),plan=state.value("plan").toMap();QVERIFY2(!plan.isEmpty(),qPrintable(state.value("status").toString()));
            QCOMPARE(plan.value("chatgpt_account").toString(),QString("synthetic-unified"));QCOMPARE(plan.value("model").toString(),QString("synthetic-plan-model"));
            if(entry.inplace)QCOMPARE(plan.value("kind").toString(),QString("inplace_translation"));
            QCOMPARE(plan.value("endpoint").toString(),QString("https://api.openai.com/v1/responses"));
            const auto parts=plan.value("parts").toList();QVERIFY(!parts.isEmpty());
            for(const auto &part:parts){const auto body=QJsonDocument::fromJson(part.toMap().value("wire_body").toString().toUtf8()).object();QVERIFY(body.value("stream").toBool());QVERIFY(!body.value("store").toBool());QVERIFY(!body.contains("temperature"));QVERIFY(!body.contains("max_tokens"));QVERIFY(!body.contains("max_output_tokens"));}
            reader->invalidateAiPlan();QCOMPARE(server.requests.size(),0);
        }
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openDocumentReading"));auto *reading=window->findChild<QObject *>("documentReadingPopup");QVERIFY(reading);
        QVERIFY(QMetaObject::invokeMethod(reading,"prepare"));QTRY_COMPARE(reader->documentReading().value("phase").toString(),QString("preview"));
        QCOMPARE(reader->documentReading().value("plan").toMap().value("chatgpt_account").toString(),QString("synthetic-unified"));reader->stopDocumentReading();QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(QMetaObject::invokeMethod(reading,"close"));
        QVERIFY(reader->captureAiRegion(0,{{"x",60},{"y",55},{"width",420},{"height",180}},1));QTRY_VERIFY(!reader->aiRegion().value("image_png").toString().isEmpty());QTRY_VERIFY(!reader->hasUnsavedReadingNotes() && !reader->pendingCommands());
        auto *card=window->findChild<QObject *>("aiRegionCard");QVERIFY(card);QVERIFY(QMetaObject::invokeMethod(card,"open"));
        reader->setAiRegionQuestion("Explain this synthetic region");QTRY_VERIFY(!reader->hasUnsavedReadingNotes() && !reader->pendingCommands());
        QVERIFY(QMetaObject::invokeMethod(card,"prepare"));QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(reader->aiState().value("plan").toMap().value("chatgpt_account").toString(),QString("synthetic-unified"));
        const auto official=reader->aiState().value("plan").toMap();saved.setValue("chatGptPlan/connectionMode","apiKey");saved.sync();
        QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QVERIFY(readerSurfaceForTest(window)->property("operationStatus").toString().contains("settings changed"));QCOMPARE(accounts->connectionMode(),QString("apiKey"));
        QVERIFY(!reader->aiState().contains("plan"));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"sendAi",Q_ARG(QVariant,QVariant::fromValue(reader)),Q_ARG(QVariant,official),Q_ARG(QVariant,QString()),Q_ARG(QVariant,QString())));
        QCOMPARE(readerSurfaceForTest(window)->property("credentialReadId").toDouble(),-1.);QVERIFY(!reader->aiState().value("running").toBool());
        readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic-api-model"},{"imageInput",true},{"temperature",.8},{"maxTokens",1024},{"reasoningMode","default"},{"reasoningEncoding","none"}});
        QVERIFY(QMetaObject::invokeMethod(card,"prepare"));QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(reader->aiState().value("plan").toMap().value("model").toString(),QString("synthetic-api-model"));
        // Choosing a disconnected plan must not silently fall back to the local API.
        saved.setValue("chatGptPlan/accounts",QVariantList{});saved.sync();QVERIFY(accounts->selectConnectionMode("chatGPT"));
        reader->setAiInput("view","chat");QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(!reader->aiState().contains("plan"));
        QVERIFY(readerSurfaceForTest(window)->property("operationStatus").toString().contains("Sign in"));QCOMPARE(server.requests.size(),0);
        saved.setValue("chatGptPlan/connectionMode",QVariantMap{{"unknown",true}});saved.sync();QVERIFY(accounts->refreshConnection());
        QVERIFY(!panel->property("chatConfigured").toBool());QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QVERIFY(!reader->aiState().contains("plan"));QCOMPARE(server.requests.size(),0);
    }

void ReaderChecks::unifiedConnectionKeepsNotePreviewsReviewedAndLocalEditingAvailable() {
        ReadingPreferenceGuard preferences;ChatGptPreferenceGuard profileGuard;QSettings saved;
        for(const auto &key:ChatGptPreferenceGuard::keys())saved.remove(key);saved.sync();auto *accounts=ChatGptAccounts::instance();QVERIFY(accounts->refreshConnection());
        MockChatServer server;QVERIFY(server.listen());server.responses.append({{MockChatServer::delta({{"content","Synthetic completed discussion [p.1]"}}),QByteArray("data: [DONE]\n\n")},5,200});
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("synthetic-unified-notes.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());
        const QVariantMap settings{{"baseUrl",server.baseUrl()},{"model","synthetic-note-model"}};readerSurfaceForTest(window)->setProperty("aiSettings",settings);
        QVERIFY(reader->captureAiRegion(0,{{"x",60},{"y",55},{"width",420},{"height",180}},1));QTRY_VERIFY(!reader->aiRegion().value("image_png").toString().isEmpty());
        const auto region=reader->aiRegion().value("history_id").toString();QVERIFY(reader->saveAiRegionNote());QTRY_COMPARE(reader->pendingCommands(),0);
        QVERIFY(reader->setRegionNoteDraft(region,"Original manually saved ideas"));QVERIFY(reader->saveRegionNoteDraft());QTRY_COMPARE(reader->pendingCommands(),0);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openRegionNotes"));auto *regionNotes=window->findChild<QObject *>("regionNotes");QVERIFY(regionNotes);QVERIFY(QMetaObject::invokeMethod(regionNotes,"load",Q_ARG(QVariant,region)));
        auto *keep=regionNotes->findChild<QObject *>("keepRegionKnowledgeNote");QVERIFY(keep);QTRY_VERIFY(keep->property("enabled").toBool());QVERIFY(QMetaObject::invokeMethod(keep,"clicked"));
        auto *notes=window->findChild<QObject *>("aiReadingNotes");QVERIFY(notes);QTRY_COMPARE(notes->property("note").toMap().value("content").toString(),QString("Original manually saved ideas"));const auto noteId=notes->property("note").toMap().value("id").toString();QVERIFY(QMetaObject::invokeMethod(notes,"close"));
        reader->setAiRegionQuestion("Explain the synthetic fixture");QTRY_VERIFY(!reader->hasUnsavedReadingNotes() && !reader->pendingCommands());reader->prepareAiRegion(settings);QTRY_COMPARE(reader->pendingCommands(),0);
        QVERIFY(reader->startAi("local",reader->aiState().value("plan").toMap()));QTRY_VERIFY(!reader->aiState().value("running").toBool());reader->flushAiRegionNote(false);QTRY_VERIFY(!reader->regionPersistencePending() && !reader->pendingCommands());QCOMPARE(server.requests.size(),1);
        saved.setValue("chatGptPlan/accounts",QVariantList{QVariantMap{{"id","synthetic-note-plan"},{"connected",true},{"model","synthetic-note-plan-model"}}});saved.setValue("chatGptPlan/selected","synthetic-note-plan");saved.sync();QVERIFY(accounts->selectConnectionMode("chatGPT"));
        auto *card=window->findChild<QObject *>("aiRegionCard");QVERIFY(card);QVERIFY(QMetaObject::invokeMethod(card,"open"));QVERIFY(QMetaObject::invokeMethod(card,"prepareKnowledge"));QTRY_COMPARE(reader->pendingCommands(),0);
        auto plan=reader->aiState().value("plan").toMap();QCOMPARE(plan.value("kind").toString(),QString("region_knowledge_note"));QCOMPARE(plan.value("chatgpt_account").toString(),QString("synthetic-note-plan"));QCOMPARE(plan.value("endpoint").toString(),QString("https://api.openai.com/v1/responses"));
        // The account lock stops before any vault access, proving new note kinds
        // reached admission without sending synthetic discussion to a provider.
        const auto folder=QDir(QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation)).filePath("chatgpt-accounts");QVERIFY(QDir().mkpath(folder));const auto hash=QString::fromLatin1(QCryptographicHash::hash(QByteArray("synthetic-note-plan"),QCryptographicHash::Sha256).toHex());QLockFile lock(QDir(folder).filePath("chatgpt-"+hash+".lock"));lock.setStaleLockTime(0);QVERIFY(lock.tryLock(0));
        QVERIFY(!accounts->send(reader,plan,{}));QVERIFY(accounts->status().contains("being updated"));QVERIFY(!accounts->busy());
        readerSurfaceForTest(window)->setProperty("selection",QVariantMap{{"page",0},{"start",0},{"end",17}});auto *panel=window->findChild<QObject *>("aiPanel");QVERIFY(panel);QVERIFY(QMetaObject::invokeMethod(panel,"prepareReadingNoteUpdate",Q_ARG(QVariant,noteId)));QTRY_COMPARE(reader->pendingCommands(),0);
        plan=reader->aiState().value("plan").toMap();QCOMPARE(plan.value("kind").toString(),QString("reading_note_suggestion"));QCOMPARE(plan.value("chatgpt_account").toString(),QString("synthetic-note-plan"));
        QVERIFY(!accounts->send(reader,plan,{}));QVERIFY(accounts->status().contains("being updated"));QCOMPARE(server.requests.size(),1);
        saved.setValue("chatGptPlan/connectionMode",QVariantList{"unknown"});saved.sync();QVERIFY(accounts->refreshConnection());QVERIFY(!reader->aiState().contains("plan"));
        QVERIFY(reader->setRegionNoteDraft(region,"Local edits still work without an AI connection"));QVERIFY(reader->saveRegionNoteDraft());QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(!reader->hasUnsavedReadingNotes());QCOMPARE(server.requests.size(),1);
    }

void ReaderChecks::changingConnectionRetiresAllWindowsTabsAndLateCredentialIntent() {
        ReadingPreferenceGuard preferences;ChatGptPreferenceGuard profileGuard;QSettings saved;
        for(const auto &key:ChatGptPreferenceGuard::keys())saved.remove(key);saved.sync();auto *accounts=ChatGptAccounts::instance();QVERIFY(accounts->refreshConnection());
        MockChatServer server;QVERIFY(server.listen());QTemporaryDir scratch;QVERIFY(scratch.isValid());
        const auto first=scratch.filePath("synthetic-first.pdf"),second=scratch.filePath("synthetic-second.pdf");
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",first));QVERIFY(QFile::copy(first,second));
        auto *vault=new FakeCredentialStore;WorkspaceController workspace(nullptr,vault);QQmlApplicationEngine engine;
        engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
        NativeCorpus::Viewer other;QVERIFY(other.window);other.workspace.openFile(QUrl::fromLocalFile(first));auto *peer=other.workspace.activeReader();
        workspace.openFile(QUrl::fromLocalFile(first));auto *reader=workspace.activeReader();QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());QTRY_VERIFY(peer->pageCount()==1 && !peer->loading() && !peer->pendingCommands());
        const QVariantMap request{{"action","DocumentChat"},{"current_page",0},{"question","Synthetic draft"},{"base_url",server.baseUrl()},{"model","synthetic-api-model"},{"document_knowledge_pages",QVariantList{}},{"reasoning_mode","default"},{"reasoning_encoding","none"}};
        reader->setAiInput("view","chat");reader->setAiInput("question","Keep this unsent draft");reader->prepareAi(request);peer->prepareAi(request);
        QTRY_COMPARE(reader->pendingCommands(),0);QTRY_COMPARE(peer->pendingCommands(),0);const auto old=reader->aiState().value("plan").toMap();QVERIFY(!old.isEmpty());QVERIFY(!peer->aiState().value("plan").toMap().isEmpty());
        auto *term=qobject_cast<ReadingTermController *>(reader->readingTerm());QVERIFY(term);auto termRequest=request;termRequest.insert("action","SummarizeDocument");termRequest.insert("question","LyraReader");QVERIFY(term->prepare(termRequest));QTRY_COMPARE(term->state().value("phase").toString(),QString("preview"));
        auto knowledge=request;knowledge.insert("action","SummarizeDocument");knowledge.insert("question",QVariant{});knowledge.insert("document_knowledge",true);reader->prepareDocumentReading(knowledge);QTRY_COMPARE(reader->documentReading().value("phase").toString(),QString("preview"));
        workspace.openFile(QUrl::fromLocalFile(second));auto *tab=workspace.activeReader();QVERIFY(tab!=reader);QTRY_VERIFY(tab->pageCount()==1 && !tab->loading() && !tab->pendingCommands());tab->prepareAi(request);QTRY_COMPARE(tab->pendingCommands(),0);QVERIFY(!tab->aiState().value("plan").toMap().isEmpty());
        // Simulate the asynchronous credential boundary with a loopback plan. If the
        // old intent survived, its reply could start a real mock HTTP request.
        const auto id=workspace.credentials()->read(server.baseUrl());QCOMPARE(vault->requests.size(),1);
        readerSurfaceForTest(window)->setProperty("credentialReadId",double(id));readerSurfaceForTest(window)->setProperty("pendingAiReader",QVariant::fromValue(reader));readerSurfaceForTest(window)->setProperty("pendingAiPlan",old);
        QVERIFY(accounts->selectConnectionMode("chatGPT"));
        QCOMPARE(readerSurfaceForTest(window)->property("credentialReadId").toDouble(),-1.);QVERIFY(!readerSurfaceForTest(window)->property("pendingAiReader").value<QObject *>());
        for(auto *value:{reader,tab,peer})QVERIFY(!value->aiState().contains("plan"));
        QVERIFY(term->state().isEmpty());QTRY_COMPARE(reader->documentReading().value("phase").toString(),QString("idle"));
        QCOMPARE(reader->aiState().value("input").toMap().value("question").toString(),QString("Keep this unsent draft"));
        vault->reply(0,"SYNTHETIC_LATE_KEY");QTest::qWait(100);QVERIFY(!reader->aiState().value("running").toBool());QCOMPARE(server.requests.size(),0);
        // Even a retained API plan cannot start or request a new credential in plan mode.
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"sendAi",Q_ARG(QVariant,QVariant::fromValue(reader)),Q_ARG(QVariant,old),Q_ARG(QVariant,QString()),Q_ARG(QVariant,QString())));
        QCOMPARE(vault->requests.size(),1);QCOMPARE(server.requests.size(),0);
    }

void ReaderChecks::chatGptSettingsLabelsFitTheSmallestRestorableWindow_data() {
        QTest::addColumn<QString>("appearance");
        QTest::newRow("light") << QStringLiteral("light");
        QTest::newRow("dark") << QStringLiteral("dark");
    }

void ReaderChecks::chatGptSettingsLabelsFitTheSmallestRestorableWindow() {
        QFETCH(QString, appearance);
        NativeCorpus::Viewer view;
        QVERIFY(view.window);
        const QString key = "auxiliarySettingsGeometry";
        const auto previous = view.workspace.preference(key, {});
        const auto restore = qScopeGuard([&] { view.workspace.setPreference(key, previous); });
        view.workspace.setPreference(key, QVariantMap{{"width", 360}, {"height", 580}});
        QVERIFY(readerSurfaceForTest(view.window)->setProperty("appearance", appearance));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window), "showSettings"));
        auto *settings = view.window->findChild<QQuickWindow *>("settingsWindow");
        QVERIFY(settings);
        QTRY_VERIFY(settings->isVisible());QVERIFY(QMetaObject::invokeMethod(settings,"selectPage",Q_ARG(QVariant,"ai")));
        QTRY_COMPARE(settings->width(), 360);
        for (const auto *name : {"settingsAiConnectionModeSegment0", "settingsAiConnectionModeSegment1"}) {
            auto *checkBox = visualItem(settings->contentItem(),name);
            QVERIFY(checkBox);
            const auto label = [&] { return checkBox->property("contentItem").value<QQuickItem *>(); };
            QTRY_VERIFY(label() && label()->width() > 0);
            const QFontMetricsF metrics(checkBox->property("font").value<QFont>());
            const auto text = checkBox->property("text").toString();
            QTRY_VERIFY2_WITH_TIMEOUT(metrics.horizontalAdvance(text) <= label()->width() + 1,
                    qPrintable(QString("%1 takes %2 pixels in %3").arg(text)
                               .arg(metrics.horizontalAdvance(text)).arg(label()->width())), 1500);
        }
        QVERIFY(settings->close());
    }

void ReaderChecks::chatGptReasoningFollowsTheAccountAndModel() {
    ChatGptPreferenceGuard preferences;
    NativeCorpus::Viewer view;
    QVERIFY(view.window);
    auto *accounts = view.workspace.chatGptAccounts();
    const QVariantList catalog{
        QVariantMap{{"id","one"},{"name","One"},{"reasoning_efforts",QVariantList{"low","xhigh"}}},
        QVariantMap{{"id","two"},{"name","Two"},{"reasoning_efforts",QVariantList{"medium"}}},
        QVariantMap{{"id","legacy"},{"name","Legacy"}}
    };
    auto profile = [&](const QString &id) {
        return QVariantMap{{"id",id},{"connected",true},{"model","one"},{"models",catalog},
                           {"clientId","oaiapp_synthetic"},{"subject",id},{"future_metadata","preserved"}};
    };
    QSettings settings;
    settings.setValue("chatGptPlan/accounts",QVariantList{profile("first"),profile("second")});
    settings.setValue("chatGptPlan/selected","first");
    settings.setValue("chatGptPlan/connectionMode","chatGPT");
    settings.sync();
    QVERIFY(accounts->refreshConnection());
    QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"showSettings"));
    auto *window = view.window->findChild<QQuickWindow *>("settingsWindow");
    QVERIFY(window && QMetaObject::invokeMethod(window,"selectPage",Q_ARG(QVariant,"ai")));
    auto *picker = visualItem(window->contentItem(),"chatGptReasoningEffort");
    QVERIFY(picker);
    QTRY_VERIFY(picker->isVisible() && picker->isEnabled());
    QTRY_COMPARE(picker->property("count").toInt(),3);
    QCOMPARE(picker->property("currentText").toString(),QString("Model default"));
    const auto revision = accounts->profileRevision();
    QVERIFY(QMetaObject::invokeMethod(picker,"activated",Q_ARG(int,2)));
    QTRY_COMPARE(accounts->reasoningEffort(),QString("xhigh"));
    QVERIFY(accounts->profileRevision() > revision);
    QCOMPARE(picker->property("currentText").toString(),QString("Extra high"));
    accounts->selectModel("two");
    QVERIFY(accounts->reasoningEffort().isEmpty());
    accounts->selectReasoningEffort("xhigh");
    QVERIFY(accounts->reasoningEffort().isEmpty());
    accounts->selectReasoningEffort("medium");
    QCOMPARE(accounts->reasoningEffort(),QString("medium"));
    accounts->selectModel("legacy");
    QTRY_VERIFY(!picker->isEnabled());
    QCOMPARE(picker->property("currentText").toString(),QString("Model default"));
    accounts->selectModel("one");
    QCOMPARE(accounts->reasoningEffort(),QString("xhigh"));
    accounts->selectAccount("second");
    QVERIFY(accounts->reasoningEffort().isEmpty());
    accounts->selectAccount("first");
    QCOMPARE(accounts->reasoningEffort(),QString("xhigh"));
    accounts->selectReasoningEffort("");
    QVERIFY(accounts->reasoningEffort().isEmpty());
    accounts->selectModel("two");
    QCOMPARE(accounts->reasoningEffort(),QString("medium"));
    settings.sync();
    const auto stored = settings.value("chatGptPlan/accounts").toList().first().toMap();
    QCOMPARE(stored.value("future_metadata").toString(),QString("preserved"));
    QCOMPARE(stored.value("reasoningEffortByModel").toMap().size(),1);
    QVERIFY(window->close());
}

void ReaderChecks::chatGptModelReloadKeepsTheSavedConnectionWhenAnotherProcessOwnsIt() {
        NativeCorpus::Viewer view;QVERIFY(view.window);
        auto *accounts=view.workspace.chatGptAccounts();QVERIFY(accounts);
        QSettings settings;
        const QString roster="chatGptPlan/accounts",selected="chatGptPlan/selected";
        const auto previousRoster=settings.value(roster),previousSelected=settings.value(selected);
        const auto oldGeometry=view.workspace.preference("auxiliarySettingsGeometry",{});
        const auto restore=qScopeGuard([&] {
            if(previousRoster.isValid())settings.setValue(roster,previousRoster);else settings.remove(roster);
            if(previousSelected.isValid())settings.setValue(selected,previousSelected);else settings.remove(selected);
            settings.sync();accounts->selectAccount(previousSelected.toString());
            view.workspace.setPreference("auxiliarySettingsGeometry",oldGeometry);
        });
        const QString id="synthetic-catalog-connection";
        const QVariantList original{QVariantMap{
            {"id",id},{"clientId","oaiapp_synthetic"},{"subject","synthetic-reader"},
            {"label","Connection 1"},{"email","reader@example.invalid"},
            {"connected",true},{"model",""},{"models",QVariantList{}},{"future_metadata","preserved"}
        }};
        settings.setValue(roster,original);settings.setValue(selected,id);settings.sync();
        QCOMPARE(settings.status(),QSettings::NoError);
        accounts->selectAccount(id);
        QVERIFY(accounts->connected());QVERIFY(accounts->models().isEmpty());
        view.workspace.setPreference("auxiliarySettingsGeometry",QVariantMap{{"width",360},{"height",580}});
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"showSettings"));
        auto *window=view.window->findChild<QQuickWindow *>("settingsWindow");QVERIFY(window);QVERIFY(QMetaObject::invokeMethod(window,"selectPage",Q_ARG(QVariant,"ai")));
        QTRY_VERIFY(window->isVisible());QTRY_COMPARE(window->width(),360);
        auto *reload=visualItem(window->contentItem(),"reloadChatGptModels");
        QVERIFY(reload && reload->isVisible() && reload->isEnabled());
        auto *scroll=visualItem(window->contentItem(),"settingsScroll");QVERIFY(scroll);
        auto *flickable=scroll->property("contentItem").value<QQuickItem *>();QVERIFY(flickable);
        window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);
        reload->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(reload->hasActiveFocus());
        QTRY_VERIFY(reload->mapRectToItem(scroll,reload->boundingRect()).top()>=0
            && reload->mapRectToItem(scroll,reload->boundingRect()).bottom()<=scroll->height());
        QTest::qWait(80);
        const auto bounds=reload->mapRectToScene(reload->boundingRect());
        QVERIFY(bounds.left()>=0 && bounds.right()<=window->width());
        const auto config=QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
        const auto folder=QDir(config).filePath("chatgpt-accounts");
        QVERIFY(QDir().mkpath(folder));
        const auto hash=QString::fromLatin1(QCryptographicHash::hash(id.toUtf8(),QCryptographicHash::Sha256).toHex());
        QLockFile lock(QDir(folder).filePath("chatgpt-"+hash+".lock"));
        QVERIFY(lock.tryLock(0));
        QVERIFY(QMetaObject::invokeMethod(reload,"clicked"));
        QVERIFY(accounts->status().contains("being updated"));
        QVERIFY(!accounts->busy());QVERIFY(accounts->connected());QVERIFY(accounts->models().isEmpty());
        QCOMPARE(accounts->accounts(),original);
        settings.sync();QCOMPARE(settings.value(roster).toList(),original);
        const auto snapshot=qEnvironmentVariable("LYRA_READER_CHATGPT_CATALOG_SNAPSHOT");
        if(!snapshot.isEmpty())QVERIFY(window->grabWindow().save(snapshot));
        settings.remove(roster);
        settings.remove(selected);
        settings.sync();
        QVERIFY(accounts->refreshConnection());
        QVERIFY(accounts->status().isEmpty());
        QVERIFY(window->close());
    }

void ReaderChecks::chatGptPreviewCannotFallBackToANonChatGptConnection() {
        QTemporaryDir scratch;
        QVERIFY(scratch.isValid());
        const auto path = scratch.filePath("synthetic-chatgpt.pdf");
        QVERIFY(QFile::copy(root + "/tests/fixtures/text-page.pdf", path));
        NativeCorpus::Viewer view;
        QVERIFY(view.window);
        view.workspace.openFile(QUrl::fromLocalFile(path));
        auto *reader = view.workspace.activeReader();
        QTRY_COMPARE(reader->pageCount(), 1);
        QTRY_COMPARE(reader->pendingCommands(), 0);
        QVERIFY(!view.workspace.chatGptAccounts()->connected());
        const QString accountId = "synthetic-registration-id";
        reader->prepareAi({{"action", "DocumentChat"}, {"current_page", 0},
                          {"question", "What is in this synthetic document?"},
                          {"base_url", "http://127.0.0.1:1/v1"}, {"model", "synthetic-model"},
                          {"chatgpt_account", accountId}, {"document_knowledge", false},
                          {"document_knowledge_pages", QVariantList{}},
                          {"reasoning_mode", "default"}, {"reasoning_encoding", "none"}});
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(), 0, 10000);
        const auto state = reader->aiState();
        const auto plan = state.value("plan").toMap();
        QVERIFY2(!plan.isEmpty(), qPrintable(state.value("status").toString()));
        QCOMPARE(plan.value("endpoint").toString(), QString("https://api.openai.com/v1/responses"));
        QCOMPARE(plan.value("chatgpt_account").toString(), accountId);
        QVERIFY(!plan.value("is_local").toBool());
        const auto parts = plan.value("parts").toList();
        QCOMPARE(parts.size(), 1);
        const auto body = QJsonDocument::fromJson(parts.first().toMap().value("wire_body").toString().toUtf8()).object();
        QCOMPARE(body.value("model").toString(), QString("synthetic-model"));
        QVERIFY(body.value("stream").toBool());
        QVERIFY(body.value("store").isBool() && !body.value("store").toBool());
        QVERIFY(body.value("input").isArray());

        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window), "sendAi", Q_ARG(QVariant, QVariant::fromValue(reader)),
                                         Q_ARG(QVariant, plan), Q_ARG(QVariant, QString()),
                                         Q_ARG(QVariant, QString())));
        QCOMPARE(readerSurfaceForTest(view.window)->property("credentialReadId").toDouble(), -1.0);
        QVERIFY(readerSurfaceForTest(view.window)->property("operationStatus").toString().contains("Check the ChatGPT connection"));
        QVERIFY(!reader->aiState().value("running").toBool());

        auto *accounts = view.workspace.chatGptAccounts();
        QVERIFY(QMetaObject::invokeMethod(accounts, "profileChanged"));
        QVERIFY(!reader->aiState().contains("plan"));
        QVERIFY(!reader->aiState().contains("previewChatGptAccount"));
    }

void ReaderChecks::chatGptSelectionPreservesTheReviewedPassage_data() {
        QTest::addColumn<QString>("action");
        QTest::addColumn<QString>("readingKind");
        QTest::addColumn<QString>("planKind");
        QTest::newRow("summary") << QStringLiteral("SummarizeSelection") << QStringLiteral("summary")
                                 << QStringLiteral("reading_summary_selection");
        QTest::newRow("translation") << QStringLiteral("TranslateSelection") << QStringLiteral("translation")
                                     << QStringLiteral("reading_translation");
    }

void ReaderChecks::chatGptSelectionPreservesTheReviewedPassage() {
        QFETCH(QString, action);
        QFETCH(QString, readingKind);
        QFETCH(QString, planKind);
        QTemporaryDir scratch;
        QVERIFY(scratch.isValid());
        const auto path = scratch.filePath("synthetic-selection.pdf");
        QVERIFY(QFile::copy(root + "/tests/fixtures/text-page.pdf", path));
        NativeCorpus::Viewer view;
        QVERIFY(view.window);
        view.workspace.openFile(QUrl::fromLocalFile(path));
        auto *reader = view.workspace.activeReader();
        QTRY_COMPARE(reader->pageCount(), 1);
        QTRY_COMPARE(reader->pendingCommands(), 0);
        reader->requestText(0);
        QTRY_VERIFY(reader->textPages().contains("0"));
        QTRY_COMPARE(reader->pendingCommands(), 0);
        const auto selection = reader->selectionText(0, 0, 17);
        QVERIFY(selection.value("ready").toBool());
        const auto exact = selection.value("text").toString();
        QVERIFY(!exact.trimmed().isEmpty());
        const QVariantMap range{{"page", 0}, {"start", 0}, {"end", 17}};
        QVariantMap request{{"action", action}, {"current_page", 0}, {"language", "French"},
                            {"base_url", "http://127.0.0.1:1/v1"}, {"model", "synthetic-model"},
                            {"chatgpt_account", "synthetic-registration-id"}, {"document_knowledge", false},
                            {"document_knowledge_pages", QVariantList{}}, {"selection", range},
                            {"reasoning_mode", "default"}, {"reasoning_encoding", "none"}};
        const QVariantMap options{{"kind", readingKind}, {"detail", "Standard"}};
        reader->prepareAi(request, {}, options);
        QVERIFY(readerSurfaceForTest(view.window)->setProperty("selection", QVariantMap{{"page", 0}, {"start", 23}, {"end", 24}}));
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(), 0, 10000);
        const auto state = reader->aiState();
        const auto plan = state.value("plan").toMap();
        QVERIFY2(!plan.isEmpty(), qPrintable(state.value("status").toString()));
        QCOMPARE(plan.value("kind").toString(), planKind);
        QCOMPARE(plan.value("endpoint").toString(), QString("https://api.openai.com/v1/responses"));
        QCOMPARE(plan.value("reading_scope").toMap().value("selection").toMap(), range);
        QCOMPARE(plan.value("source_pages").toList(), QVariantList{1});
        const auto sources = plan.value("sources").toList();
        QCOMPARE(sources.size(), 1);
        QCOMPARE(sources.first().toMap().value("snippet").toString(), exact);
        const auto parts = plan.value("parts").toList();
        QCOMPARE(parts.size(), 1);
        const auto body = QJsonDocument::fromJson(parts.first().toMap().value("wire_body").toString().toUtf8()).object();
        QVERIFY(body.value("stream").toBool());
        QVERIFY(body.value("store").isBool() && !body.value("store").toBool());
        const QJsonDocument input(body.value("input").toArray());
        QVERIFY(QString::fromUtf8(input.toJson(QJsonDocument::Compact)).contains(exact));
        QVERIFY(!reader->startAi({}, plan));

        QSignalSpy finished(reader, &ReaderController::commandFinished);
        const auto rejected = reader->submit("ai_start", {{"plan", plan}, {"chatgpt_account", "other-connection"}});
        QTRY_COMPARE(reader->pendingCommands(), 0);
        bool noFallback = false;
        for (const auto &completion : finished) {
            if (completion[0].toULongLong() == rejected)
                noFallback = completion[3].toString().contains("Preview the request again");
        }
        QVERIFY(noFallback);
        QVERIFY(!reader->aiState().value("running").toBool());

        request.insert("action", "SummarizeDocument");
        reader->prepareAi(request, {}, options);
        QTRY_COMPARE(reader->pendingCommands(), 0);
        QVERIFY(!reader->aiState().contains("plan"));
        QVERIFY(reader->aiState().value("status").toString().contains("does not use the ChatGPT plan"));
    }

void ReaderChecks::chatGptRegionPreviewFreezesThePngAndRetiresAnOldAccount() {
        QTemporaryDir scratch;
        QVERIFY(scratch.isValid());
        const auto path = scratch.filePath("synthetic-region.pdf");
        QVERIFY(QFile::copy(root + "/tests/fixtures/text-page.pdf", path));
        NativeCorpus::Viewer view;
        QVERIFY(view.window);
        auto *accounts = view.workspace.chatGptAccounts();
        QVERIFY(!accounts->connected());
        const auto *button = view.window->findChild<QQuickItem *>("prepareAiRegionWithChatGpt");
        auto *card = view.window->findChild<QQuickItem *>("aiRegionCard");
        QVERIFY(button && card);
        view.workspace.openFile(QUrl::fromLocalFile(path));
        auto *reader = view.workspace.activeReader();
        QTRY_COMPARE(reader->pageCount(), 1);
        QTRY_COMPARE(reader->pendingCommands(), 0);
        QVERIFY(reader->captureAiRegion(0, {{"x", 60}, {"y", 55}, {"width", 420}, {"height", 180}}, 1));
        QTRY_VERIFY_WITH_TIMEOUT(!reader->aiRegion().value("image_png").toString().isEmpty(), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!reader->hasUnsavedReadingNotes() && !reader->pendingCommands(), 10000);
        QVERIFY(QMetaObject::invokeMethod(card, "open"));
        QTRY_VERIFY(card->isVisible());
        QVERIFY(!button->isVisible());
        const auto png = reader->aiRegion().value("image_png").toString();
        const QVariantMap settings{{"baseUrl", "http://127.0.0.1:1/v1"}, {"model", "fixture"},
                                   {"chatgptAccount", "synthetic-registration-id"}, {"chatgptEffort", "high"}, {"imageInput", false}};
        const QString question = "Which text is in the synthetic image?";

        reader->setAiRegionQuestion(question);
        reader->prepareAiRegion(settings);
        QVERIFY(reader->aiState().value("status").toString().contains("Saving this conversation"));
        QCOMPARE(reader->aiState().value("previewChatGptAccount").toString(), QString("synthetic-registration-id"));
        QVERIFY(QMetaObject::invokeMethod(accounts, "profileChanged"));
        QTRY_VERIFY_WITH_TIMEOUT(!reader->hasUnsavedReadingNotes() && !reader->pendingCommands(), 10000);
        QVERIFY(!reader->aiState().contains("plan"));
        QCOMPARE(reader->aiRegion().value("question").toString(), question);

        reader->prepareAiRegion(settings);
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(), 0, 10000);
        const auto state = reader->aiState();
        const auto plan = state.value("plan").toMap();
        QVERIFY2(!plan.isEmpty(), qPrintable(state.value("status").toString()));
        QCOMPARE(plan.value("action").toString(), QString("RegionQuestion"));
        QCOMPARE(plan.value("endpoint").toString(), QString("https://api.openai.com/v1/responses"));
        QCOMPARE(plan.value("source_pages").toList(), QVariantList{1});
        const auto parts = plan.value("parts").toList();
        QCOMPARE(parts.size(), 1);
        const auto body = QJsonDocument::fromJson(parts.first().toMap().value("wire_body").toString().toUtf8()).object();
        QVERIFY(body.value("store").isBool() && !body.value("store").toBool());
        QCOMPARE(body.value("reasoning").toObject().value("effort").toString(),QString("high"));
        int imageCount = 0;
        for (const auto &message : body.value("input").toArray()) {
            for (const auto &content : message.toObject().value("content").toArray()) {
                const auto entry = content.toObject();
                if (entry.value("type").toString() == "input_image") {
                    QCOMPARE(entry.value("image_url").toString(), QString("data:image/png;base64,") + png);
                    ++imageCount;
                }
            }
        }
        QCOMPARE(imageCount, 1);

        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window), "sendAi", Q_ARG(QVariant, QVariant::fromValue(reader)),
                                         Q_ARG(QVariant, plan), Q_ARG(QVariant, QString()), Q_ARG(QVariant, QString())));
        QCOMPARE(readerSurfaceForTest(view.window)->property("credentialReadId").toDouble(), -1.0);
        QVERIFY(readerSurfaceForTest(view.window)->property("operationStatus").toString().contains("Check the ChatGPT connection"));
        QVERIFY(!reader->aiState().value("running").toBool());
    }

void ReaderChecks::aiStartDoesNotDispatchAfterSynchronousInvalidation_data() {
        QTest::addColumn<bool>("invalidateDuringAdmission");
        QTest::newRow("state-notification") << false;
        QTest::newRow("queue-notification") << true;
    }

void ReaderChecks::aiStartDoesNotDispatchAfterSynchronousInvalidation() {
        QFETCH(bool, invalidateDuringAdmission);
        MockChatServer server;
        QVERIFY(server.listen());
        QTemporaryDir scratch;
        QVERIFY(scratch.isValid());
        const auto path = scratch.filePath("synthetic-admission.pdf");
        QVERIFY(QFile::copy(root + "/tests/fixtures/text-page.pdf", path));
        NativeCorpus::Viewer view;
        QVERIFY(view.window);
        view.workspace.openFile(QUrl::fromLocalFile(path));
        auto *reader = view.workspace.activeReader();
        QTRY_COMPARE(reader->pageCount(), 1);
        QTRY_COMPARE(reader->pendingCommands(), 0);
        const QVariantMap request{{"action", "TranslateSelection"}, {"current_page", 0}, {"language", "French"},
                                  {"base_url", server.baseUrl()}, {"model", "synthetic"},
                                  {"document_knowledge_pages", QVariantList{}}, {"reasoning_mode", "default"},
                                  {"reasoning_encoding", "none"},
                                  {"selection", QVariantMap{{"page", 0}, {"start", 0}, {"end", 12}}}};
        const QVariantMap options{{"kind", "translation"}, {"detail", "Standard"}};
        const auto plan = [&] { return reader->aiState().value("plan").toMap(); };
        reader->prepareAi(request, {}, options);
        QTRY_COMPARE(reader->pendingCommands(), 0);
        const auto reviewed = plan();
        QVERIFY(!reviewed.isEmpty());

        bool invalidated = false;
        const auto invalidate = [&] {
            if (invalidated || !reader->aiState().value("running").toBool()) return;
            invalidated = true;
            reader->invalidateAiPlan();
        };
        const auto hook = invalidateDuringAdmission
            ? connect(reader, &ReaderController::commandsChanged, this, invalidate)
            : connect(reader, &ReaderController::aiStateChanged, this, invalidate);
        QVERIFY(!reader->startAi("local", reviewed));
        disconnect(hook);
        QVERIFY(invalidated);
        QTRY_COMPARE(reader->pendingCommands(), 0);
        QVERIFY(!reader->aiState().value("running").toBool());
        QVERIFY(plan().isEmpty());
        QCOMPARE(server.requests.size(), 0);

        reader->prepareAi(request, {}, options);
        QTRY_COMPARE(reader->pendingCommands(), 0);
        QVERIFY(!plan().isEmpty());
        const auto response = MockChatServer::delta({{"content", "<!--lyra:0--> Synthetic translation"}});
        server.responses.append({{response, QByteArray("data: [DONE]\\n\\n")}, 5, 200});
        QVERIFY(reader->startAi("local", plan()));
        QTRY_COMPARE(server.requests.size(), 1);
        QTRY_VERIFY(!reader->aiState().value("running").toBool());
        QTRY_COMPARE(reader->pendingCommands(), 0);
    }

void ReaderChecks::chatGptBackgroundReadingUsesTheReviewedConnectionAndStopsOnProfileChange() {
        QTemporaryDir scratch;
        QVERIFY(scratch.isValid());
        const auto previousCache = qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");
        const auto restore = qScopeGuard([&] { qputenv("LYRA_READER_DOCUMENT_CACHE_DIR", previousCache); });
        qputenv("LYRA_READER_DOCUMENT_CACHE_DIR", scratch.filePath("cache").toUtf8());
        const auto path = scratch.filePath("synthetic-reading.pdf");
        QVERIFY(QFile::copy(root + "/tests/fixtures/text-page.pdf", path));
        NativeCorpus::Viewer view;
        QVERIFY(view.window);
        auto *accounts = view.workspace.chatGptAccounts();
        QVERIFY(!accounts->connected());
        view.workspace.openFile(QUrl::fromLocalFile(path));
        auto *reader = view.workspace.activeReader();
        QTRY_COMPARE(reader->pageCount(), 1);
        QTRY_COMPARE(reader->pendingCommands(), 0);
        const QVariantMap request{{"action", "SummarizeDocument"}, {"current_page", 0},
                                  {"base_url", "http://127.0.0.1:1/v1"}, {"model", "synthetic-model"},
                                  {"chatgpt_account", "synthetic-reading-registration"}, {"document_knowledge", true},
                                  {"document_knowledge_pages", QVariantList{}},
                                  {"reasoning_mode", "default"}, {"reasoning_encoding", "none"}};
        reader->prepareDocumentReading(request);
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(), 0, 10000);
        const auto state = reader->documentReading();
        QCOMPARE(state.value("phase").toString(), QString("preview"));
        const auto plan = state.value("plan").toMap();
        QCOMPARE(plan.value("chatgpt_account").toString(), QString("synthetic-reading-registration"));
        QCOMPARE(plan.value("endpoint").toString(), QString("https://api.openai.com/v1/responses"));
        const auto token = state.value("token").toString();
        QVERIFY(!token.isEmpty());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window), "sendAi", Q_ARG(QVariant, QVariant::fromValue(reader)),
                                         Q_ARG(QVariant, plan), Q_ARG(QVariant, QString("document-reading")),
                                         Q_ARG(QVariant, token)));
        QCOMPARE(readerSurfaceForTest(view.window)->property("credentialReadId").toDouble(), -1.0);
        QVERIFY(readerSurfaceForTest(view.window)->property("operationStatus").toString().contains("Check the ChatGPT connection"));
        QCOMPARE(reader->documentReading().value("phase").toString(), QString("preview"));
        QVERIFY(QMetaObject::invokeMethod(accounts, "profileChanged"));
        QTRY_COMPARE_WITH_TIMEOUT(reader->documentReading().value("phase").toString(), QString("idle"), 10000);
        QVERIFY(!reader->startDocumentReading("synthetic-only", plan, token));

        QSignalSpy commands(reader, &ReaderController::commandFinished);
        bool changedBeforeSubmit = false;
        const auto change = connect(reader, &ReaderController::documentReadingChanged, this, [&] {
            if (!changedBeforeSubmit && reader->documentReading().value("phase").toString() == "preparing")
                changedBeforeSubmit = QMetaObject::invokeMethod(accounts, "profileChanged");
        });
        reader->prepareDocumentReading(request);
        disconnect(change);
        QVERIFY(changedBeforeSubmit);
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(), 0, 10000);
        QCOMPARE(reader->documentReading().value("phase").toString(), QString("idle"));
        for (const auto &completion : commands)
            QVERIFY(completion[1].toString() != "knowledge_prepare");
    }

void ReaderChecks::chatGptInplaceTranslationKeepsItsPreparedAccount() {
        QTemporaryDir scratch;
        QVERIFY(scratch.isValid());
        const auto path = scratch.filePath("synthetic-inplace.pdf");
        QVERIFY(QFile::copy(root + "/tests/fixtures/text-page.pdf", path));
        NativeCorpus::Viewer view;
        QVERIFY(view.window);
        auto *accounts = view.workspace.chatGptAccounts();
        QVERIFY(!accounts->connected());
        view.workspace.openFile(QUrl::fromLocalFile(path));
        auto *reader = view.workspace.activeReader();
        QTRY_COMPARE(reader->pageCount(), 1);
        QTRY_COMPARE(reader->pendingCommands(), 0);
        reader->requestText(0);
        QTRY_VERIFY(reader->textPages().contains("0"));
        QTRY_COMPARE(reader->pendingCommands(), 0);
        const auto count = reader->textPages().value("0").toMap().value("chars").toList().size();
        QVERIFY(count > 0);
        const QVariantMap request{{"action", "TranslateSelection"}, {"current_page", 0}, {"language","French"},
                                  {"selection", QVariantMap{{"page",0},{"start",0},{"end",count-1}}},
                                  {"base_url", "http://127.0.0.1:1/v1"}, {"model", "synthetic-plan-model"},
                                  {"chatgpt_account", "synthetic-translation-registration"},
                                  {"document_knowledge_pages", QVariantList{}},
                                  {"reasoning_mode", "default"}, {"reasoning_encoding", "none"}};
        QVERIFY(reader->prepareInplaceTranslation(request));
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(), 0, 10000);
        const auto state = reader->aiState();
        const auto plan = state.value("plan").toMap();
        QVERIFY2(!plan.isEmpty(), qPrintable(state.value("status").toString()));
        QCOMPARE(plan.value("kind").toString(), QString("inplace_translation"));
        QCOMPARE(plan.value("endpoint").toString(), QString("https://api.openai.com/v1/responses"));
        QVERIFY(!plan.value("translation_rows").toList().isEmpty());
        QVERIFY(reader->translationOverlays().isEmpty());

        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window), "sendAi", Q_ARG(QVariant, QVariant::fromValue(reader)),
                                         Q_ARG(QVariant, plan), Q_ARG(QVariant, QString()), Q_ARG(QVariant, QString())));
        QCOMPARE(readerSurfaceForTest(view.window)->property("credentialReadId").toDouble(), -1.0);
        QVERIFY(readerSurfaceForTest(view.window)->property("operationStatus").toString().contains("Check the ChatGPT connection"));
        QVERIFY(QMetaObject::invokeMethod(accounts, "profileChanged"));
        QTRY_COMPARE(reader->pendingCommands(), 0);
        QVERIFY(!reader->aiState().contains("plan"));
        QVERIFY(!reader->startAi("synthetic-only", plan));
        QVERIFY(reader->translationOverlays().isEmpty());
    }

void ReaderChecks::chatGptLayeredSummaryBatchRequiresTheReviewedConnection() {
        QTemporaryDir scratch;
        QVERIFY(scratch.isValid());
        const auto path = scratch.filePath("synthetic-batch.pdf");
        QVERIFY(QFile::copy(root + "/tests/fixtures/multipage.pdf", path));
        NativeCorpus::Viewer view;
        QVERIFY(view.window);
        auto *accounts = view.workspace.chatGptAccounts();
        QVERIFY(!accounts->connected());
        view.workspace.openFile(QUrl::fromLocalFile(path));
        auto *reader = view.workspace.activeReader();
        QTRY_COMPARE(reader->pageCount(), 3);
        QTRY_COMPARE(reader->pendingCommands(), 0);
        const QVariantMap request{{"current_page", 0}, {"base_url", "http://127.0.0.1:1/v1"},
                                  {"model", "synthetic-layered-model"}, {"chatgpt_account", "synthetic-layered-registration"},
                                  {"document_knowledge_pages", QVariantList{}},
                                  {"reasoning_mode", "default"}, {"reasoning_encoding", "none"}};
        QVERIFY(reader->prepareSummaryBatch("Page", 0, request, reader->documentGeneration(), -1));
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(), 0, 10000);
        const auto state = reader->aiState();
        const auto plan = state.value("plan").toMap();
        QVERIFY2(!plan.isEmpty(), qPrintable(state.value("status").toString()));
        QCOMPARE(plan.value("kind").toString(), QString("summary_batch"));
        QCOMPARE(plan.value("endpoint").toString(), QString("https://api.openai.com/v1/responses"));
        QCOMPARE(plan.value("parts").toList().size(), 3);

        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window), "sendAi", Q_ARG(QVariant, QVariant::fromValue(reader)),
                                         Q_ARG(QVariant, plan), Q_ARG(QVariant, QString()), Q_ARG(QVariant, QString())));
        QCOMPARE(readerSurfaceForTest(view.window)->property("credentialReadId").toDouble(), -1.0);
        QVERIFY(readerSurfaceForTest(view.window)->property("operationStatus").toString().contains("Check the ChatGPT connection"));
        QVERIFY(QMetaObject::invokeMethod(accounts, "profileChanged"));
        QTRY_COMPARE(reader->pendingCommands(), 0);
        QVERIFY(!reader->aiState().contains("plan"));
        QVERIFY(!reader->startAi("synthetic-only",plan));
    }

void ReaderChecks::objectDragKeepsTheColourBehindTransparentPixels() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("alpha-drag.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;readerSurfaceForTest(window)->setProperty("paperAppearance","original");view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(!reader->loading() && reader->pageCount()==1 && !reader->pendingCommands());QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setSecondaryRow",Q_ARG(QVariant,"edit"),Q_ARG(QVariant,false)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(settleReaderViewport(window));const auto model=reader->data().value("content_objects").toMap();QVariantMap title;for(const auto &v:model.value("items").toList())if(v.toMap().value("text").toString().contains("LyraReader fixture")){title=v.toMap();break;}QVERIFY(!title.isEmpty());const auto b=title.value("bounds").toMap();const QRectF bounds(b.value("x").toDouble(),b.value("y").toDouble(),b.value("width").toDouble(),b.value("height").toDouble());auto *drag=window->findChild<ContentDragItem *>("contentDragPreview");auto *pointer=visualItem(window->contentItem(),"contentPointer0");QVERIFY(drag && pointer);const auto colour=[&]{const auto image=window->grabWindow();if(image.isNull())return QColor();const auto p=pointer->mapToScene(QPointF(371,261)*readerSurfaceForTest(window)->property("zoom").toDouble());return image.pixelColor(qRound(p.x()*image.width()/window->width()),qRound(p.y()*image.height()/window->height()));};QTRY_VERIFY(colour().red()>100 && colour().green()<150);const auto original=colour();drag->prepare(0,title.value("id").toString(),model.value("revision").toString(),bounds);const auto region=bounds.adjusted(-2,-2,2,2);drag->setOffset(QPointF(370-region.x(),260-region.y()));QTRY_COMPARE_WITH_TIMEOUT(drag->status(),1,15000);QTest::qWait(100);const auto painted=colour();qInfo()<<"Transparent drag sample"<<original<<painted;QVERIFY2(qAbs(painted.red()-original.red())<6 && qAbs(painted.green()-original.green())<6 && qAbs(painted.blue()-original.blue())<6,"Transparent margins must preserve the coloured page below the dragged object");drag->cancel();QVERIFY(!reader->hasUnsavedChanges());
    }

void ReaderChecks::copiedSelectionsExcludeMarginCountersWithoutChangingRawText_data() {
        QTest::addColumn<QString>("fixture");QTest::newRow("counters")<<QString("two-column-line-numbers.pdf");
        QTest::newRow("discretionary")<<QString("selection-discretionary-hyphens.pdf");
    }

void ReaderChecks::copiedSelectionsExcludeMarginCountersWithoutChangingRawText() {
        QFETCH(QString,fixture);QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("selection.pdf");
        QVERIFY(QFile::copy(root+"/tests/fixtures/"+fixture,path));QFile source(path);QVERIFY(source.open(QIODevice::ReadOnly));const auto before=source.readAll();source.close();
        RecordingClipboardWorkspace workspace;QQmlApplicationEngine engine;
        engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("reader",workspace.activeReader());engine.rootContext()->setContextProperty("workspace",&workspace);
        engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
        workspace.openFile(QUrl::fromLocalFile(path));auto *reader=workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(settleReaderViewport(window));
        reader->requestText(0);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QTRY_VERIFY(reader->textPages().contains("0"));
        const auto page=reader->textPages().value("0").toMap();const auto chars=page.value("chars").toList();QVERIFY(!chars.isEmpty());QCOMPARE(page.value("selection_excluded_indices").toList().size(),60);
        QVERIFY(page.value("text").toString().contains("001"));QVERIFY(page.value("text").toString().contains("020"));
        const int last=int(chars.size())-1;
        const auto cached=reader->selectionText(0,last,0);QVERIFY(cached.value("ready").toBool());QVERIFY(!cached.contains("error"));
        const QString raw=cached.value("text").toString();QVERIFY(!raw.contains("001") && !raw.contains("020"));if(!fixture.startsWith("selection-discretionary"))QVERIFY(raw.contains("42") && raw.contains("[12]"));
        auto selectAll=[&]{return readerSurfaceForTest(window)->setProperty("selection",QVariantMap{{"page",0},{"start",last},{"end",0}});};
        QVERIFY(selectAll());QVariant selected;QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"selectedText",Q_RETURN_ARG(QVariant,selected)));QCOMPARE(selected.toString(),raw);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"copySelection"));QCOMPARE(workspace.copies,1);
        const auto copied=workspace.copied;QVERIFY(!copied.contains(QChar(2)) && !copied.contains(QChar(0xad)));
        if(fixture.startsWith("selection-discretionary")){QVERIFY(raw.contains(QChar(2)));QVERIFY(copied.contains("conditioning") && copied.contains("ordinary"));QVERIFY(copied.contains("fine-grained") && copied.contains("Time-Aware"));}
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"selectedText",Q_RETURN_ARG(QVariant,selected)));QCOMPARE(selected.toString(),raw);QCOMPARE(reader->textPages().value("0").toMap().value("text"),page.value("text"));
        // Missing text and a counter-only empty range must not erase a prior copy.
        QVERIFY(readerSurfaceForTest(window)->setProperty("selection",QVariantMap{{"page",999},{"start",0},{"end",1}}));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"copySelection"));QCOMPARE(workspace.copies,1);QCOMPARE(workspace.copied,copied);
        const int excluded=page.value("selection_excluded_indices").toList().first().toInt();
        QVERIFY(readerSurfaceForTest(window)->setProperty("selection",QVariantMap{{"page",0},{"start",excluded},{"end",excluded}}));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"copySelection"));QCOMPARE(workspace.copies,1);QCOMPARE(workspace.copied,copied);QVERIFY(selectAll());
        // A frozen reader has no editable-document handle. Its loaded text fallback
        // must use the same original-index exclusions as the prepared shared cache.
        const auto frozen=reader->renderSource();QVERIFY(frozen);workspace.newTab();auto *snapshot=workspace.activeReader();QVERIFY(snapshot!=reader);
        QVERIFY(snapshot->openSnapshot(frozen,QUrl::fromLocalFile(path),"Frozen selection"));QTRY_COMPARE_WITH_TIMEOUT(snapshot->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(snapshot->pendingCommands(),0,10000);QVERIFY(settleReaderViewport(window));
        snapshot->requestText(0);QTRY_COMPARE_WITH_TIMEOUT(snapshot->pendingCommands(),0,10000);QTRY_VERIFY(snapshot->textPages().contains("0"));QVERIFY(!snapshot->selectionText(0,0,last).value("ready").toBool());
        QVERIFY(selectAll());QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"selectedText",Q_RETURN_ARG(QVariant,selected)));QCOMPARE(selected.toString(),raw);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"copySelection"));QCOMPARE(workspace.copies,2);QCOMPARE(workspace.copied,copied);
        workspace.selectTab(0);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(settleReaderViewport(window));QVERIFY(selectAll());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"markSelection",Q_ARG(QVariant,"highlight")));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        const auto marks=reader->data().value("marks").toMap().value("annotations").toList();QCOMPARE(marks.size(),1);
        const auto quads=marks.first().toMap().value("quads").toList();QVERIFY(!quads.isEmpty());
        for(const auto &q:quads){const auto box=q.toMap();QVERIFY(box.value("x").toDouble()>=59);QVERIFY(box.value("x").toDouble()+box.value("width").toDouble()<565);}
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"saveDocument",Q_ARG(QVariant,false)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QTRY_VERIFY_WITH_TIMEOUT(!reader->hasUnsavedChanges(),10000);QVERIFY(settleReaderViewport(window));
        ReaderController reopened;reopened.openFile(QUrl::fromLocalFile(path));QTRY_COMPARE_WITH_TIMEOUT(reopened.pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reopened.pendingCommands(),0,10000);
        reopened.submit("annotations");reopened.requestText(0);QTRY_COMPARE_WITH_TIMEOUT(reopened.pendingCommands(),0,10000);const auto fileMarks=reopened.data().value("annotations").toList();QCOMPARE(fileMarks.size(),1);
        const auto savedQuads=fileMarks.first().toMap().value("quads").toList();QVERIFY(!savedQuads.isEmpty());
        for(const auto &q:savedQuads){const auto box=q.toMap();QVERIFY(box.value("x_pt").toDouble()>=59);QVERIFY(box.value("x_pt").toDouble()+box.value("width_pt").toDouble()<565);}
        QVERIFY(reopened.textPages().value("0").toMap().value("text").toString().contains("001"));
        QFile original(root+"/tests/fixtures/"+fixture);QVERIFY(original.open(QIODevice::ReadOnly));QCOMPARE(original.readAll(),before);
    }

void ReaderChecks::selectionFallbackKeepsUnicodeScalarsAndOriginalIndices() {
        QFile script(":/qml/ReaderLogic.js");QVERIFY(script.open(QIODevice::ReadOnly));auto code=script.readAll();code=code.mid(code.indexOf('\n')+1);QJSEngine engine;QVERIFY(!engine.evaluate(QString::fromUtf8(code)).isError());
        const auto chars=engine.evaluate("[{unicode:0,x_pt:60,y_pt:20,width_pt:1,height_pt:10},{unicode:49,x_pt:10,y_pt:20,width_pt:4,height_pt:10},{unicode:65,x_pt:64,y_pt:20,width_pt:4,height_pt:10},{unicode:55296},{unicode:128512},{unicode:1114112}]");
        auto selected=engine.globalObject().property("selectedText").call({chars,0,5,engine.evaluate("[1]")});QVERIFY(!selected.isError());
        QString expected(QChar(0));expected+="A";expected+=QString::fromUtf8("😀");QCOMPARE(selected.toString(),expected);
        auto hit=engine.globalObject().property("nearestCharacter").call({chars,10,20,engine.evaluate("[1]")});QVERIFY(!hit.isError());QVERIFY(hit.toInt()!=1);
        const auto quads=engine.globalObject().property("quads").call({chars,0,5,engine.evaluate("[1]")}).toVariant().toList();QVERIFY(!quads.isEmpty());for(const auto &q:quads)QVERIFY(q.toMap().value("x").toDouble()>=60);
    }

void ReaderChecks::snapshotRastersIncludePdfAnnotationsWithoutATextureOverlay() {
        ReaderController original;original.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/annotated.pdf"));QTRY_COMPARE_WITH_TIMEOUT(original.pageCount(),2,10000);QTRY_COMPARE_WITH_TIMEOUT(original.pendingCommands(),0,10000);QString error;const auto source=NativeRasterSource::prepare(original.documentHandle(),false,&error);QVERIFY2(source,qPrintable(error));ReaderController frozen;QVERIFY(frozen.openSnapshot(source,original.fileUrl(),"Synthetic snapshot"));QTRY_COMPARE_WITH_TIMEOUT(frozen.pageCount(),2,10000);frozen.requestPage(0,1);QTRY_VERIFY_WITH_TIMEOUT(!frozen.cachedPage(0,1).isNull(),10000);const auto page=frozen.pages().first().toMap();const QRectF region(0,0,page.value("width").toDouble(),page.value("height").toDouble());const auto marked=source->crop(0,region,1,true,false,&error),bare=source->crop(0,region,1,false,false,&error);QVERIFY2(error.isEmpty(),qPrintable(error));QCOMPARE(frozen.cachedPage(0,1),marked);QVERIFY(marked!=bare);
    }

void ReaderChecks::pdfPreviewFreezesTheWorkingRevisionAndKeepsTilesAndTextAfterSave() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/snapshot.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/numeric-citations.pdf",path));
        WorkspaceController workspace;QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);workspace.openFile(QUrl::fromLocalFile(path));auto *reader=workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),2,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        reader->submit("page_stage",{{"operation",QVariantMap{{"InsertBlank",QVariantMap{{"index",0}}}}}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QCOMPARE(reader->pageCount(),3);reader->submit("citations",{{"page",1}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);const auto citations=reader->data().value("citations").toList();QVERIFY(!citations.isEmpty());const auto hit=citations.first().toMap();auto *preview=workspace.preview();preview->openAt(reader,1,hit.value("x_pt").toDouble()+hit.value("width_pt").toDouble()/2,hit.value("y_pt").toDouble()+hit.value("height_pt").toDouble()/2,320,200,1);QTRY_VERIFY_WITH_TIMEOUT(preview->visible(),10000);const auto target=preview->model();preview->openWindow();
        QPointer<QQuickWindow> auxiliary=window->findChild<QQuickWindow *>("pdfPreviewWindow");QVERIFY(auxiliary);QTRY_VERIFY(auxiliary->isVisible());QCOMPARE(auxiliary->transientParent(),window);QCOMPARE(auxiliary->type(),Qt::Dialog);QVERIFY(auxiliary->minimumWidth()<auxiliary->maximumWidth());QVERIFY(!preview->visible());
        auto *frozen=qobject_cast<ReaderController *>(auxiliary->property("previewReader").value<QObject *>());QVERIFY(frozen);QVERIFY(frozen->snapshotReadOnly());QVERIFY(!frozen->documentHandle());QTRY_COMPARE_WITH_TIMEOUT(frozen->pageCount(),3,10000);QTRY_COMPARE_WITH_TIMEOUT(frozen->pendingCommands(),0,10000);QTRY_COMPARE(auxiliary->property("page").toInt(),target.value("page").toInt());
        auto *pdf=visualItem(auxiliary->contentItem(),"pdfPreviewPage");auto *view=visualItem(auxiliary->contentItem(),"pdfPreviewViewport");QVERIFY(pdf && view);QTRY_VERIFY_WITH_TIMEOUT(pdf->property("texturesReady").toBool(),10000);QTRY_VERIFY(qAbs(view->property("contentY").toDouble()-qBound(0.0,pdf->y()+target.value("region").toMap().value("y_pt").toDouble()*readerSurfaceForTest(auxiliary)->property("zoom").toDouble()-16,qMax(0.0,view->property("contentHeight").toDouble()-view->height())))<2);
        const auto evidence=qEnvironmentVariable("LYRA_READER_PDF_PREVIEW_SNAPSHOT");if(!evidence.isEmpty()){QTest::qWait(100);QVERIFY(auxiliary->grabWindow().save(evidence));}
        reader->submit("page_stage",{{"operation",QVariantMap{{"InsertBlank",QVariantMap{{"index",0}}}}}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QCOMPARE(reader->pageCount(),4);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"saveDocument",Q_ARG(QVariant,false)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));QCOMPARE(frozen->pageCount(),3);
        frozen->requestText(target.value("page").toInt());QTRY_COMPARE_WITH_TIMEOUT(frozen->pendingCommands(),0,10000);const auto snapshotText=frozen->textPages().value(QString::number(target.value("page").toInt())).toMap().value("text").toString();QVERIFY(!snapshotText.trimmed().isEmpty());
        QFile saved(path);QVERIFY(saved.open(QIODevice::ReadOnly));const auto bytes=saved.readAll();saved.close();frozen->submit("document_discard");QTRY_VERIFY(!frozen->error().isEmpty());QVERIFY(frozen->error().contains("read-only"));QVERIFY(saved.open(QIODevice::ReadOnly));QCOMPARE(saved.readAll(),bytes);saved.close();frozen->dismissError();
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(auxiliary),"changeZoom",Q_ARG(QVariant,4.0),Q_ARG(QVariant,200),Q_ARG(QVariant,200)));QTRY_VERIFY_WITH_TIMEOUT(pdf->property("refined").toBool() && pdf->property("loadedTileCount").toInt()>0 && pdf->property("texturesReady").toBool(),15000);QVERIFY(QMetaObject::invokeMethod(auxiliary,"readText"));QTRY_VERIFY(!visualItem(auxiliary->contentItem(),"pdfPreviewText")->property("text").toString().isEmpty());
        // QQuickTextEdit exposes CRLF paragraphs as LF; the controller and explicit page copy
        // retain the exact engine string rather than changing the frozen text in place.
        QCOMPARE(visualItem(auxiliary->contentItem(),"pdfPreviewText")->property("text").toString(),QString(snapshotText).replace("\r\n","\n"));QCOMPARE(frozen->textPages().value(QString::number(target.value("page").toInt())).toMap().value("text").toString(),snapshotText);
        if(QGuiApplication::platformName()=="offscreen"){QVERIFY(QMetaObject::invokeMethod(auxiliary,"copyPageText"));QCOMPARE(QGuiApplication::clipboard()->text(),snapshotText);}

        workspace.newTab();QPointer<ReaderController> closedTab=reader;workspace.closeTab(0);QTRY_VERIFY_WITH_TIMEOUT(closedTab.isNull(),10000);QVERIFY(auxiliary->isVisible());QCOMPARE(frozen->pageCount(),3);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(auxiliary),"navigate",Q_ARG(QVariant,0),Q_ARG(QVariant,0)));QTRY_COMPARE(auxiliary->property("page").toInt(),0);QTRY_VERIFY_WITH_TIMEOUT(frozen->textPages().contains("0"),10000);std::weak_ptr<NativeRasterSource> lifetime=frozen->renderSource();window->hide();QTRY_VERIFY_WITH_TIMEOUT(auxiliary.isNull(),10000);QTRY_VERIFY_WITH_TIMEOUT(lifetime.expired(),10000);
    }

void ReaderChecks::pdfPreviewWheelZoomKeepsTheScrolledPoint() {
        NativeCorpus::Viewer readerView;auto *window=readerView.window;QVERIFY(window);
        readerView.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/numeric-citations.pdf"));
        auto *reader=readerView.workspace.activeReader();
        QTRY_VERIFY(reader->pageCount()==2 && !reader->loading() && !reader->pendingCommands());
        QVERIFY(settleReaderViewport(window));reader->submit("citations",{{"page",0}});
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        const auto citations=reader->data().value("citations").toList();QVERIFY(!citations.isEmpty());
        const auto hit=citations.first().toMap();auto *preview=readerView.workspace.preview();
        preview->openAt(reader,0,hit.value("x_pt").toDouble()+hit.value("width_pt").toDouble()/2,
                        hit.value("y_pt").toDouble()+hit.value("height_pt").toDouble()/2,320,200,1);
        QTRY_VERIFY_WITH_TIMEOUT(preview->visible(),10000);preview->openWindow();
        QPointer<QQuickWindow> auxiliary=window->findChild<QQuickWindow *>("pdfPreviewWindow");QVERIFY(auxiliary);
        QTRY_VERIFY(auxiliary->isVisible());QTest::qWait(100);
        auto *pdf=visualItem(auxiliary->contentItem(),"pdfPreviewPage");
        auto *viewport=visualItem(auxiliary->contentItem(),"pdfPreviewViewport");QVERIFY(pdf && viewport);
        readerSurfaceForTest(auxiliary)->setProperty("fitting",false);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(auxiliary),"changeZoom",Q_ARG(QVariant,3.),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));
        QTest::qWait(100);viewport->setProperty("contentX",300.);viewport->setProperty("contentY",700.);
        const QPointF anchor(viewport->width()/2,viewport->height()/2);
        const auto original=pdf->mapFromItem(viewport,anchor)/readerSurfaceForTest(auxiliary)->property("zoom").toDouble();
        const auto point=viewport->mapToScene(anchor);
        QWheelEvent event(point,auxiliary->mapToGlobal(point.toPoint()),{},QPoint(0,120),
                          Qt::NoButton,Qt::ControlModifier,Qt::NoScrollPhase,false);
        QGuiApplication::sendEvent(auxiliary,&event);
        QTRY_VERIFY(readerSurfaceForTest(auxiliary)->property("zoom").toDouble()>3.);QTest::qWait(100);
        const auto actual=pdf->mapFromItem(viewport,anchor)/readerSurfaceForTest(auxiliary)->property("zoom").toDouble();
        QVERIFY2(QLineF(original,actual).length()<.5,qPrintable(QString("Preview wheel anchor drift: %1 pt").arg(QLineF(original,actual).length())));

        // Multiple wheel ticks may reach the window before the next event loop turn.
        for(int i=0;i<3;++i) {
            const auto previous=auxiliary->property("zoom").toDouble();
            QWheelEvent tick(point,auxiliary->mapToGlobal(point.toPoint()),{},QPoint(0,120),
                             Qt::NoButton,Qt::ControlModifier,Qt::NoScrollPhase,false);
            tick.setTimestamp(event.timestamp()+i+1);
            QGuiApplication::sendEvent(auxiliary,&tick);
            QVERIFY(auxiliary->property("zoom").toDouble()>previous);
        }
        const auto drift=[&] {
            const auto after=pdf->mapFromItem(viewport,anchor)/auxiliary->property("zoom").toDouble();
            return QLineF(original,after).length();
        };
        QTRY_VERIFY2_WITH_TIMEOUT(drift()<.5,qPrintable(QString("Preview burst drift: %1 pt").arg(drift())),1500);

        // Navigation, zoom and a precise scroll must compose in input order.
        constexpr double destination=180.;
        QVERIFY(QMetaObject::invokeMethod(auxiliary,"navigate",Q_ARG(QVariant,0),Q_ARG(QVariant,destination)));
        QVERIFY(QMetaObject::invokeMethod(auxiliary,"changeZoom",Q_ARG(QVariant,4.),Q_ARG(QVariant,16),Q_ARG(QVariant,16)));
        QWheelEvent scroll(point,auxiliary->mapToGlobal(point.toPoint()),QPoint(0,-23),QPoint(),
                           Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
        scroll.setTimestamp(event.timestamp()+4);
        QGuiApplication::sendEvent(auxiliary,&scroll);
        QCoreApplication::processEvents();
        QCOMPARE(auxiliary->property("page").toInt(),0);
        const auto destinationY=pdf->mapToItem(viewport,QPointF(0,destination*4.)).y();
        QVERIFY2(qAbs(destinationY-(16.-23.))<.5,qPrintable(QString("Preview scroll landed at %1").arg(destinationY)));
        QVERIFY(auxiliary->close());QTRY_VERIFY(auxiliary.isNull());
    }

void ReaderChecks::independentPdfPreviewsKeepOwnersDarkNarrowLayoutAndClosePendingReads() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/auxiliary-lifetime.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/numeric-citations.pdf",path));
        WorkspaceController workspace;QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);workspace.openFile(QUrl::fromLocalFile(path));auto *reader=workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),2,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        reader->submit("citations",{{"page",0}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);const auto hits=reader->data().value("citations").toList();QVERIFY(!hits.isEmpty());const auto hit=hits.first().toMap();auto *preview=workspace.preview();QList<QPointer<QQuickWindow>> children;
        for(int i=0;i<2;++i){preview->openAt(reader,0,hit.value("x_pt").toDouble()+hit.value("width_pt").toDouble()/2,hit.value("y_pt").toDouble()+hit.value("height_pt").toDouble()/2,320,200,1);QTRY_VERIFY_WITH_TIMEOUT(preview->visible(),10000);preview->openWindow();QQuickWindow *created=nullptr;for(auto *candidate:window->findChildren<QQuickWindow *>("pdfPreviewWindow"))if(!children.contains(candidate))created=candidate;QVERIFY(created);children.append(created);QTRY_VERIFY(created->isVisible());QCOMPARE(created->transientParent(),window);auto *snapshot=qobject_cast<ReaderController *>(created->property("previewReader").value<QObject *>());QVERIFY(snapshot);QTRY_COMPARE_WITH_TIMEOUT(snapshot->pageCount(),2,10000);}
        readerSurfaceForTest(window)->setProperty("appearance","dark");children[0]->resize(360,400);QTRY_COMPARE(children[0]->color(),window->color());auto *more=visualItem(children[0]->contentItem(),"previewMoreButton");QVERIFY(more);QTRY_VERIFY(more->isVisible());QTRY_VERIFY_WITH_TIMEOUT(more->mapRectToScene(QRectF(0,0,more->width(),more->height())).left()>=0 && more->mapRectToScene(QRectF(0,0,more->width(),more->height())).right()<=children[0]->width(),10000);auto *pdf=visualItem(children[0]->contentItem(),"pdfPreviewPage");QVERIFY(pdf);QTRY_VERIFY_WITH_TIMEOUT(pdf->property("texturesReady").toBool(),10000);
        const auto evidence=qEnvironmentVariable("LYRA_READER_PDF_PREVIEW_DARK_SNAPSHOT");if(!evidence.isEmpty()){QTest::qWait(100);QVERIFY(children[0]->grabWindow().save(evidence));}
        QVERIFY(children[0]->close());QTRY_VERIFY_WITH_TIMEOUT(children[0].isNull(),10000);QVERIFY(children[1]->isVisible());
        auto *snapshot=qobject_cast<ReaderController *>(children[1]->property("previewReader").value<QObject *>());QVERIFY(snapshot);std::weak_ptr<NativeRasterSource> lifetime=snapshot->renderSource();snapshot->requestText(0);QVERIFY(snapshot->pendingCommands()>0);window->hide();QTRY_VERIFY_WITH_TIMEOUT(children[1].isNull(),10000);
        // The main reader intentionally owns the same immutable source. Closing its
        // children releases their leases; reopening the last owner must release the source.
        QCOMPARE(lifetime.lock(),reader->renderSource());reader->openFile(reader->fileUrl());
        QTRY_VERIFY_WITH_TIMEOUT(!reader->loading() && reader->pageCount()==2 && reader->pendingCommands()==0,10000);
        QTRY_VERIFY_WITH_TIMEOUT(lifetime.expired(),10000);
    }

void ReaderChecks::aTabMovesIntoAnExistingWindowAndKeepsItsReadersDraftsAndViewStates() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());ReaderWindowFactory windows;QPointer<QQuickWindow> source(windows.createWindow());auto *target=windows.createWindow();QVERIFY(source && target);
        auto *origin=readerSurfaceForTest(source)->property("session").value<WorkspaceController *>(),*destination=readerSurfaceForTest(target)->property("session").value<WorkspaceController *>();
        QList<ReaderController *> old;
        for(const auto &name:{"retained-draft","retained-view"}){const auto path=scratch.filePath(QString(name)+".pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));destination->openFile(QUrl::fromLocalFile(path));old.append(destination->activeReader());QTRY_VERIFY_WITH_TIMEOUT(old.last()->pageCount()==1 && !old.last()->loading() && !old.last()->pendingCommands(),10000);}
        old.first()->setEditDraft("forms",QVariantMap{{"synthetic","Retain inactive draft"}});old.last()->setAiInput("question","Keep target draft");QVERIFY(settleReaderViewport(target));readerSurfaceForTest(target)->setProperty("fitting",false);readerSurfaceForTest(target)->setProperty("zoom",.85);QVERIFY(settleReaderViewport(target));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(target),"saveReadingPosition"));const auto priorView=destination->viewState(old.last()),priorAi=old.last()->aiState();
        const auto path=scratch.filePath("incoming.pdf");QVERIFY(QFile::copy(QCoreApplication::applicationDirPath()+"/fixtures/qt-nine-pages.pdf",path));origin->openFile(QUrl::fromLocalFile(path));auto *reader=origin->activeReader();QTRY_VERIFY_WITH_TIMEOUT(reader->pageCount()==9 && !reader->loading() && !reader->pendingCommands(),10000);QVERIFY(settleReaderViewport(source));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(source),"navigate",Q_ARG(QVariant,5),Q_ARG(QVariant,80)));QVERIFY(settleReaderViewport(source));readerSurfaceForTest(source)->setProperty("selectedPages",QVariantList{1,5});readerSurfaceForTest(source)->setProperty("pageSelectionAnchor",5);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(source),"saveReadingPosition"));const auto incomingView=origin->viewState(reader);const auto handle=reader->documentHandle();const auto generation=reader->documentGeneration();QSignalSpy reset(reader,&ReaderController::documentReset);
        origin->moveActiveTabToWindow(destination->windowTransferId(),reader,generation);QCOMPARE(destination->tabs().size(),3);QCOMPARE(destination->activeReader(),reader);QCOMPARE(reader->parent(),destination);QCOMPARE(reader->documentHandle(),handle);QCOMPARE(reader->documentGeneration(),generation);QCOMPARE(reset.count(),0);
        QCOMPARE(destination->tabs()[0].toMap().value("reader").value<ReaderController *>(),old.first());QCOMPARE(destination->tabs()[1].toMap().value("reader").value<ReaderController *>(),old.last());QCOMPARE(old.first()->editDrafts().value("forms").toMap().value("synthetic").toString(),QString("Retain inactive draft"));QCOMPARE(old.last()->aiState(),priorAi);QCOMPARE(destination->viewState(old.last()),priorView);
        QTRY_VERIFY_WITH_TIMEOUT(source.isNull(),10000);QVERIFY(target->isVisible());QVERIFY(settleReaderViewport(target));QCOMPARE(readerSurfaceForTest(target)->property("selectedPages").toList(),QVariantList({1,5}));QCOMPARE(readerSurfaceForTest(target)->property("pageSelectionAnchor").toInt(),5);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(target),"saveReadingPosition"));QCOMPARE(destination->viewState(reader).value("viewportAnchor").toMap().value("page"),incomingView.value("viewportAnchor").toMap().value("page"));
        destination->selectTab(1);QVERIFY(settleReaderViewport(target));QVERIFY(std::abs(readerSurfaceForTest(target)->property("zoom").toDouble()-.85)<1e-9);QCOMPARE(destination->activeReader(),old.last());
    }

void ReaderChecks::existingTargetsRejectActiveDraftsAndAliasesWithoutChangingEitherOwner() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto sourcePath=scratch.filePath("source.pdf"),targetPath=scratch.filePath("target.pdf"),alias=scratch.filePath("alias.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",sourcePath));QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",targetPath));QVERIFY(QFile::link(sourcePath,alias));
        ReaderWindowFactory windows;auto *source=windows.createWindow(),*target=windows.createWindow();QVERIFY(source && target);auto *origin=readerSurfaceForTest(source)->property("session").value<WorkspaceController *>(),*destination=readerSurfaceForTest(target)->property("session").value<WorkspaceController *>();origin->openFile(QUrl::fromLocalFile(sourcePath));destination->openFile(QUrl::fromLocalFile(targetPath));auto *reader=origin->activeReader(),*other=destination->activeReader();QTRY_VERIFY_WITH_TIMEOUT(reader->pageCount()==1 && other->pageCount()==3 && !reader->pendingCommands() && !other->pendingCommands(),10000);QVERIFY(settleReaderViewport(source));QVERIFY(settleReaderViewport(target));QSignalSpy sourceAbout(origin,&WorkspaceController::activeReaderAboutToChange),targetAbout(destination,&WorkspaceController::activeReaderAboutToChange);
        other->setEditDraft("forms",QVariantMap{{"synthetic","Preserved"}});QVERIFY(!origin->transferActiveTabTo(destination).isEmpty());QCOMPARE(sourceAbout.count(),0);QCOMPARE(targetAbout.count(),0);QCOMPARE(reader->parent(),origin);QCOMPARE(destination->activeReader(),other);QCOMPARE(other->editDrafts().value("forms").toMap().value("synthetic").toString(),QString("Preserved"));other->setEditDraft("forms",{});
        destination->openFile(QUrl::fromLocalFile(alias));QTRY_VERIFY_WITH_TIMEOUT(destination->activeReader()->pageCount()==1 && !destination->activeReader()->pendingCommands(),10000);QVERIFY(settleReaderViewport(target));const auto tabs=destination->tabs();QVERIFY(origin->transferActiveTabTo(destination).contains("already has"));QCOMPARE(destination->tabs(),tabs);QCOMPARE(reader->parent(),origin);QVERIFY(source->isVisible());
    }

void ReaderChecks::existingTargetReentrancyRechecksItsDocumentDraftsAndLifetime_data() {
        QTest::addColumn<QString>("change");for(const auto &change:{"draft","reopen","destroy","vault-intent"})QTest::newRow(change)<<QString(change);
    }

void ReaderChecks::existingTargetReentrancyRechecksItsDocumentDraftsAndLifetime() {
        QFETCH(QString,change);QTemporaryDir scratch;QVERIFY(scratch.isValid());ReaderWindowFactory windows;auto *source=windows.createWindow();QPointer<QQuickWindow> target(windows.createWindow());QVERIFY(source && target);auto *origin=readerSurfaceForTest(source)->property("session").value<WorkspaceController *>();QPointer<WorkspaceController> destination(readerSurfaceForTest(target)->property("session").value<WorkspaceController *>());
        for(const auto &name:{"source","target"}){const auto path=scratch.filePath(QString(name)+".pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));(QByteArray(name)=="source"?origin:destination.data())->openFile(QUrl::fromLocalFile(path));}
        auto *reader=origin->activeReader();QTRY_VERIFY_WITH_TIMEOUT(reader->pageCount()==1 && !reader->pendingCommands() && destination->activeReader()->pageCount()==1 && !destination->activeReader()->pendingCommands(),10000);QVERIFY(settleReaderViewport(source));QVERIFY(settleReaderViewport(target));auto *old=destination->activeReader();const auto connection=connect(destination,&WorkspaceController::activeReaderAboutToChange,this,[&]{if(change=="draft")old->setEditDraft("content",QVariantMap{{"synthetic","Late target draft"}});else if(change=="reopen")old->openFile(old->fileUrl());else if(change=="destroy")delete qmlEngine(target);else readerSurfaceForTest(target)->setProperty("pendingAiReader",QVariant::fromValue(old));});
        const auto error=origin->transferActiveTabTo(destination);QObject::disconnect(connection);QVERIFY(!error.isEmpty());QCOMPARE(origin->activeReader(),reader);QCOMPARE(reader->parent(),origin);QVERIFY(source->isVisible());if(change=="destroy")QVERIFY(!destination && !target);else{QCOMPARE(destination->activeReader(),old);QCOMPARE(destination->tabs().size(),1);if(change=="draft")QCOMPARE(old->editDrafts().value("content").toMap().value("synthetic").toString(),QString("Late target draft"));}
    }

void ReaderChecks::incomingTabsKeepExplicitBlankTabsAndRejectStaleMenuIntent() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());ReaderWindowFactory windows;auto *source=windows.createWindow(),*target=windows.createWindow();QVERIFY(source && target);auto *origin=readerSurfaceForTest(source)->property("session").value<WorkspaceController *>(),*destination=readerSurfaceForTest(target)->property("session").value<WorkspaceController *>();
        const auto sourcePath=scratch.filePath("source.pdf"),targetPath=scratch.filePath("target.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",sourcePath));QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",targetPath));origin->openFile(QUrl::fromLocalFile(sourcePath));destination->openFile(QUrl::fromLocalFile(targetPath));auto *reader=origin->activeReader(),*old=destination->activeReader();QTRY_VERIFY_WITH_TIMEOUT(reader->pageCount()==1 && old->pageCount()==3 && !reader->pendingCommands() && !old->pendingCommands(),10000);QVERIFY(settleReaderViewport(source));destination->newTab();auto *blank=destination->activeReader();QCOMPARE(destination->tabs().size(),2);
        const auto generation=reader->documentGeneration();QSignalSpy failure(origin,&WorkspaceController::tabTransferFailed);origin->newTab();origin->moveActiveTabToWindow(destination->windowTransferId(),reader,generation);QCOMPARE(failure.count(),1);QCOMPARE(reader->parent(),origin);origin->selectTab(0);QVERIFY(settleReaderViewport(source));origin->moveActiveTabToWindow(QString{},reader,generation);QCOMPARE(failure.count(),2);QCOMPARE(reader->parent(),origin);
        QCOMPARE(origin->transferActiveTabTo(destination),QString{});QCOMPARE(destination->tabs().size(),3);QCOMPARE(destination->tabs()[0].toMap().value("reader").value<ReaderController *>(),old);QCOMPARE(destination->tabs()[1].toMap().value("reader").value<ReaderController *>(),blank);QCOMPARE(destination->activeReader(),reader);QCOMPARE(blank->parent(),destination);
    }

static bool openTransferTabMenu(QQuickWindow *window) {
    auto *tab=visualItem(window->contentItem(),"readerTab0");
    return tab && QMetaObject::invokeMethod(tab,"openContext",Q_ARG(QVariant,tab->boundingRect().center()));
}

void ReaderChecks::windowTransferMenuListsLiveOwnersAndUsesPlainTextLabels() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());ReaderWindowFactory windows;auto *source=windows.createWindow();QPointer<QQuickWindow> target(windows.createWindow());QVERIFY(source && target);auto *origin=readerSurfaceForTest(source)->property("session").value<WorkspaceController *>();auto *destination=readerSurfaceForTest(target)->property("session").value<WorkspaceController *>();
        const auto path=scratch.filePath("source.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));origin->openFile(QUrl::fromLocalFile(path));auto *reader=origin->activeReader();QTRY_VERIFY_WITH_TIMEOUT(reader->pageCount()==1 && !reader->pendingCommands(),10000);QVERIFY(settleReaderViewport(source));const auto list=origin->tabTransferTargets();QCOMPARE(list.size(),1);QCOMPARE(list.first().toMap().value("windowId").toString(),destination->windowTransferId());
        auto *tabMenu=source->findChild<QObject *>("tabContextMenu");QVERIFY(tabMenu);QVERIFY(openTransferTabMenu(source));QTRY_VERIFY(tabMenu->property("visible").toBool());auto *menu=source->findChild<QObject *>("moveTabToWindowMenu");QVERIFY(menu);QVERIFY(QMetaObject::invokeMethod(menu,"open"));QTRY_VERIFY(menu->property("visible").toBool());QTRY_VERIFY(!source->findChildren<QObject *>("moveTabDestination").isEmpty());auto items=source->findChildren<QObject *>("moveTabDestination");auto *entry=items.first();auto *label=entry->property("contentItem").value<QQuickItem *>();QVERIFY(label);QCOMPARE(label->property("textFormat").toInt(),int(Qt::PlainText));
        QVERIFY(target->close());QTRY_VERIFY(target.isNull());QSignalSpy failure(origin,&WorkspaceController::tabTransferFailed);QVERIFY(QMetaObject::invokeMethod(entry,"triggered"));QCOMPARE(failure.count(),1);QCOMPARE(origin->activeReader(),reader);QCOMPARE(reader->parent(),origin);QVERIFY(source->isVisible());QCOMPARE(origin->tabTransferTargets().size(),0);
    }

void ReaderChecks::blankTargetsKeepAiDraftsAndRejectLateInput_data() {
        QTest::addColumn<bool>("late");QTest::newRow("existing-input")<<false;QTest::newRow("late-input")<<true;
    }

void ReaderChecks::blankTargetsKeepAiDraftsAndRejectLateInput() {
        QFETCH(bool,late);QTemporaryDir scratch;QVERIFY(scratch.isValid());ReaderWindowFactory windows;auto *source=windows.createWindow(),*target=windows.createWindow();QVERIFY(source && target);
        auto *origin=readerSurfaceForTest(source)->property("session").value<WorkspaceController *>(),*destination=readerSurfaceForTest(target)->property("session").value<WorkspaceController *>();auto *blank=destination->activeReader();
        const auto path=scratch.filePath("incoming.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));origin->openFile(QUrl::fromLocalFile(path));auto *reader=origin->activeReader();QTRY_VERIFY_WITH_TIMEOUT(reader->pageCount()==1 && !reader->pendingCommands(),10000);QVERIFY(settleReaderViewport(source));
        if(late)connect(destination,&WorkspaceController::activeReaderAboutToChange,this,[blank]{blank->setAiInput("question","Keep the blank tab input");});else blank->setAiInput("question","Keep the blank tab input");
        const auto error=origin->transferActiveTabTo(destination);QCOMPARE(error.isEmpty(),!late);QCOMPARE(blank->aiState().value("input").toMap().value("question").toString(),QString("Keep the blank tab input"));QCOMPARE(blank->parent(),destination);
        if(late){QCOMPARE(origin->activeReader(),reader);QCOMPARE(reader->parent(),origin);QCOMPARE(destination->tabs().size(),1);QCOMPARE(destination->activeReader(),blank);}
        else{QCOMPARE(destination->tabs().size(),2);QCOMPARE(destination->tabs()[0].toMap().value("reader").value<ReaderController *>(),blank);QCOMPARE(destination->activeReader(),reader);}
    }

void ReaderChecks::existingWindowMenuCommitsTheSelectedOwnerWithoutCreatingAThirdWindow() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());ReaderWindowFactory windows;QList<QPointer<QQuickWindow>> created;
        connect(&windows,&ReaderWindowFactory::windowCreated,this,[&](QQuickWindow *window){created.append(window);});
        QPointer<QQuickWindow> source(windows.createWindow());auto *target=windows.createWindow();QVERIFY(source && target);
        auto *origin=readerSurfaceForTest(source)->property("session").value<WorkspaceController *>(),*destination=readerSurfaceForTest(target)->property("session").value<WorkspaceController *>();
        for(const auto &name:{"incoming","retained"}){const auto path=scratch.filePath(QString(name)+".pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));(QByteArray(name)=="incoming"?origin:destination)->openFile(QUrl::fromLocalFile(path));}
        auto *reader=origin->activeReader(),*old=destination->activeReader();QTRY_VERIFY_WITH_TIMEOUT(reader->pageCount()==1 && old->pageCount()==1 && !reader->pendingCommands() && !old->pendingCommands(),10000);QVERIFY(settleReaderViewport(source));QVERIFY(settleReaderViewport(target));
        auto *tabMenu=source->findChild<QObject *>("tabContextMenu"),*menu=source->findChild<QObject *>("moveTabToWindowMenu");QVERIFY(tabMenu && menu);
        QVERIFY(openTransferTabMenu(source));QTRY_VERIFY(tabMenu->property("visible").toBool());QVERIFY(QMetaObject::invokeMethod(menu,"open"));QTRY_VERIFY(menu->property("visible").toBool());QTRY_VERIFY(!source->findChildren<QObject *>("moveTabDestination").isEmpty());
        auto *entry=source->findChildren<QObject *>("moveTabDestination").first();QVERIFY(QMetaObject::invokeMethod(entry,"triggered"));QTRY_VERIFY_WITH_TIMEOUT(source.isNull(),10000);
        QCOMPARE(created.size(),2);QVERIFY(target->isVisible());QCOMPARE(destination->tabs().size(),2);QCOMPARE(destination->activeReader(),reader);QCOMPARE(reader->parent(),destination);QCOMPARE(destination->tabs()[0].toMap().value("reader").value<ReaderController *>(),old);
    }

void ReaderChecks::longDestinationLabelsKeepTheirWindowNumberAndCompleteDescription_data() {
        QTest::addColumn<QString>("theme");QTest::newRow("light")<<QString("light");QTest::newRow("dark")<<QString("dark");
    }

void ReaderChecks::longDestinationLabelsKeepTheirWindowNumberAndCompleteDescription() {
        QFETCH(QString,theme);QTemporaryDir scratch;QVERIFY(scratch.isValid());ReaderWindowFactory windows;
        const auto name=QString("identical-")+QString(80,QLatin1Char('w'))+".pdf";
        for(const auto &folder:{"first-target","second-target"}){QVERIFY(QDir(scratch.path()).mkdir(folder));const auto file=scratch.filePath(QString(folder)+"/"+name);QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",file));auto *target=windows.createWindow();QVERIFY(target);auto *owner=readerSurfaceForTest(target)->property("session").value<WorkspaceController *>();owner->openFile(QUrl::fromLocalFile(file));QTRY_VERIFY_WITH_TIMEOUT(owner->activeReader()->pageCount()==1 && !owner->activeReader()->pendingCommands(),10000);}
        // Map the window whose menus will open last so a compositor does not
        // have to honor an activation request to switch back from the targets.
        auto *source=windows.createWindow();QVERIFY(source);readerSurfaceForTest(source)->setProperty("appearance",theme);source->resize(700,600);auto *origin=readerSurfaceForTest(source)->property("session").value<WorkspaceController *>();
        const auto incoming=scratch.filePath("incoming.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",incoming));origin->openFile(QUrl::fromLocalFile(incoming));QTRY_VERIFY_WITH_TIMEOUT(origin->activeReader()->pageCount()==1 && !origin->activeReader()->pendingCommands(),10000);QVERIFY(settleReaderViewport(source));
        const auto targets=origin->tabTransferTargets();QCOMPARE(targets.size(),2);QVERIFY(targets[0].toMap().value("windowId")!=targets[1].toMap().value("windowId"));
        for(const auto &target:targets){const auto label=target.toMap().value("title").toString();QVERIFY2(label.startsWith("Window "),qPrintable(label));QVERIFY(label.contains(name));QVERIFY(label.contains("-target"));}
        const bool native=QGuiApplication::platformName()!=QStringLiteral("offscreen");
        // A visible, focused window can keep the native menus open while inspected.
        if(native)qInfo()<<"Native compositor focus preflight";
        source->requestActivate();QTRY_VERIFY_WITH_TIMEOUT(QGuiApplication::focusWindow()==source,native ? 30000 : 5000);
        auto *tabMenu=source->findChild<QObject *>("tabContextMenu"),*menu=source->findChild<QObject *>("moveTabToWindowMenu");QVERIFY(tabMenu && menu);QVERIFY(openTransferTabMenu(source));QTRY_VERIFY(tabMenu->property("visible").toBool());QVERIFY(QMetaObject::invokeMethod(menu,"open"));QTRY_VERIFY(menu->property("visible").toBool());QTRY_COMPARE(source->findChildren<QObject *>("moveTabDestination").size(),2);
        for(auto *entry:source->findChildren<QObject *>("moveTabDestination")){auto *label=entry->property("contentItem").value<QQuickItem *>();QVERIFY(label);QCOMPARE(label->property("textFormat").toInt(),int(Qt::PlainText));QCOMPARE(label->property("elide").toInt(),int(Qt::ElideMiddle));QTRY_VERIFY(label->property("truncated").toBool());QCOMPARE(entry->property("destinationDescription").toString(),entry->property("text").toString()+"\n1 tab");}
        QVERIFY(menu->property("width").toDouble()<=source->width()-20);QTest::qWait(30);const auto shot=qEnvironmentVariable("LYRA_READER_DESTINATION_MENU_SNAPSHOT");if(!shot.isEmpty())QVERIFY(source->grabWindow().save(shot+"-"+theme+".png"));
    }

void ReaderChecks::renderTraceRecordsWorkCountsWithoutSchedulingReaderRasters() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("work-counts.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        ReaderWindowFactory windows;QPointer<QQuickWindow> window(windows.createWindow());QVERIFY(window);auto *workspace=readerSurfaceForTest(window)->property("session").value<WorkspaceController *>();workspace->openFile(QUrl::fromLocalFile(path));auto *reader=workspace->activeReader();
        QTRY_VERIFY(reader->pageCount()==1 && !reader->pendingCommands());QVERIFY(settleReaderViewport(window));QVERIFY(settleRasterWork(reader));
        QTRY_VERIFY(RasterJobs::statistics().value("queued").toInt()==0 && RasterJobs::statistics().value("running").toInt()==0);
        const auto completed=reader->completedRasters();const auto globalCompleted=RasterJobs::statistics().value("completed").toLongLong();
        auto held=std::make_unique<HeldRasterAdmission>();QVERIFY(held->ticket);TraceCapture capture;QVERIFY(RenderTrace::Window::attach(window,capture.sink));window->update();
        QTRY_VERIFY_WITH_TIMEOUT(capture.has(0,[](const QJsonObject &r){if(r.value("kind")!="content" || !r.value("work").isObject())return false;const auto w=r.value("work").toObject();return w.value("raster_queued").toInt()>=1 && w.value("interactive_queued").toInt()>=1 && w.value("maximum_running").toInt()==RasterJobs::maximumRunning && w.value("maximum_queued").toInt()==RasterJobs::maximumQueued && w.value("reader_pending_rasters").toInt(-1)==0 && w.value("reader_pending_commands").toInt(-1)==0 && w.value("sample_time").toDouble()>0 && w.value("sample_time").toDouble()<=r.value("time").toDouble();}),3000);
        QCOMPARE(reader->completedRasters(),completed);QTest::qWait(20);held.reset();const auto mark=capture.mark();window->update();
        QTRY_VERIFY_WITH_TIMEOUT(capture.has(mark,[&](const QJsonObject &r){if(r.value("kind")!="content")return false;const auto w=r.value("work").toObject();const auto last=w.value("last_worker").toObject();return r.value("surface").toObject().value("scene_sync_on_gui_thread").isBool() && !w.isEmpty() && w.value("raster_queued").toInt(-1)==0 && w.value("raster_running").toInt(-1)==0 && w.value("raster_completed").toInteger()>=globalCompleted+1 && last.value("completion_ordinal").toInteger()==w.value("raster_completed").toInteger() && last.value("interactive").toBool() && !last.value("cancelled").toBool(true) && last.value("started_time").toDouble()-last.value("queued_time").toDouble()>=.005 && last.value("finished_time").toDouble()>=last.value("started_time").toDouble() && last.value("finished_time").toDouble()<=w.value("sample_time").toDouble();}),3000);
        QCOMPARE(reader->completedRasters(),completed);QVERIFY(window->close());QTRY_VERIFY(window.isNull());
        const auto parsed=capture.analyze(root,scratch.path());QVERIFY2(parsed.first==0,parsed.second.constData());
    }

void ReaderChecks::renderTraceObservesWheelArrivalWithoutTakingTheEvent() {
        NativeCorpus::Viewer view;QVERIFY(view.window);
        view.workspace.openFile(QUrl::fromLocalFile(QCoreApplication::applicationDirPath()+"/fixtures/qt-nine-pages.pdf"));
        auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==9 && !reader->pendingCommands());
        QVERIFY(settleReaderViewport(view.window));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"navigate",Q_ARG(QVariant,3),Q_ARG(QVariant,100)));
        QVERIFY(settleReaderViewport(view.window));
        TraceCapture capture;QVERIFY(RenderTrace::Window::attach(view.window,capture.sink));
        auto *list=visualItem(view.window->contentItem(),"pageList");QVERIFY(list);
        const auto point=list->mapToScene(QPointF(list->width()/2,list->height()/2));
        const auto position=[&]{return list->property("contentY").toDouble()-list->property("originY").toDouble();};
        const auto before=position(),zoom=readerSurfaceForTest(view.window)->property("zoom").toDouble();
        const bool keyboardBefore=view.window->isActive();
        QWheelEvent wheel(point,view.window->mapToGlobal(point.toPoint()),{},QPoint(0,-120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
        QGuiApplication::sendEvent(view.window,&wheel);
        QTRY_VERIFY(position()>before+1);QCOMPARE(readerSurfaceForTest(view.window)->property("zoom").toDouble(),zoom);
        QTRY_VERIFY_WITH_TIMEOUT(capture.has(0,[&](const QJsonObject &r){return r.value("kind")=="input-wheel" && r.value("input_seq").toInt()==1 && r.value("angle_delta").toArray()==QJsonArray({0,-120}) && r.value("pixel_delta").toArray()==QJsonArray({0,0}) && r.value("position").toArray()==QJsonArray({point.x(),point.y()}) && r.value("zoom_before").toDouble()==zoom && r.value("keyboard_active_before").isBool() && r.value("keyboard_active_before").toBool()==keyboardBefore && !r.contains("handled");}),3000);
        QWheelEvent precise(point,view.window->mapToGlobal(point.toPoint()),QPoint(0,9),{},Qt::NoButton,Qt::ControlModifier,Qt::ScrollUpdate,false);
        QGuiApplication::sendEvent(view.window,&precise);
        QTRY_VERIFY(readerSurfaceForTest(view.window)->property("zoom").toDouble()>zoom);
        QTRY_VERIFY_WITH_TIMEOUT(capture.has(0,[](const QJsonObject &r){return r.value("kind")=="input-wheel" && r.value("input_seq").toInt()==2 && r.value("modifiers").toInt()==int(Qt::ControlModifier) && r.value("pixel_delta").toArray()==QJsonArray({0,9});}),3000);
        static auto *device=QTest::createTouchDevice(QInputDevice::DeviceType::TouchPad);
        const auto native=[&](Qt::NativeGestureType type,double value) {
            QNativeGestureEvent event(type,device,2,point,point,view.window->mapToGlobal(point.toPoint()),value,{});
            QGuiApplication::sendEvent(view.window,&event);QTest::qWait(20);
        };
        const auto beforeGesture=readerSurfaceForTest(view.window)->property("zoom").toDouble();
        native(Qt::BeginNativeGesture,0);native(Qt::ZoomNativeGesture,.2);native(Qt::EndNativeGesture,0);
        QTRY_VERIFY(readerSurfaceForTest(view.window)->property("zoom").toDouble()>beforeGesture);
        QTRY_VERIFY_WITH_TIMEOUT(capture.has(0,[&](const QJsonObject &r){return r.value("kind")=="input-native-gesture"
            && r.value("input_seq").toInt()==4 && r.value("gesture_type").toInt()==int(Qt::ZoomNativeGesture)
            && r.value("finger_count").toInt()==2 && qAbs(r.value("value").toDouble()-.2)<1e-12
            && r.value("position").toArray()==QJsonArray({point.x(),point.y()}) && r.value("keyboard_active_before").isBool()
            && !r.contains("handled");}),3000);
        QTRY_VERIFY_WITH_TIMEOUT(capture.has(0,[](const QJsonObject &r){
            if(r.value("kind")!="content" || !r.value("surface").toObject().value("keyboard_active").isBool())return false;
            for(const auto &entry:r.value("page_sources").toArray()) {
                const auto a=entry.toObject().value("item_rect").toArray(),p=entry.toObject().value("paper_rect").toArray();
                if(a.size()!=4 || p.size()!=4)continue;
                const QRectF item(a[0].toDouble(),a[1].toDouble(),a[2].toDouble(),a[3].toDouble());
                const QRectF paper(p[0].toDouble(),p[1].toDouble(),p[2].toDouble(),p[3].toDouble());
                if(item.height()>paper.height()+1 && item.adjusted(-1e-6,-1e-6,1e-6,1e-6).contains(paper))return true;
            }
            return false;
        }),3000);
    }

void ReaderChecks::renderTraceRecordsAdmittedTexturesInsteadOfCpuReadiness() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("Private-document-title-for-trace.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        const auto baseline=RenderBudget::statistics();auto pressure=RenderBudget::reserve(RenderBudget::Kind::Texture,RenderBudget::textureLimit-baseline.value("textureBytes").toLongLong());QVERIFY(pressure);
        TraceCapture capture;ReaderWindowFactory windows;windows.setRenderTraceSink(capture.sink);QPointer<QQuickWindow> window(windows.createWindow());QVERIFY(window);auto *workspace=readerSurfaceForTest(window)->property("session").value<WorkspaceController *>();workspace->openFile(QUrl::fromLocalFile(path));auto *reader=workspace->activeReader();QTRY_VERIFY_WITH_TIMEOUT(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands(),10000);
        auto *page=qobject_cast<PageItem *>(visualItem(window->contentItem(),"pdfPage0"));QVERIFY(page);QTRY_VERIFY_WITH_TIMEOUT(page->loaded() && page->refined(),10000);QVERIFY(!page->texturesReady());
        QTRY_VERIFY_WITH_TIMEOUT(capture.has(0,[](const QJsonObject &r){return r.value("kind")=="content" && r.value("paper_quads").toInt()>0 && r.value("page_quads").toInt()==0 && !r.value("sharp").toBool();}),10000);
        const auto mark=capture.mark();pressure.reset();QTRY_VERIFY_WITH_TIMEOUT(page->texturesReady(),10000);
        QTRY_VERIFY_WITH_TIMEOUT(capture.has(mark,[](const QJsonObject &r){return r.value("kind")=="frame" && r.value("stage")=="scene-queued" && r.value("page_quads").toInt()>0 && r.value("anchor_source")!="none";}),10000);
        QVERIFY(settleRasterWork(reader));const auto completed=RasterJobs::statistics().value("completed");window->update();QTest::qWait(150);QCOMPARE(RasterJobs::statistics().value("completed"),completed);
        // Preload the same exact-density, screen-text key that the page will
        // request. Otherwise a delayed replacement can retag the old preview
        // before texture admission is tested, especially after tiled zoom.
        const double smaller = .5 * window->effectiveDevicePixelRatio();
        const auto consumer = quintptr(&capture);
        reader->requestPageForConsumer(consumer,0,smaller,false,true);
        QTRY_VERIFY_WITH_TIMEOUT(!reader->cachedPage(0,smaller,false,true).isNull(),10000);
        reader->clearRasterDemand(consumer);
        QVERIFY(settleRasterWork(reader));
        const auto used=RenderBudget::statistics().value("textureBytes").toLongLong();pressure=RenderBudget::reserve(RenderBudget::Kind::Texture,RenderBudget::textureLimit-used);QVERIFY(pressure);const auto retainedMark=capture.mark();const auto oldScene=page->sceneTraceSnapshot();QVERIFY(!oldScene.quads.isEmpty());const auto oldRole=oldScene.quads.first().source;const auto expectedRole=oldRole==QStringLiteral("page-raster")?QStringLiteral("previous-raster"):oldRole;QVERIFY(expectedRole==QStringLiteral("previous-raster") || expectedRole==QStringLiteral("preview") || expectedRole==QStringLiteral("history"));readerSurfaceForTest(window)->setProperty("fitting",false);readerSurfaceForTest(window)->setProperty("zoom",.5);QTRY_VERIFY_WITH_TIMEOUT(page->refined() && !page->texturesReady(),10000);
        QTest::qWait(100);capture.drain();for(auto it=capture.records.crbegin();it!=capture.records.crend();++it)if(it->value("kind")=="content"){qInfo()<<"Retained texture source after failed replacement:"<<it->value("anchor_source").toString();break;}
        QTRY_VERIFY_WITH_TIMEOUT(capture.has(retainedMark,[&](const QJsonObject &r){if(r.value("kind")!="content" || r.value("anchor_source").toString()!=expectedRole || r.value("page_quads").toInt()<=0 || r.value("sharp").toBool())return false;for(const auto &p:r.value("page_sources").toArray())for(const auto &q:p.toObject().value("quads").toArray())if(q.toObject().value("source").toString()==expectedRole && q.toObject().value("retained_after_rejection").toBool())return true;return false;}),3000);pressure.reset();QTRY_VERIFY_WITH_TIMEOUT(page->texturesReady(),10000);
        std::weak_ptr<NativeRasterSource> lifetime=reader->renderSource();QVERIFY(window->close());QTRY_VERIFY_WITH_TIMEOUT(window.isNull() && lifetime.expired(),10000);
        const auto parsed=capture.analyze(root,scratch.path());QVERIFY2(parsed.first==0,parsed.second.constData());
        QByteArray payload;for(const auto &record:capture.records)payload+=QJsonDocument(record).toJson(QJsonDocument::Compact);QVERIFY(!payload.contains("Private-document-title"));QVERIFY(!payload.contains("LyraReader fixture"));QVERIFY(!payload.contains(path.toUtf8()));
        QTRY_VERIFY_WITH_TIMEOUT(RenderBudget::statistics().value("textureBytes").toLongLong()<=baseline.value("textureBytes").toLongLong(),10000);
    }

void ReaderChecks::renderTraceIsOffByDefaultAndEnablingItDoesNotRasterizeAgain() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("trace-control.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));ReaderWindowFactory windows;QPointer<QQuickWindow> window(windows.createWindow());QVERIFY(window);auto *workspace=readerSurfaceForTest(window)->property("session").value<WorkspaceController *>();workspace->openFile(QUrl::fromLocalFile(path));auto *reader=workspace->activeReader();QTRY_VERIFY_WITH_TIMEOUT(reader->pageCount()==1 && !reader->pendingCommands(),10000);QVERIFY(settleReaderViewport(window));auto *page=qobject_cast<PageItem *>(visualItem(window->contentItem(),"pdfPage0"));QVERIFY(page);QTRY_VERIFY_WITH_TIMEOUT(page->texturesReady(),10000);QVERIFY(settleRasterWork(reader));QVERIFY(!RenderTrace::Window::observer(window));for(auto *item:PageItem::traceItems(window))QVERIFY(!item->sceneTraceState());
        auto idleFrames=std::make_shared<std::atomic<int>>(0);connect(window,&QQuickWindow::frameSwapped,window,[idleFrames]{++*idleFrames;},Qt::DirectConnection);QTest::qWait(300);idleFrames->store(0);QTest::qWait(300);const int controlFrames=idleFrames->load();
        const auto completed=RasterJobs::statistics().value("completed");TraceCapture capture;QVERIFY(RenderTrace::Window::attach(window,capture.sink));const auto mark=capture.mark();
        QTRY_VERIFY_WITH_TIMEOUT(capture.has(mark,[](const QJsonObject &r){return r.value("kind")=="content" && r.value("sharp").toBool() && r.value("page_quads").toInt()>0;}),10000);QCOMPARE(RasterJobs::statistics().value("completed"),completed);
        QTest::qWait(300);idleFrames->store(0);QTest::qWait(300);const int tracedFrames=idleFrames->load();qInfo()<<"Idle scene callbacks control/traced:"<<controlFrames<<tracedFrames;QVERIFY(tracedFrames<=controlFrames+3);
        for(auto *item:PageItem::traceItems(window))if(item->embeddedAnnotations())QVERIFY(!item->sceneTraceState());
        QVERIFY(window->close());QTRY_VERIFY(window.isNull());const auto parsed=capture.analyze(root,scratch.path());QVERIFY2(parsed.first==0,parsed.second.constData());
    }

void ReaderChecks::renderTraceKeepsWindowInstancesAndDelayedFrameContentDistinct() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());TraceCapture capture;ReaderWindowFactory windows;windows.setRenderTraceSink(capture.sink);QPointer<QQuickWindow> source(windows.createWindow()),target(windows.createWindow());QVERIFY(source && target);
        auto *origin=readerSurfaceForTest(source)->property("session").value<WorkspaceController *>(),*destination=readerSurfaceForTest(target)->property("session").value<WorkspaceController *>();const auto first=scratch.filePath("trace-nine.pdf"),second=scratch.filePath("trace-one.pdf");QVERIFY(QFile::copy(QCoreApplication::applicationDirPath()+"/fixtures/qt-nine-pages.pdf",first));QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",second));origin->openFile(QUrl::fromLocalFile(first));destination->openFile(QUrl::fromLocalFile(second));auto *reader=origin->activeReader();QTRY_VERIFY_WITH_TIMEOUT(reader->pageCount()==9 && destination->activeReader()->pageCount()==1 && !reader->pendingCommands() && !destination->activeReader()->pendingCommands(),10000);QVERIFY(settleReaderViewport(source));QVERIFY(settleReaderViewport(target));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(source),"navigate",Q_ARG(QVariant,5),Q_ARG(QVariant,20)));QVERIFY(settleReaderViewport(source));QTest::qWait(60);origin->moveActiveTabToWindow(destination->windowTransferId(),reader,reader->documentGeneration());QTRY_VERIFY_WITH_TIMEOUT(source.isNull(),10000);QCOMPARE(destination->activeReader(),reader);QVERIFY(settleReaderViewport(target));
        QTRY_VERIFY_WITH_TIMEOUT(capture.has(0,[](const QJsonObject &r){return r.value("kind")=="content" && r.value("page_count").toInt()==9 && r.value("anchor_page").toInt()==5 && r.value("page_quads").toInt()>0;}),10000);
        QVERIFY(target->close());QTRY_VERIFY(target.isNull());const auto parsed=capture.analyze(root,scratch.path());QVERIFY2(parsed.first==0,parsed.second.constData());const auto report=QJsonDocument::fromJson(parsed.second).object();QCOMPARE(report.value("instances").toObject().size(),2);QVERIFY(report.value("presented_fps").isNull());
    }

void ReaderChecks::renderTraceCountsClippedSceneGeometryAndExcludesThumbnails() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());TraceCapture capture;ReaderWindowFactory windows;windows.setRenderTraceSink(capture.sink);QPointer<QQuickWindow> window(windows.createWindow());QVERIFY(window);auto *workspace=readerSurfaceForTest(window)->property("session").value<WorkspaceController *>();const auto path=scratch.filePath("clipped.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));workspace->openFile(QUrl::fromLocalFile(path));auto *reader=workspace->activeReader();QTRY_VERIFY_WITH_TIMEOUT(reader->pageCount()==1 && !reader->pendingCommands(),10000);QVERIFY(settleReaderViewport(window));
        auto *canvas=visualItem(window->contentItem(),"documentCanvas");QVERIFY(canvas);QVERIFY(QQmlProperty::write(canvas,"visible",false));auto *clip=new QQuickItem(window->contentItem());clip->setX(300);clip->setY(300);clip->setWidth(100);clip->setHeight(100);clip->setClip(true);clip->setZ(1000);
        auto *page=new PageItem(clip);page->setController(reader);page->setPageIndex(0);page->setRasterScale(1);page->setX(50);page->setY(50);page->setWidth(200);page->setHeight(200);QTRY_VERIFY_WITH_TIMEOUT(page->texturesReady(),10000);auto mark=capture.mark();window->update();
        QTRY_VERIFY_WITH_TIMEOUT(capture.has(mark,[](const QJsonObject &r){if(r.value("kind")!="content" || r.value("page_quads").toInt()!=1)return false;const auto details=r.value("page_sources").toArray();if(details.size()!=1)return false;return details.first().toObject().value("paper_rect").toArray()==QJsonArray({350,350,50,50});}),10000);
        mark=capture.mark();page->setOpacity(0);window->update();QTRY_VERIFY_WITH_TIMEOUT(capture.has(mark,[](const QJsonObject &r){return r.value("kind")=="content" && r.value("paper_quads").toInt()==0 && r.value("page_quads").toInt()==0;}),10000);
        page->setOpacity(1);page->setX(150);mark=capture.mark();window->update();QTRY_VERIFY_WITH_TIMEOUT(capture.has(mark,[](const QJsonObject &r){return r.value("kind")=="content" && r.value("paper_quads").toInt()==0;}),10000);
        page->setX(50);page->setRotation(13);mark=capture.mark();window->update();QTRY_VERIFY_WITH_TIMEOUT(capture.has(mark,[](const QJsonObject &r){return r.value("kind")=="content" && r.value("geometry_unsupported").toBool() && !r.value("sharp").toBool();}),10000);
        page->setRotation(0);QVERIFY(window->close());QTRY_VERIFY(window.isNull());const auto parsed=capture.analyze(root,scratch.path());QCOMPARE(parsed.first,1);QVERIFY2(parsed.second.contains("geometry"),parsed.second.constData());
    }

void ReaderChecks::renderTraceWriterProtectsExistingFilesAndReportsGapsAndCapacity() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto protectedPath=scratch.filePath("protected.pdf");QFile original(protectedPath);QVERIFY(original.open(QIODevice::WriteOnly|QIODevice::NewOnly));QCOMPARE(original.write("original bytes"),qint64(14));original.close();auto denied=RenderTrace::Sink::file(protectedPath);QVERIFY(denied);QTRY_VERIFY_WITH_TIMEOUT(!denied->error().isEmpty(),5000);denied->finish();QVERIFY(original.open(QIODevice::ReadOnly));QCOMPARE(original.readAll(),QByteArray("original bytes"));original.close();
        auto bounded=RenderTrace::Sink::memory(1,4096);QVERIFY(bounded);QVERIFY(!bounded->record({{"kind","diagnostic"},{"time",RenderTrace::now()}}));QCOMPARE(bounded->dropped(),quint64(1));QVERIFY(!bounded->error().isEmpty());const auto lost=bounded->takeRecords();QVERIFY(std::any_of(lost.begin(),lost.end(),[](const QJsonObject &r){return r.value("kind")=="trace-gap" && r.value("dropped_records").toInt()==1;}));
        const auto small=scratch.filePath("capacity.log");auto limited=RenderTrace::Sink::file(small,4096);QVERIFY(limited);for(int i=0;i<10;++i)limited->record({{"kind","diagnostic"},{"time",RenderTrace::now()},{"message",QString(900,'x')}});QTRY_VERIFY_WITH_TIMEOUT(limited->error().contains("capacity"),5000);limited->finish();QVERIFY(QFileInfo(small).size()<=4096);
        auto oversized=RenderTrace::Sink::memory();QVERIFY(oversized);QVERIFY(!oversized->record({{"kind","diagnostic"},{"time",RenderTrace::now()},{"message",QString(1024*1024,'x')}}));QVERIFY(oversized->dropped()>0);
    }

void ReaderChecks::renderTraceDistinguishesRevisitImagesAndPreviousLodTiles() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());TraceCapture capture;ReaderWindowFactory windows;windows.setRenderTraceSink(capture.sink);QPointer<QQuickWindow> window(windows.createWindow());QVERIFY(window);auto *workspace=readerSurfaceForTest(window)->property("session").value<WorkspaceController *>();const auto path=scratch.filePath("revisit.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));workspace->openFile(QUrl::fromLocalFile(path));auto *reader=workspace->activeReader();QTRY_VERIFY_WITH_TIMEOUT(reader->pageCount()==1 && !reader->pendingCommands(),10000);QVERIFY(settleReaderViewport(window));auto *main=qobject_cast<PageItem *>(visualItem(window->contentItem(),"pdfPage0"));QVERIFY(main);QTRY_VERIFY_WITH_TIMEOUT(main->texturesReady() && !reader->cachedBackdrop(0).isNull(),10000);QVERIFY(settleRasterWork(reader));
        std::vector<std::unique_ptr<HeldRasterAdmission>> blocked;for(int i=0;i<RasterJobs::maximumQueued;++i){auto slot=std::make_unique<HeldRasterAdmission>();QVERIFY(slot->ticket);blocked.push_back(std::move(slot));}
        auto *canvas=visualItem(window->contentItem(),"documentCanvas");QVERIFY(canvas);QVERIFY(QQmlProperty::write(canvas,"visible",false));auto *host=new QQuickItem(window->contentItem());host->setX(300);host->setY(200);host->setWidth(300);host->setHeight(350);host->setZ(1000);auto *page=new PageItem(host);page->setController(reader);page->setPageIndex(0);page->setRasterScale(.375);page->setWidth(280);page->setHeight(330);auto mark=capture.mark();
        QTRY_VERIFY_WITH_TIMEOUT(capture.has(mark,[](const QJsonObject &r){return r.value("kind")=="content" && r.value("anchor_source")=="history" && r.value("page_quads").toInt()>0 && !r.value("sharp").toBool();}),10000);QVERIFY(page->backdropVisible());blocked.clear();QTRY_VERIFY_WITH_TIMEOUT(page->texturesReady(),10000);
        delete host;QVERIFY(QQmlProperty::write(canvas,"visible",true));readerSurfaceForTest(window)->setProperty("fitting",false);readerSurfaceForTest(window)->setProperty("zoom",3.0);QVERIFY(settleReaderViewport(window));main=qobject_cast<PageItem *>(visualItem(window->contentItem(),"pdfPage0"));QVERIFY(main);QTRY_VERIFY_WITH_TIMEOUT(main->texturesReady() && main->loadedTileCount()>1,15000);QVERIFY(settleRasterWork(reader));
        for(int i=0;i<RasterJobs::maximumQueued;++i){auto slot=std::make_unique<HeldRasterAdmission>();QVERIFY(slot->ticket);blocked.push_back(std::move(slot));}main->setRasterDemandPaused(true);mark=capture.mark();readerSurfaceForTest(window)->setProperty("zoom",8.0);window->update();
        QTRY_VERIFY_WITH_TIMEOUT(capture.has(mark,[](const QJsonObject &r){if(r.value("kind")!="content")return false;for(const auto &p:r.value("page_sources").toArray())for(const auto &q:p.toObject().value("quads").toArray())if(q.toObject().value("source")=="previous-tile")return true;return false;}),10000);main->setRasterDemandPaused(false);blocked.clear();QTRY_VERIFY_WITH_TIMEOUT(main->texturesReady(),15000);
        QVERIFY(window->close());QTRY_VERIFY(window.isNull());const auto parsed=capture.analyze(root,scratch.path());QVERIFY2(parsed.first==0,parsed.second.constData());
    }

void ReaderChecks::renderTraceDoesNotCountAStagingRevisionAsCommittedContent() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());TraceCapture capture;ReaderWindowFactory windows;windows.setRenderTraceSink(capture.sink);QPointer<QQuickWindow> window(windows.createWindow());QVERIFY(window);window->resize(1800,1400);auto *workspace=readerSurfaceForTest(window)->property("session").value<WorkspaceController *>();const auto path=scratch.filePath("revision.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));QFile original(path);QVERIFY(original.open(QIODevice::ReadOnly));const auto before=original.readAll();original.close();workspace->openFile(QUrl::fromLocalFile(path));auto *reader=workspace->activeReader();QTRY_VERIFY_WITH_TIMEOUT(reader->pageCount()==1 && !reader->pendingCommands(),10000);readerSurfaceForTest(window)->setProperty("fitting",false);readerSurfaceForTest(window)->setProperty("zoom",3.0);QVERIFY(settleReaderViewport(window));auto *page=qobject_cast<PageItem *>(visualItem(window->contentItem(),"pdfPage0"));QVERIFY(page);QTRY_VERIFY_WITH_TIMEOUT(page->texturesReady() && page->loadedTileCount()>4,15000);QVERIFY(settleRasterWork(reader));qInfo()<<"Staging initial tile count"<<page->loadedTileCount();reader->submit("content_objects",{{"page",0}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);const auto objects=reader->data().value("content_objects").toMap();const auto items=objects.value("items").toList();QVERIFY(!items.isEmpty());
        // Demand must exceed one worker group so the first completion is truly partial.
        std::vector<std::unique_ptr<HeldRasterAdmission>> blocked;const auto hold=[&]{for(int i=0;i<RasterJobs::maximumQueued;++i){auto slot=std::make_unique<HeldRasterAdmission>();if(!slot->ticket)return false;blocked.push_back(std::move(slot));}return true;};QVERIFY(hold());auto mark=capture.mark();const auto generation=reader->documentGeneration();reader->submit("content_stage",{{"page",0},{"command",QVariantMap{{"Delete",QVariantMap{{"revision",objects.value("revision")},{"target",items.first().toMap().value("id")}}}}}});QTRY_VERIFY_WITH_TIMEOUT(!reader->pendingCommands() && reader->documentGeneration()!=generation,15000);QVERIFY(page->revisionFallbackActive());
        const auto previous=[](const QJsonObject &r){if(r.value("kind")!="content")return false;const auto pages=r.value("page_sources").toArray();if(pages.size()!=1)return false;const auto p=pages.first().toObject();if(!p.value("revision_fallback").toBool() || p.value("source_epoch")==p.value("desired_source_epoch") || p.value("quads").toArray().isEmpty())return false;for(const auto &q:p.value("quads").toArray())if(!q.toObject().value("source").toString().startsWith("previous-"))return false;return !r.value("sharp").toBool();};
        QTRY_VERIFY_WITH_TIMEOUT(capture.has(mark,previous),10000);bool partial=false;const auto stopAfterFirst=[&]{if(!partial)partial=hold();};const auto tile=connect(reader,&ReaderController::tileReady,window,[&](int p){if(p==0)stopAfterFirst();}),base=connect(reader,&ReaderController::pageReady,window,[&](int p,double){if(p==0)stopAfterFirst();});mark=capture.mark();blocked.clear();QTRY_VERIFY_WITH_TIMEOUT(partial,10000);qInfo()<<"Staging after first notification: tiles"<<page->loadedTileCount()<<"refined"<<page->refined()<<"fallback"<<page->revisionFallbackActive();QVERIFY(page->revisionFallbackActive());QTRY_VERIFY_WITH_TIMEOUT(capture.has(mark,previous),10000);disconnect(tile);disconnect(base);blocked.clear();mark=capture.mark();QTRY_VERIFY_WITH_TIMEOUT(page->texturesReady() && !page->revisionFallbackActive(),15000);
        QTRY_VERIFY_WITH_TIMEOUT(capture.has(mark,[](const QJsonObject &r){if(r.value("kind")!="content" || !r.value("sharp").toBool())return false;const auto p=r.value("page_sources").toArray();return !p.isEmpty() && !p.first().toObject().value("revision_fallback").toBool();}),10000);
        reader->submit("document_discard");QTRY_VERIFY_WITH_TIMEOUT(!reader->pendingCommands() && !reader->hasUnsavedChanges(),15000);QVERIFY(original.open(QIODevice::ReadOnly));QCOMPARE(original.readAll(),before);original.close();QVERIFY(window->close());QTRY_VERIFY(window.isNull());const auto parsed=capture.analyze(root,scratch.path());QVERIFY2(parsed.first==0,parsed.second.constData());
    }

void ReaderChecks::renderTracePreviewInheritsTheSinkWithoutKeepingItsSourceAlive() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());TraceCapture capture;ReaderWindowFactory windows;windows.setRenderTraceSink(capture.sink);QPointer<QQuickWindow> window(windows.createWindow());QVERIFY(window);auto *workspace=readerSurfaceForTest(window)->property("session").value<WorkspaceController *>();const auto path=scratch.filePath("preview.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/numeric-citations.pdf",path));workspace->openFile(QUrl::fromLocalFile(path));auto *reader=workspace->activeReader();QTRY_VERIFY_WITH_TIMEOUT(reader->pageCount()==2 && !reader->pendingCommands(),10000);reader->submit("citations",{{"page",0}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);const auto citations=reader->data().value("citations").toList();QVERIFY(!citations.isEmpty());const auto hit=citations.first().toMap();auto *preview=workspace->preview();preview->openAt(reader,0,hit.value("x_pt").toDouble()+hit.value("width_pt").toDouble()/2,hit.value("y_pt").toDouble()+hit.value("height_pt").toDouble()/2,320,200,1);QTRY_VERIFY_WITH_TIMEOUT(preview->visible(),10000);preview->openWindow();QPointer<QQuickWindow> auxiliary=window->findChild<QQuickWindow *>("pdfPreviewWindow");QVERIFY(auxiliary);QTRY_VERIFY(auxiliary->isVisible());QTRY_VERIFY(RenderTrace::Window::observer(auxiliary));auto *observer=RenderTrace::Window::observer(auxiliary);QCOMPARE(observer->sink(),capture.sink);QVERIFY(observer->instanceId()!=RenderTrace::Window::observer(window)->instanceId());auto *frozen=qobject_cast<ReaderController *>(auxiliary->property("previewReader").value<QObject *>());QVERIFY(frozen);std::weak_ptr<NativeRasterSource> lease=frozen->renderSource();const auto generation=frozen->documentGeneration();const auto instance=observer->instanceId();
        QTRY_VERIFY_WITH_TIMEOUT(capture.has(0,[&](const QJsonObject &r){return r.value("kind")=="content" && r.value("instance")==instance && r.value("page_quads").toInt()>0;}),10000);const auto mark=capture.mark();workspace->openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));QTRY_VERIFY_WITH_TIMEOUT(workspace->activeReader()->pageCount()==1 && !workspace->activeReader()->pendingCommands(),10000);auxiliary->update();QTRY_VERIFY_WITH_TIMEOUT(capture.has(mark,[&](const QJsonObject &r){return r.value("kind")=="content" && r.value("instance")==instance && r.value("document_generation").toInteger()==qint64(generation) && r.value("page_count").toInt()==2 && r.value("page_quads").toInt()>0;}),10000);
        QVERIFY(window->close());QTRY_VERIFY_WITH_TIMEOUT(window.isNull() && auxiliary.isNull() && lease.expired(),10000);const auto parsed=capture.analyze(root,scratch.path());QVERIFY2(parsed.first==0,parsed.second.constData());QCOMPARE(QJsonDocument::fromJson(parsed.second).object().value("instances").toObject().size(),2);
    }

void ReaderChecks::movingAnActiveTabKeepsItsReaderAcrossEnginesAndClosesOnlyTheEmptySource_data() {
        QTest::addColumn<QString>("layout");QTest::newRow("Continuous")<<QString("Continuous");QTest::newRow("Facing")<<QString("Facing");
    }

void ReaderChecks::movingAnActiveTabKeepsItsReaderAcrossEnginesAndClosesOnlyTheEmptySource() {
        QFETCH(QString,layout);
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("move-nine-pages.pdf");
        QVERIFY(QFile::copy(QCoreApplication::applicationDirPath()+"/fixtures/qt-nine-pages.pdf",path));
        const auto residentBefore=RenderBudget::statistics().value("residentBytes").toLongLong(),textureBefore=RenderBudget::statistics().value("textureBytes").toLongLong();
        ReaderWindowFactory windows;QList<QPointer<QQuickWindow>> created;
        connect(&windows,&ReaderWindowFactory::windowCreated,this,[&](QQuickWindow *window){created.append(window);});
        QPointer<QQuickWindow> source(windows.createWindow());QVERIFY(source);
        auto *workspace=readerSurfaceForTest(source)->property("session").value<WorkspaceController *>();QVERIFY(workspace);
        QPointer<WorkspaceController> oldWorkspace(workspace);workspace->openFile(QUrl::fromLocalFile(path));
        QPointer<ReaderController> reader(workspace->activeReader());
        QTRY_VERIFY_WITH_TIMEOUT(reader->pageCount()==9 && !reader->loading() && !reader->pendingCommands(),15000);
        QVERIFY(settleReaderViewport(source));readerSurfaceForTest(source)->setProperty("pageGap",38);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(source),"setPageLayout",Q_ARG(QVariant,layout)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(settleReaderViewport(source));QCOMPARE(reader->layoutConfiguration().value("mode").toString(),layout);readerSurfaceForTest(source)->setProperty("fitting",false);readerSurfaceForTest(source)->setProperty("zoom",1.37);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(source),"navigate",Q_ARG(QVariant,5),Q_ARG(QVariant,170)));
        QVERIFY(settleReaderViewport(source));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(source),"saveReadingPosition"));
        const auto position=workspace->viewState(reader);QVERIFY(position.contains("viewportAnchor"));const auto oldWidth=visualItem(source->contentItem(),"pageList")->width();
        const auto handle=reader->documentHandle();const auto generation=reader->documentGeneration();const auto revision=reader->editRevision();
        auto immutable=reader->renderSource();QVERIFY(immutable);QSignalSpy opened(reader,&ReaderController::openFinished),reset(reader,&ReaderController::documentReset);
        auto *action=source->findChild<QObject *>("moveTabToNewWindowAction");QVERIFY(action);QVERIFY(action->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(action,"trigger"));
        QCOMPARE(created.size(),2);QPointer<QQuickWindow> target(created.last());QVERIFY(target && target!=source);
        auto *destination=readerSurfaceForTest(target)->property("session").value<WorkspaceController *>();QVERIFY(destination);
        QCOMPARE(destination->activeReader(),reader.data());QCOMPARE(reader->parent(),destination);QCOMPARE(QQmlEngine::objectOwnership(reader),QQmlEngine::CppOwnership);
        QTRY_VERIFY_WITH_TIMEOUT(source.isNull() && oldWorkspace.isNull(),10000);QVERIFY(reader);
        QCOMPARE(reader->documentHandle(),handle);QCOMPARE(reader->documentGeneration(),generation);QCOMPARE(reader->editRevision(),revision);
        QCOMPARE(reader->renderSource(),immutable);QCOMPARE(opened.count(),0);QCOMPARE(reset.count(),0);
        QVERIFY(target->isVisible());QVERIFY(!target->transientParent());QCOMPARE(target->flags() & Qt::WindowType_Mask,Qt::Window);
        QVERIFY(settleReaderViewport(target));QCOMPARE(readerSurfaceForTest(target)->property("layoutMode").toString(),layout);QCOMPARE(readerSurfaceForTest(target)->property("pageGap").toDouble(),38.0);QCOMPARE(readerSurfaceForTest(target)->property("fitting").toBool(),false);QVERIFY(std::abs(readerSurfaceForTest(target)->property("zoom").toDouble()-1.37)<1e-9);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(target),"saveReadingPosition"));const auto restored=destination->viewState(reader);
        const auto anchor=position.value("viewportAnchor").toMap(),actual=restored.value("viewportAnchor").toMap();
        QCOMPARE(actual.value("page"),anchor.value("page"));QVERIFY2(std::abs(actual.value("y").toDouble()-anchor.value("y").toDouble())<2,qPrintable(QString::fromUtf8(QJsonDocument::fromVariant(restored).toJson())));
        if(visualItem(target->contentItem(),"pageList")->width()==oldWidth)QVERIFY(std::abs(restored.value("documentX").toDouble()-position.value("documentX").toDouble())<2);
        QString error;QVERIFY(!immutable->crop(5,QRectF(0,0,120,80),.5,false,false,&error).isNull());QVERIFY2(error.isEmpty(),qPrintable(error));
        reader->requestText(5);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(!reader->textPages().value("5").toMap().value("text").toString().isEmpty());
        const auto shot=qEnvironmentVariable("LYRA_READER_TAB_MOVE_SNAPSHOT");if(!shot.isEmpty()){const QFileInfo file(shot);QVERIFY(target->grabWindow().save(file.path()+"/"+file.completeBaseName()+"-"+layout+".png"));}
        QVERIFY(target->close());QTRY_VERIFY_WITH_TIMEOUT(target.isNull() && reader.isNull(),10000);
        QVERIFY(!immutable->crop(0,QRectF(0,0,80,80),.5,false,false,&error).isNull());QVERIFY(error.isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(RenderBudget::statistics().value("residentBytes").toLongLong()<=residentBefore,10000);
        QTRY_VERIFY_WITH_TIMEOUT(RenderBudget::statistics().value("textureBytes").toLongLong()<=textureBefore,10000);
    }

void ReaderChecks::movingOneOfSeveralTabsRewiresNotificationsAndPreservesUndoHistory() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());ReaderWindowFactory windows;
        auto *source=windows.createWindow();auto *target=windows.createWindow({},-1,0,false);QVERIFY(source && target);
        auto *origin=readerSurfaceForTest(source)->property("session").value<WorkspaceController *>(),*destination=readerSurfaceForTest(target)->property("session").value<WorkspaceController *>();
        QList<ReaderController *> readers;for(const auto &name:{"first","second"}) {
            const auto path=scratch.filePath(QString(name)+".pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));origin->openFile(QUrl::fromLocalFile(path));readers.append(origin->activeReader());
            QTRY_VERIFY_WITH_TIMEOUT(readers.last()->pageCount()==1 && !readers.last()->loading() && !readers.last()->pendingCommands(),10000);
        }
        auto *reader=readers.last();reader->submit("page_stage",{{"operation",QVariantMap{{"Rotate",QVariantMap{{"pages",QVariantList{0}},{"quarter_turns",1}}}}}});
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);reader->submit("page_undo");QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);QVERIFY(!reader->hasUnsavedChanges());
        QVERIFY(settleReaderViewport(source));const auto handle=reader->documentHandle();const auto marks=reader->data().value("marks").toMap();
        QCOMPARE(origin->transferActiveTabTo(destination),QString{});target->show();QCOMPARE(origin->tabs().size(),1);QCOMPARE(origin->activeReader(),readers.first());QVERIFY(source->isVisible());
        QCOMPARE(destination->activeReader(),reader);QCOMPARE(reader->documentHandle(),handle);QCOMPARE(reader->data().value("marks").toMap(),marks);
        QSignalSpy sourceChanges(origin,&WorkspaceController::tabsChanged),targetChanges(destination,&WorkspaceController::tabsChanged);
        // The production open-finished connection must also remember only at the new owner.
        emit reader->documentChanged();QCOMPARE(sourceChanges.count(),0);QCOMPARE(targetChanges.count(),1);
        reader->submit("page_redo");QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);QVERIFY(reader->hasUnsavedChanges());QVERIFY(reader->pages().first().toMap().value("width").toDouble()>reader->pages().first().toMap().value("height").toDouble());
        reader->submit("page_undo");QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);QVERIFY(!reader->hasUnsavedChanges());
        QPointer<QQuickWindow> old(source);QVERIFY(source->close());QTRY_VERIFY(old.isNull());reader->requestText(0);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(!reader->textPages().value("0").toMap().isEmpty());
    }

void ReaderChecks::tabMovesRefuseDraftsWindowDialogsAndLateCredentialIntentWithoutWriting() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("move-protected.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        const auto original=[&]{QFile f(path);if(!f.open(QIODevice::ReadOnly))return QByteArray{};return f.readAll();}();QVERIFY(!original.isEmpty());
        ReaderWindowFactory windows;auto *source=windows.createWindow();auto *target=windows.createWindow({},-1,0,false);QVERIFY(source && target);
        auto *origin=readerSurfaceForTest(source)->property("session").value<WorkspaceController *>(),*destination=readerSurfaceForTest(target)->property("session").value<WorkspaceController *>();origin->openFile(QUrl::fromLocalFile(path));auto *reader=origin->activeReader();
        QTRY_VERIFY_WITH_TIMEOUT(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands(),10000);QVERIFY(settleReaderViewport(source));
        const auto handle=reader->documentHandle();const auto generation=reader->documentGeneration();
        for(const auto &key:{"forms","content"}){const QVariantMap draft{{"synthetic","kept"}};reader->setEditDraft(key,draft);QVERIFY(!origin->transferActiveTabTo(destination).isEmpty());QCOMPARE(reader->editDrafts().value(key).toMap(),draft);QCOMPARE(origin->activeReader(),reader);QCOMPARE(destination->activeReader()->pageCount(),0);reader->setEditDraft(key,{});}
        reader->setNoteDraft("synthetic-note","retained note");QVERIFY(!origin->transferActiveTabTo(destination).isEmpty());QCOMPARE(reader->noteDrafts().value("synthetic-note").toString(),QString("retained note"));reader->clearNoteDraft("synthetic-note");
        for(const auto &property:{"pendingAiReader","pendingDocumentSave","annotationDraft","pendingSignatureImage"}) {
            // Armed artwork is protected through its tool, rather than an orphaned image value.
            if(QByteArray(property)=="pendingSignatureImage"){readerSurfaceForTest(source)->setProperty("fillTool","signature");readerSurfaceForTest(source)->setProperty(property,QVariantMap{{"synthetic",true}});}
            else readerSurfaceForTest(source)->setProperty(property,QByteArray(property)=="pendingAiReader" ? QVariant::fromValue(reader) : QVariant(QVariantMap{{"synthetic",true}}));
            QVERIFY2(!origin->transferActiveTabTo(destination).isEmpty(),property);QCOMPARE(reader->parent(),origin);QCOMPARE(reader->documentHandle(),handle);QCOMPARE(reader->documentGeneration(),generation);
            readerSurfaceForTest(source)->setProperty(property,QVariant::fromValue(nullptr));readerSurfaceForTest(source)->setProperty("fillTool","");
        }
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(source),"showSettings"));auto *settings=source->findChild<QQuickWindow *>("settingsWindow");QVERIFY(settings);QTRY_VERIFY(settings->isVisible());
        QVERIFY(!origin->transferActiveTabTo(destination).isEmpty());QVERIFY(settings->isVisible());QVERIFY(settings->close());QTRY_VERIFY(!settings->isVisible());
        readerSurfaceForTest(source)->setProperty("annotationTool","select");QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(settleReaderViewport(source));
        reader->submit("bookmark_create",{{"page",0},{"title","Do not move this draft"},{"yPt",20}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(reader->hasUnsavedChanges());
        QSignalSpy failures(origin,&WorkspaceController::tabTransferFailed),opened(&windows,&ReaderWindowFactory::windowCreated);origin->detachActiveTab();QCOMPARE(failures.count(),1);QCOMPARE(opened.count(),0);QVERIFY(source->isVisible());
        QFile file(path);QVERIFY(file.open(QIODevice::ReadOnly));QCOMPARE(file.readAll(),original);QCOMPARE(origin->activeReader(),reader);
    }

void ReaderChecks::tabMovesWaitForVaultWritesAndQueuedCacheHitsWithoutAccessingTheSystemVault() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("vault-move.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        auto *vault=new FakeCredentialStore;WorkspaceController origin(nullptr,vault);QQmlApplicationEngine engine;
        engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("workspace",&origin);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto *source=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(source);
        ReaderWindowFactory windows;auto *target=windows.createWindow({},-1,0,false);QVERIFY(target);auto *destination=readerSurfaceForTest(target)->property("session").value<WorkspaceController *>();
        origin.openFile(QUrl::fromLocalFile(path));auto *reader=origin.activeReader();QTRY_VERIFY_WITH_TIMEOUT(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands(),10000);QVERIFY(settleReaderViewport(source));
        const QString account="https://tab-move-vault.invalid/v1";
        vault->write(account,"synthetic-only");QVERIFY(vault->busy());vault->clearSession();QVERIFY(vault->busy());QVERIFY(origin.transferActiveTabTo(destination).contains("credential"));QCOMPARE(reader->parent(),&origin);vault->reply(0);QVERIFY(!vault->busy());
        vault->read(account);vault->read(account);QCOMPARE(vault->requests.size(),2);QVERIFY(vault->busy());vault->reply(1,"synthetic-only");QVERIFY(!vault->busy());
        vault->read(account);QCOMPARE(vault->requests.size(),2);QVERIFY(vault->busy());QVERIFY(origin.transferActiveTabTo(destination).contains("credential"));QCOMPARE(reader->parent(),&origin);QTRY_VERIFY(!vault->busy());
        vault->remove(account);QVERIFY(vault->busy());QVERIFY(origin.transferActiveTabTo(destination).contains("credential"));vault->reply(2);QVERIFY(!vault->busy());
        QCOMPARE(origin.transferActiveTabTo(destination),QString{});QCOMPARE(destination->activeReader(),reader);
    }

void ReaderChecks::tabMovesWaitForTheirPrintJobAndKeepTheOriginalPdfUntouched() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("print-before-move.pdf"),output=scratch.filePath("printed.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        QFile original(path);QVERIFY(original.open(QIODevice::ReadOnly));const auto bytes=original.readAll();original.close();
        ReaderWindowFactory windows;auto *source=windows.createWindow();auto *target=windows.createWindow({},-1,0,false);QVERIFY(source && target);
        auto *origin=readerSurfaceForTest(source)->property("session").value<WorkspaceController *>(),*destination=readerSurfaceForTest(target)->property("session").value<WorkspaceController *>();origin->openFile(QUrl::fromLocalFile(path));auto *reader=origin->activeReader();
        QTRY_VERIFY_WITH_TIMEOUT(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands(),10000);QVERIFY(settleReaderViewport(source));
        auto printer=std::make_shared<QPrinter>(QPrinter::HighResolution);printer->setOutputFormat(QPrinter::PdfFormat);printer->setOutputFileName(output);
        QSignalSpy finished(origin,&WorkspaceController::printFinished);origin->printDocumentToDevice(reader,printer,0,false);
        QVERIFY(origin->transferActiveTabTo(destination).contains("printing"));QCOMPARE(reader->parent(),origin);QVERIFY(source->isVisible());
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(),1,20000);QVERIFY2(finished.first().first().toString().isEmpty(),qPrintable(finished.first().first().toString()));QVERIFY(QFileInfo(output).size()>0);
        QTimer rejector;rejector.setSingleShot(true);bool sawPrintDialog=false;QString moveDuringDialog;
        connect(&rejector,&QTimer::timeout,&rejector,[&]{for(auto *widget:QApplication::topLevelWidgets())if(auto *dialog=qobject_cast<QPrintDialog *>(widget)){sawPrintDialog=true;moveDuringDialog=origin->transferActiveTabTo(destination);dialog->reject();}});
        rejector.start(0);origin->printDocument(reader);rejector.stop();QVERIFY(sawPrintDialog);QVERIFY2(moveDuringDialog.contains("printing"),qPrintable(moveDuringDialog));QCOMPARE(reader->parent(),origin);
        printer->setOutputFileName(path);origin->printDocumentToDevice(reader,printer,0,false);QCOMPARE(finished.count(),2);QVERIFY(finished.last().first().toString().contains("cannot overwrite"));
        QVERIFY(original.open(QIODevice::ReadOnly));QCOMPARE(original.readAll(),bytes);original.close();
        ReaderController printed;printed.openFile(QUrl::fromLocalFile(output));QTRY_VERIFY_WITH_TIMEOUT(printed.pageCount()==1 && !printed.loading() && !printed.pendingCommands(),10000);
        QCOMPARE(origin->transferActiveTabTo(destination),QString{});QCOMPARE(destination->activeReader(),reader);
    }

void ReaderChecks::tabMoveKeepsAiStateAfterPendingVaultAndRunningRequestsAreRefused() {
        MockChatServer server;QVERIFY(server.listen());server.responses.append({{MockChatServer::delta({{"content","Completed answer stays with the same reader"}}),QByteArray("data: [DONE]\n\n")},300});
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("move-ai.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        ReaderWindowFactory windows;QPointer<QQuickWindow> source(windows.createWindow());auto *target=windows.createWindow({},-1,0,false);QVERIFY(source && target);
        auto *origin=readerSurfaceForTest(source)->property("session").value<WorkspaceController *>(),*destination=readerSurfaceForTest(target)->property("session").value<WorkspaceController *>();origin->openFile(QUrl::fromLocalFile(path));auto *reader=origin->activeReader();
        QTRY_VERIFY_WITH_TIMEOUT(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands(),10000);QVERIFY(settleReaderViewport(source));
        readerSurfaceForTest(source)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","move-mock"}});reader->setAiInput("action",0);reader->setAiInput("question","Unsent question is retained");
        auto *panel=source->findChild<QObject *>("aiPanel");QVERIFY(panel);QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));
        QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("plan").toMap().isEmpty() && !reader->pendingCommands(),10000);const auto plan=reader->aiState().value("plan").toMap();
        readerSurfaceForTest(source)->setProperty("credentialReadId",123);readerSurfaceForTest(source)->setProperty("pendingAiReader",QVariant::fromValue(reader));readerSurfaceForTest(source)->setProperty("pendingAiPlan",plan);
        QVERIFY(!origin->transferActiveTabTo(destination).isEmpty());QCOMPARE(reader->parent(),origin);QCOMPARE(server.requests.size(),0);
        // Exercise the production window-level completion connection without reading
        // a system credential. A refused move leaves this intent at its source.
        emit origin->credentials()->finished(123,"read","local",{});
        QTRY_COMPARE_WITH_TIMEOUT(server.requests.size(),1,10000);QTRY_VERIFY(reader->aiState().value("running").toBool());QVERIFY(!origin->transferActiveTabTo(destination).isEmpty());QCOMPARE(reader->parent(),origin);
        QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("running").toBool() && !reader->pendingCommands(),10000);QVERIFY(reader->aiState().value("output").toString().contains("Completed answer"));
        QCOMPARE(server.requests.first().mid(server.requests.first().indexOf("\r\n\r\n")+4),plan.value("parts").toList().first().toMap().value("wire_body").toString().toUtf8());
        QVERIFY(settleReaderViewport(source));const auto state=reader->aiState();const auto generation=reader->documentGeneration();
        QCOMPARE(origin->transferActiveTabTo(destination),QString{});target->show();QVERIFY(source->close());QTRY_VERIFY(source.isNull());QVERIFY(settleReaderViewport(target));
        QCOMPARE(reader->aiState(),state);QCOMPARE(reader->documentGeneration(),generation);QCOMPARE(reader->aiState().value("input").toMap().value("question").toString(),QString("Unsent question is retained"));
        QTest::qWait(200);QCOMPARE(server.requests.size(),1);QCOMPARE(destination->activeReader(),reader);
    }

void ReaderChecks::preparedRequestsKeepTheirWindowSettingsAndNeverSendDuringATabMove_data() {
        QTest::addColumn<bool>("knowledge");QTest::newRow("assistant")<<false;QTest::newRow("document-reading")<<true;
    }

void ReaderChecks::preparedRequestsKeepTheirWindowSettingsAndNeverSendDuringATabMove() {
        QFETCH(bool,knowledge);MockChatServer sourceServer,targetServer;QVERIFY(sourceServer.listen());QVERIFY(targetServer.listen());
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("prepared-move.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        ReaderWindowFactory windows;QPointer<QQuickWindow> source(windows.createWindow());auto *target=windows.createWindow({},-1,0,false);QVERIFY(source && target);
        auto *origin=readerSurfaceForTest(source)->property("session").value<WorkspaceController *>(),*destination=readerSurfaceForTest(target)->property("session").value<WorkspaceController *>();origin->openFile(QUrl::fromLocalFile(path));auto *reader=origin->activeReader();
        QTRY_VERIFY_WITH_TIMEOUT(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands(),10000);QVERIFY(settleReaderViewport(source));
        const QVariantMap sourceSettings{{"baseUrl",sourceServer.baseUrl()},{"model","source-mock"}},targetSettings{{"baseUrl",targetServer.baseUrl()},{"model","target-mock"}};
        readerSurfaceForTest(source)->setProperty("aiSettings",sourceSettings);readerSurfaceForTest(target)->setProperty("aiSettings",targetSettings);
        if(knowledge) {
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(source),"openDocumentReading"));auto *popup=source->findChild<QObject *>("documentReadingPopup");QVERIFY(popup);QTRY_VERIFY(popup->property("visible").toBool());QVERIFY(QMetaObject::invokeMethod(popup,"prepare"));
            QTRY_VERIFY_WITH_TIMEOUT(reader->documentReading().value("phase").toString()=="preview" && !reader->pendingCommands(),10000);QVERIFY(QMetaObject::invokeMethod(popup,"close"));QTRY_VERIFY(!popup->property("visible").toBool());
        } else {
            reader->setAiInput("action",0);reader->setAiInput("question","Retain this unsent draft");auto *panel=source->findChild<QObject *>("aiPanel");QVERIFY(panel);QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_VERIFY_WITH_TIMEOUT(reader->aiState().contains("plan") && !reader->pendingCommands(),10000);
        }
        QVERIFY(settleReaderViewport(source));const auto state=knowledge ? reader->documentReading() : reader->aiState();const auto handle=reader->documentHandle();
        QSignalSpy failed(origin,&WorkspaceController::tabTransferFailed);origin->detachActiveTab();QCOMPARE(failed.count(),1);QVERIFY(failed.first().first().toString().contains("different AI settings"));QCOMPARE(reader->parent(),origin);QVERIFY(source->isVisible());QCOMPARE(knowledge ? reader->documentReading() : reader->aiState(),state);QTRY_COMPARE(WorkspaceController::allWorkspaces().size(),2);
        // Updating the destination is an explicit settings change, not a hidden
        // transport wrapper or a fresh HTTP request during the move.
        readerSurfaceForTest(target)->setProperty("aiSettings",sourceSettings);QCOMPARE(origin->transferActiveTabTo(destination),QString{});QCOMPARE(reader->documentHandle(),handle);QCOMPARE(knowledge ? reader->documentReading() : reader->aiState(),state);
        target->show();QVERIFY(source->close());QTRY_VERIFY(source.isNull());QTest::qWait(150);QCOMPARE(sourceServer.requests.size(),0);QCOMPARE(targetServer.requests.size(),0);QCOMPARE(destination->activeReader(),reader);
    }

void ReaderChecks::tabMovesRevalidateReentrantChangesAndDestruction() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("move-reentrant.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        for(const auto &change:{"draft","target-destroy","source-destroy","new-tab"}) {
            ReaderWindowFactory windows;QPointer<QQuickWindow> source(windows.createWindow()),target(windows.createWindow({},-1,0,false));QVERIFY(source && target);
            QPointer<WorkspaceController> origin(readerSurfaceForTest(source)->property("session").value<WorkspaceController *>()),destination(readerSurfaceForTest(target)->property("session").value<WorkspaceController *>());
            origin->openFile(QUrl::fromLocalFile(path));QPointer<ReaderController> reader(origin->activeReader());QTRY_VERIFY_WITH_TIMEOUT(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands(),10000);QVERIFY(settleReaderViewport(source));
            const auto connection=connect(origin,&WorkspaceController::activeReaderAboutToChange,this,[&]{
                if(QByteArray(change)=="draft")reader->setEditDraft("forms",QVariantMap{{"changed","during callback"}});
                else if(QByteArray(change)=="target-destroy")delete qmlEngine(target);
                else if(QByteArray(change)=="source-destroy")delete qmlEngine(source);
                else {origin->newTab();origin->selectTab(0);origin->closeTab(0);origin->detachActiveTab();}
            });
            const auto error=origin->transferActiveTabTo(destination);QObject::disconnect(connection);
            if(QByteArray(change)=="source-destroy"){QVERIFY(!error.isEmpty());QVERIFY(!origin && !source && !reader);QVERIFY(destination && !destination->activeReader()->pageCount());}
            else if(QByteArray(change)=="target-destroy"){QVERIFY(!error.isEmpty());QVERIFY(!destination && !target);QCOMPARE(origin->activeReader(),reader.data());QCOMPARE(reader->parent(),origin.data());}
            else if(QByteArray(change)=="draft"){QVERIFY(!error.isEmpty());QCOMPARE(origin->activeReader(),reader.data());QCOMPARE(reader->editDrafts().value("forms").toMap().value("changed").toString(),QString("during callback"));}
            else {QVERIFY2(error.isEmpty(),qPrintable(error));QCOMPARE(destination->activeReader(),reader.data());QCOMPARE(origin->tabs().size(),1);QVERIFY(origin->activeReader()!=reader);}
            if(origin)QVERIFY(!origin->tabTransferInProgress());if(destination)QVERIFY(!destination->tabTransferInProgress());
        }
    }

void ReaderChecks::tabMoveFactoryRechecksTheRequestedTabBeforeClosingTheSource() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("move-intent.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        for(const bool destroy:{false,true}) {
            ReaderWindowFactory windows;QPointer<QQuickWindow> source(windows.createWindow());QVERIFY(source);auto *origin=readerSurfaceForTest(source)->property("session").value<WorkspaceController *>();origin->openFile(QUrl::fromLocalFile(path));auto *reader=origin->activeReader();
            QTRY_VERIFY_WITH_TIMEOUT(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands(),10000);QVERIFY(settleReaderViewport(source));QSignalSpy failure(origin,&WorkspaceController::tabTransferFailed);
            connect(&windows,&ReaderWindowFactory::windowCreated,this,[&](QQuickWindow *window){if(destroy)delete qmlEngine(window);else origin->newTab();});origin->detachActiveTab();
            QCOMPARE(failure.count(),1);QVERIFY(source->isVisible());QCOMPARE(reader->parent(),origin);QVERIFY(origin->tabs().first().toMap().value("reader").value<ReaderController *>()==reader);
            QTRY_COMPARE_WITH_TIMEOUT(WorkspaceController::allWorkspaces().size(),1,10000);
        }
    }

void ReaderChecks::aTabMoveDoesNotCloseANewBlankTabCreatedByACompletionListener() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("move-completion.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        ReaderWindowFactory windows;QList<QPointer<QQuickWindow>> created;connect(&windows,&ReaderWindowFactory::windowCreated,this,[&](QQuickWindow *window){created.append(window);});
        QPointer<QQuickWindow> source(windows.createWindow());QVERIFY(source);auto *origin=readerSurfaceForTest(source)->property("session").value<WorkspaceController *>();origin->openFile(QUrl::fromLocalFile(path));auto *reader=origin->activeReader();QTRY_VERIFY_WITH_TIMEOUT(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands(),10000);QVERIFY(settleReaderViewport(source));
        bool reentered=false;QPointer<ReaderController> newBlank;
        connect(origin,&WorkspaceController::tabTransferStateChanged,this,[&]{if(!origin->tabTransferInProgress() && origin->activeReader()!=reader && !reentered){reentered=true;origin->newTab();newBlank=origin->activeReader();origin->closeTab(0);}});
        origin->detachActiveTab();QVERIFY(reentered);QCOMPARE(created.size(),2);QVERIFY(source && source->isVisible());QVERIFY(newBlank && newBlank!=reader);QCOMPARE(origin->tabs().size(),1);QCOMPARE(origin->activeReader(),newBlank.data());
        auto *target=created.last().data();QVERIFY(target && target->isVisible());auto *destination=readerSurfaceForTest(target)->property("session").value<WorkspaceController *>();QCOMPARE(destination->activeReader(),reader);QCOMPARE(reader->parent(),destination);
    }

void ReaderChecks::tabMovesKeepUnlistedPopupInputButAllowTheInvokingTabMenu() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("popup-move.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        ReaderWindowFactory windows;auto *source=windows.createWindow();auto *target=windows.createWindow({},-1,0,false);QVERIFY(source && target);auto *origin=readerSurfaceForTest(source)->property("session").value<WorkspaceController *>(),*destination=readerSurfaceForTest(target)->property("session").value<WorkspaceController *>();
        origin->openFile(QUrl::fromLocalFile(path));auto *reader=origin->activeReader();QTRY_VERIFY_WITH_TIMEOUT(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands(),10000);QVERIFY(settleReaderViewport(source));
        QQmlComponent component(qmlEngine(source));component.setData("import QtQuick; import QtQuick.Controls; Popup { width:240; height:100; modal:true; contentItem:TextField { text:'Unconfirmed popup input' } }",QUrl());
        QScopedPointer<QObject> popup(component.createWithInitialProperties({{"parent",QVariant::fromValue(source->contentItem())}}));QVERIFY2(popup,qPrintable(component.errorString()));
        QVERIFY(QMetaObject::invokeMethod(popup.data(),"open"));QTRY_VERIFY(popup->property("visible").toBool());QVERIFY(!origin->transferActiveTabTo(destination).isEmpty());QCOMPARE(reader->parent(),origin);
        auto *input=popup->property("contentItem").value<QQuickItem *>();QVERIFY(input);QCOMPARE(input->property("text").toString(),QString("Unconfirmed popup input"));
        QVERIFY(QMetaObject::invokeMethod(popup.data(),"close"));QTRY_VERIFY(!popup->property("visible").toBool());popup.reset();
        auto *menu=source->findChild<QObject *>("tabContextMenu");QVERIFY(menu);QVERIFY(openTransferTabMenu(source));QTRY_VERIFY(menu->property("visible").toBool());
        const auto error=origin->transferActiveTabTo(destination);QVERIFY2(error.isEmpty(),qPrintable(error));QCOMPARE(destination->activeReader(),reader);
    }

void ReaderChecks::tabMovesRefuseDuplicatePhysicalFilesAndAnActiveQuit() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("original.pdf"),alias=scratch.filePath("alias.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));QVERIFY(QFile::link(path,alias));
        ReaderWindowFactory windows;auto *source=windows.createWindow();auto *target=windows.createWindow({},-1,0,false);QVERIFY(source && target);auto *origin=readerSurfaceForTest(source)->property("session").value<WorkspaceController *>(),*destination=readerSurfaceForTest(target)->property("session").value<WorkspaceController *>();
        origin->openFile(QUrl::fromLocalFile(path));QTRY_VERIFY_WITH_TIMEOUT(origin->activeReader()->pageCount()==1 && !origin->activeReader()->loading() && !origin->activeReader()->pendingCommands(),10000);
        origin->openFile(QUrl::fromLocalFile(alias));auto *reader=origin->activeReader();QTRY_VERIFY_WITH_TIMEOUT(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands(),10000);QVERIFY(settleReaderViewport(source));
        const auto reason=origin->transferActiveTabTo(destination);QVERIFY(reason.contains("same PDF"));QCOMPARE(origin->tabs().size(),2);QCOMPARE(reader->parent(),origin);
        origin->closeTab(0);QVERIFY(settleReaderViewport(source));reader->submit("bookmark_create",{{"page",0},{"title","Quit review"},{"yPt",20}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        auto *quit=origin->quitCoordinator();origin->requestQuit();QTRY_COMPARE_WITH_TIMEOUT(quit->phase(),QString("prompt"),10000);QVERIFY(origin->transferActiveTabTo(destination).contains("quitting"));QCOMPARE(reader->parent(),origin);quit->cancel();QVERIFY(!quit->busy());
    }

void ReaderChecks::nativeTabsReorderAfterHalfTheirWidthAndKeepReaderOwnership() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());WorkspaceController workspace;QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
        QList<ReaderController *> readers;for(const auto &name:{"first","second","third"}){const auto path=scratch.path()+"/"+name+".pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));workspace.openFile(QUrl::fromLocalFile(path));readers.append(workspace.activeReader());QTRY_COMPARE_WITH_TIMEOUT(readers.last()->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(readers.last()->pendingCommands(),0,10000);}
        QTRY_VERIFY(!readerSurfaceForTest(window)->property("positionRestoring").toBool());QTest::qWait(120);auto order=[&]{QList<ReaderController *> result;for(const auto &tab:workspace.tabs())result.append(tab.toMap().value("reader").value<ReaderController *>());return result;};
        auto drag=[&](int index,double grab,double distance,bool escape){auto *surface=visualItem(window->contentItem(),"tabSurface"+QString::number(index));if(!surface)return false;const auto start=surface->mapToScene(QPointF(grab,15)).toPoint();QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,start);QTest::mouseMove(window,start+QPoint(qRound(distance),0),20);if(distance>surface->parentItem()->width()/2 && qEnvironmentVariableIsSet("LYRA_READER_TAB_SNAPSHOT")){QTest::qWait(40);if(!window->grabWindow().save(qEnvironmentVariable("LYRA_READER_TAB_SNAPSHOT")))return false;}if(escape)QTest::keyClick(window,Qt::Key_Escape);QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,start+QPoint(qRound(distance),0));return true;};
        auto *first=visualItem(window->contentItem(),"readerTab0");QVERIFY(first);const auto half=first->width()/2;QVERIFY(drag(0,5,half-2,false));QCOMPARE(order(),readers);QCOMPARE(workspace.activeReader(),readers[2]);
        QVERIFY(drag(0,5,half+2,false));QTRY_COMPARE(order(),QList<ReaderController *>({readers[1],readers[0],readers[2]}));QCOMPARE(workspace.activeReader(),readers[0]);QTRY_COMPARE_WITH_TIMEOUT(readers[0]->pendingCommands(),0,10000);QTRY_VERIFY(!readerSurfaceForTest(window)->property("positionRestoring").toBool());QTest::qWait(160);
        auto *surface=visualItem(window->contentItem(),"tabSurface1");QVERIFY(surface);QVERIFY(drag(1,surface->width()-5,-half-2,false));QTRY_COMPARE(order(),readers);QCOMPARE(workspace.activeReader(),readers[0]);
        QVERIFY(drag(2,5,-half-2,true));QCOMPARE(visualItem(window->contentItem(),"tabSurface2")->property("cursorShape").toInt(),int(Qt::ArrowCursor));QCOMPARE(order(),readers);QCOMPARE(workspace.activeReader(),readers[0]);
        auto *keyboard=visualItem(window->contentItem(),"tabSurface0");QVERIFY(keyboard);keyboard->forceActiveFocus();QTest::keyClick(window,Qt::Key_Right,Qt::AltModifier|Qt::ShiftModifier);QTRY_COMPARE(order(),QList<ReaderController *>({readers[1],readers[0],readers[2]}));QCOMPARE(workspace.activeReader(),readers[0]);
        readers[0]->submit("bookmark_create",{{"page",0},{"title","Retained while reordered"},{"yPt",24}});QTRY_COMPARE_WITH_TIMEOUT(readers[0]->pendingCommands(),0,10000);QVERIFY(readers[0]->hasUnsavedChanges());workspace.saveViewState(readers[0],{{"page",0},{"zoom",1.5},{"y",71}});QVERIFY(workspace.moveTab(readers[0],nullptr));QCOMPARE(workspace.activeReader(),readers[0]);QVERIFY(readers[0]->hasUnsavedChanges());QCOMPARE(workspace.viewState(readers[0]).value("y").toInt(),71);QCOMPARE(readers[0]->data().value("marks").toMap().value("bookmarks").toList().first().toMap().value("title").toString(),QString("Retained while reordered"));QVERIFY(!workspace.moveTab(readers[0],nullptr));QVERIFY(!workspace.moveTab(nullptr,readers[0]));
    }

void ReaderChecks::nativeTabDropInsertsAnInactiveReaderAndRejectsUnclaimedOrCancelledOffers() {
        QTemporaryDir scratch;
        QVERIFY(scratch.isValid());
        ReaderWindowFactory windows;
        auto *source=windows.createWindow();
        auto *target=windows.createWindow();
        QVERIFY(source && target);
        auto *origin=readerSurfaceForTest(source)->property("session").value<WorkspaceController *>();
        auto *destination=readerSurfaceForTest(target)->property("session").value<WorkspaceController *>();

        QList<ReaderController *> readers;
        for (const auto &name:{"incoming","retained","first-target","active-target"}) {
            auto *workspace=readers.size()<2 ? origin : destination;
            const auto path=scratch.filePath(QString(name)+".pdf");
            QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
            workspace->openFile(QUrl::fromLocalFile(path));
            auto *opened=workspace->activeReader();
            QTRY_VERIFY_WITH_TIMEOUT(opened->pageCount()==1 && !opened->pendingCommands(),10000);
            readers.append(opened);
        }
        auto *reader=readers[0];
        auto *sourceActive=readers[1];
        auto *targetFirst=readers[2];
        const auto generation=reader->documentGeneration();
        const auto handle=reader->documentHandle();
        destination->saveViewState(targetFirst,{{"page",0},{"zoom",1.25}});
        origin->saveViewState(reader,{{"page",0},{"zoom",1.45}});
        const auto carriedView=origin->viewState(reader);
        QVERIFY(settleReaderViewport(source));
        QVERIFY(settleReaderViewport(target));
        auto *strip=visualItem(target->contentItem(),"tabStripDropArea");
        QVERIFY(strip && strip->width()>100);
        const auto position=strip->mapToScene(QPointF(15,22)).toPoint();
        QString refusal;
        const auto dropOnStrip=[&](const QString &token) {
            QMimeData payload;
            payload.setData("application/x-lyrareader-tab",token.toUtf8());
            QDragEnterEvent enter(position,Qt::MoveAction,&payload,Qt::LeftButton,Qt::NoModifier);
            QCoreApplication::sendEvent(target,&enter);
            if (!enter.isAccepted()) {
                refusal=QStringLiteral("Tab strip rejected entry at %1,%2").arg(position.x()).arg(position.y());
                QDragLeaveEvent leave;
                QCoreApplication::sendEvent(target,&leave);
                return false;
            }
            QDropEvent drop(position,Qt::MoveAction,&payload,Qt::NoButton,Qt::NoModifier);
            QCoreApplication::sendEvent(target,&drop);
            refusal=QStringLiteral("Tab strip rejected drop, action %1").arg(int(drop.dropAction()));
            return drop.isAccepted() && drop.dropAction()==Qt::MoveAction;
        };

        auto token=origin->prepareNativeTabDrag(reader);
        QVERIFY(!token.isEmpty());
        QVERIFY(!dropOnStrip(token+"foreign"));
        QVERIFY(destination->acceptsNativeTabDrag(token,false));
        QVERIFY2(dropOnStrip(token),qPrintable(refusal));
        QCOMPARE(reader->parent(),origin);
        origin->finishNativeTabDrag(token,false);
        QTest::qWait(20);
        QCOMPARE(reader->parent(),origin);
        QVERIFY(!dropOnStrip(token));

        QSignalSpy sourceChange(origin,&WorkspaceController::activeReaderAboutToChange);
        QSignalSpy reset(reader,&ReaderController::documentReset);
        token=origin->prepareNativeTabDrag(reader);
        QVERIFY2(dropOnStrip(token),qPrintable(refusal));
        origin->finishNativeTabDrag(token,true);
        QCOMPARE(reader->parent(),origin);
        QTRY_COMPARE(reader->parent(),destination);
        QCOMPARE(sourceChange.count(),0);
        QCOMPARE(origin->activeReader(),sourceActive);
        QCOMPARE(origin->activeIndex(),0);
        QCOMPARE(destination->tabs()[0].toMap().value("reader").value<ReaderController *>(),reader);
        QCOMPARE(destination->tabs()[1].toMap().value("reader").value<ReaderController *>(),targetFirst);
        QCOMPARE(destination->tabs()[2].toMap().value("reader").value<ReaderController *>(),readers[3]);
        QCOMPARE(destination->activeReader(),reader);
        QCOMPARE(reader->documentHandle(),handle);
        QCOMPARE(reader->documentGeneration(),generation);
        QCOMPARE(destination->viewState(reader),carriedView);
        QCOMPARE(destination->viewState(targetFirst).value("zoom").toDouble(),1.25);
        QCOMPARE(reset.count(),0);
    }

void ReaderChecks::nativeTabDropDetachesOnlyOnItsExplicitTargetAndRechecksStaleHits() {
        QTemporaryDir scratch;
        QVERIFY(scratch.isValid());
        ReaderWindowFactory windows;
        QPointer<QQuickWindow> source(windows.createWindow());
        auto *other=windows.createWindow();
        QVERIFY(source && other);
        auto *origin=readerSurfaceForTest(source)->property("session").value<WorkspaceController *>();
        auto *destination=readerSurfaceForTest(other)->property("session").value<WorkspaceController *>();
        const auto path=scratch.filePath("detach.pdf");
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        origin->openFile(QUrl::fromLocalFile(path));
        auto *reader=origin->activeReader();
        QTRY_VERIFY_WITH_TIMEOUT(reader->pageCount()==1 && !reader->pendingCommands(),10000);
        QVERIFY(settleReaderViewport(source));
        auto *chrome=visualItem(source->contentItem(),"readerChrome");
        auto *detach=visualItem(source->contentItem(),"tabDetachDropArea");
        QVERIFY(chrome && detach);
        if (QGuiApplication::platformName()==QStringLiteral("offscreen")) {
            auto *tab=visualItem(source->contentItem(),"tabSurface0");
            QVERIFY(tab);
            const auto at=tab->mapToScene(QPointF(25,15)).toPoint();
            QSignalSpy gesture(chrome,SIGNAL(nativeTabTokenChanged()));
            QTest::mousePress(source,Qt::LeftButton,Qt::NoModifier,at);
            QTimer::singleShot(80,source,[window=source] {
                if(window)QTest::keyClick(window,Qt::Key_Escape);
            });
            QTest::mouseMove(source,at+QPoint(0,66),20);
            QTest::mouseRelease(source,Qt::LeftButton,Qt::NoModifier,at+QPoint(0,66));
            QTRY_COMPARE_WITH_TIMEOUT(gesture.count(),2,1000);
            QVERIFY(!origin->nativeTabDragInProgress());
            QVERIFY(!detach->isVisible());
            QCOMPARE(reader->parent(),origin);
        }
        QSignalSpy failures(origin,&WorkspaceController::tabTransferFailed);
        auto token=origin->prepareNativeTabDrag(reader);
        QVERIFY(!token.isEmpty());
        QVERIFY(!destination->queueNativeTabDrop(token,nullptr,true));
        QVERIFY(destination->queueNativeTabDrop(token,destination->activeReader(),false));
        destination->newTab();
        origin->finishNativeTabDrag(token,true);
        QTRY_COMPARE(failures.count(),1);
        QCOMPARE(reader->parent(),origin);

        QSignalSpy created(&windows,&ReaderWindowFactory::windowCreated);
        token=origin->prepareNativeTabDrag(reader);
        QVERIFY(!token.isEmpty());
        origin->finishNativeTabDrag(token,true);
        QTest::qWait(20);
        QCOMPARE(created.count(),0);
        QVERIFY(source);

        token=origin->prepareNativeTabDrag(reader);
        QVERIFY(!token.isEmpty());
        QVERIFY(chrome->setProperty("nativeTabToken",token));
        QTRY_VERIFY(detach->isVisible() && detach->width()>100);
        QVERIFY(!source->close());
        const auto position=detach->mapToScene(QPointF(detach->width()/2,detach->height()/2)).toPoint();
        QMimeData payload;
        payload.setData("application/x-lyrareader-tab",token.toUtf8());
        QDragEnterEvent enter(position,Qt::MoveAction,&payload,Qt::LeftButton,Qt::NoModifier);
        QCoreApplication::sendEvent(source,&enter);
        QVERIFY(enter.isAccepted());
        QDropEvent drop(position,Qt::MoveAction,&payload,Qt::NoButton,Qt::NoModifier);
        QCoreApplication::sendEvent(source,&drop);
        QVERIFY(drop.isAccepted());
        QVERIFY(chrome->setProperty("nativeTabToken",QString{}));
        origin->finishNativeTabDrag(token,true);
        QTRY_COMPARE(created.count(),1);
        QTRY_VERIFY(source.isNull());
        auto *newWindow=created.first().first().value<QQuickWindow *>();
        QVERIFY(newWindow && newWindow->isVisible());
        QCOMPARE(readerSurfaceForTest(newWindow)->property("session").value<WorkspaceController *>()->activeReader(),reader);
        QCOMPARE(newWindow->flags() & Qt::WindowType_Mask,Qt::Window);
    }

void ReaderChecks::contentDraftAppliesBeforeAnInactiveTabIsReordered() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());WorkspaceController workspace;QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
        QList<ReaderController *> readers;for(const auto &name:{"first","second"}){const auto path=scratch.path()+"/"+name+".pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));workspace.openFile(QUrl::fromLocalFile(path));readers.append(workspace.activeReader());QTRY_COMPARE_WITH_TIMEOUT(readers.last()->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(readers.last()->pendingCommands(),0,10000);}workspace.selectTab(0);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setSecondaryRow",Q_ARG(QVariant,"edit"),Q_ARG(QVariant,false)));QTRY_COMPARE_WITH_TIMEOUT(readers[0]->pendingCommands(),0,10000);QVariantMap item;for(const auto &value:readers[0]->data().value("content_objects").toMap().value("items").toList())if(value.toMap().value("can_edit_text").toBool()){item=value.toMap();break;}QVERIFY(!item.isEmpty());auto *editor=window->findChild<QObject *>("contentEditing");QVERIFY(editor);
        QVERIFY(QMetaObject::invokeMethod(editor,"editText",Q_ARG(QVariant,item),Q_ARG(QVariant,0)));QVERIFY(QMetaObject::invokeMethod(editor,"changeText",Q_ARG(QVariant,"Reorder draft")));const QVariant font=QVariantMap{{"font","Helvetica"},{"size",12}};QVERIFY(QMetaObject::invokeMethod(editor,"changeStyle",Q_ARG(QVariant,font)));QVERIFY(readers[0]->hasEditDrafts());
        const auto source=QVariant::fromValue(readers[1]),before=QVariant::fromValue(readers[0]);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"reorderReaderTab",Q_ARG(QVariant,source),Q_ARG(QVariant,before),Q_ARG(QVariant,false)));QCOMPARE(workspace.activeReader(),readers[0]);QTRY_COMPARE_WITH_TIMEOUT(workspace.activeReader(),readers[1],15000);QCOMPARE(workspace.tabs().first().toMap().value("reader").value<ReaderController *>(),readers[1]);QTRY_COMPARE_WITH_TIMEOUT(readers[0]->pendingCommands(),0,10000);QVERIFY(!readers[0]->hasEditDrafts());QVERIFY(readers[0]->hasUnsavedChanges());readers[0]->requestText(0);QTRY_COMPARE_WITH_TIMEOUT(readers[0]->pendingCommands(),0,10000);QVERIFY(readers[0]->textPages().value("0").toMap().value("text").toString().contains("Reorder draft"));
    }

void ReaderChecks::qmlPreferencesPersistAsValuesAcrossAProcessRestart() {
        WorkspaceController workspace;
        if(qEnvironmentVariableIsSet("LYRA_READER_CHECK_PREF_CHILD")) {
            QCOMPARE(workspace.focusModeBorder(),false);
            const auto value=workspace.preference("syntheticPreference").toMap();QCOMPARE(value.value("width").toInt(),580);QCOMPARE(value.value("height").toInt(),620);QCOMPARE(value.value("nested").toMap().value("values").toList(),QVariantList({1,2}));return;
        }
        QSettings stored;const QString borderKey="reader/preferences/showFocusModeBorder";const auto previous=stored.value(borderKey);
        const auto restore=qScopeGuard([&]{QSettings saved;if(previous.isValid())saved.setValue(borderKey,previous);else saved.remove(borderKey);});
        QVERIFY(workspace.applyFocusModeBorder(false));
        QJSEngine js;const auto value=js.evaluate("({width:580,height:620,nested:{values:[1,2]}})");QVERIFY(!value.isError());workspace.setPreference("syntheticPreference",QVariant::fromValue(value));QSettings settings;settings.sync();QCOMPARE(settings.status(),QSettings::NoError);
        auto directory=QFileInfo(settings.fileName()).absoluteDir();QVERIFY(directory.cdUp());auto env=QProcessEnvironment::systemEnvironment();env.insert("LYRA_READER_CHECK_PREF_CHILD","1");env.insert("LYRA_READER_CHECK_SETTINGS_ROOT",directory.absolutePath());QProcess child;child.setProcessEnvironment(env);child.start(QCoreApplication::applicationFilePath(),{root,"qmlPreferencesPersistAsValuesAcrossAProcessRestart"});QVERIFY(child.waitForFinished(10000));QCOMPARE(child.exitStatus(),QProcess::NormalExit);QVERIFY2(child.exitCode()==0,child.readAllStandardOutput().constData());
    }

void ReaderChecks::reduceMotionSurvivesRestart() {
    const QString key = "reader/preferences/reduceMotion";
    const auto role = qEnvironmentVariable("LYRA_READER_CHECK_MOTION_VALUE");
    if (!role.isEmpty()) {
        QSettings settings;
        QCOMPARE(settings.value(key).toString(), role);
        NativeCorpus::Viewer view;
        QVERIFY(view.window);
        auto *pane = readerSurfaceForTest(view.window);
        QVERIFY(pane);
        QCOMPARE(pane->property("reduceMotion").toBool(), role == "true");
        settings.sync();
        QCOMPARE(settings.value(key).toString(), role);
        return;
    }

    QTemporaryDir scratch;
    QVERIFY(scratch.isValid());
    const QFileInfo original(QSettings().fileName());
    const auto path = scratch.filePath(original.dir().dirName() + "/" + original.fileName());
    for (const QString &value : {QString("false"), QString("true"), QString("future")}) {
        QSettings seed(path, QSettings::IniFormat);
        seed.setValue(key, value == "future" ? QVariant(value) : QVariant(value == "true"));
        seed.sync();
        QCOMPARE(seed.status(), QSettings::NoError);
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert("LYRA_READER_CHECK_SETTINGS_ROOT", scratch.path());
        env.insert("LYRA_READER_CHECK_MOTION_VALUE", value);
        QProcess child;
        child.setProcessEnvironment(env);
        child.setProcessChannelMode(QProcess::MergedChannels);
        child.start(QCoreApplication::applicationFilePath(), {root, "reduceMotionSurvivesRestart"});
        QVERIFY(child.waitForFinished(20000));
        QCOMPARE(child.exitStatus(), QProcess::NormalExit);
        QVERIFY2(child.exitCode() == 0, child.readAll().constData());
    }
}

void ReaderChecks::readingPresetActionsUpdateDocumentsAndEmptyWindows_data() {
        QTest::addColumn<QString>("preset");QTest::addColumn<QString>("appearance");QTest::addColumn<int>("mode");
        QTest::newRow("original")<<QString("original")<<QString("light")<<0;
        QTest::newRow("warm")<<QString("warm")<<QString("light")<<1;
        QTest::newRow("night")<<QString("night")<<QString("dark")<<2;
        QTest::newRow("night-white")<<QString("nightWhite")<<QString("dark")<<0;
    }

void ReaderChecks::readingPresetActionsUpdateDocumentsAndEmptyWindows() {
        QFETCH(QString,preset);QFETCH(QString,appearance);QFETCH(int,mode);
        ReadingPreferenceGuard preferences;NativeCorpus::Viewer view,empty;QVERIFY(view.window && empty.window);
        const auto catalog=view.workspace.property("readingPresets").toList();QCOMPARE(catalog.size(),4);
        MockChatServer server;QVERIFY(server.listen());
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("reading-presets.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        QFile file(path);QVERIFY(file.open(QIODevice::ReadOnly));const auto original=file.readAll();file.close();
        view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==1 && !reader->pendingCommands());QVERIFY(settleReaderViewport(view.window));QVERIFY(settleRasterWork(reader));
        readerSurfaceForTest(view.window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic-reading-presets"}});
        const auto readConfig=[&]{const auto value=readerSurfaceForTest(view.window)->property("aiSettings");return value.metaType()==QMetaType::fromType<QJSValue>() ? value.value<QJSValue>().toVariant().toMap() : value.toMap();};const auto config=readConfig();const auto generation=reader->documentGeneration();const auto rasters=reader->completedRasters();
        auto *entry=view.window->findChild<QQuickItem *>("paperPreset_"+preset);QVERIFY(entry);
        QVERIFY(QMetaObject::invokeMethod(entry,"clicked"));
        for(auto *window:{view.window,empty.window}) {
            QTRY_COMPARE(readerSurfaceForTest(window)->property("paperAppearance").toString(),preset);QTRY_COMPARE(readerSurfaceForTest(window)->property("appearance").toString(),appearance);
        }
        QTRY_VERIFY(entry->property("selected").toBool());QCOMPARE(PaperAppearance::mode(preset),mode);
        if(mode==0) {
            const QColor source=QColor::fromRgbF(.2,.7,.4,.3);QCOMPARE(PaperAppearance::displayColor(source,mode),source);
            QCOMPARE(reader->paperBackground(preset),QColor(Qt::white));
        }
        QTest::qWait(120);QVERIFY(settleRasterWork(reader));QCOMPARE(reader->completedRasters(),rasters);QCOMPARE(reader->documentGeneration(),generation);QVERIFY(!reader->hasUnsavedChanges());
        QCOMPARE(readConfig(),config);QCOMPARE(server.requests.size(),0);QCOMPARE(empty.workspace.activeReader()->pageCount(),0);
        QCOMPARE(view.workspace.preference("paper").toString(),preset);QCOMPARE(view.workspace.preference("appearance").toString(),appearance);
        {NativeCorpus::Viewer reopened;QVERIFY(reopened.window);QCOMPARE(readerSurfaceForTest(reopened.window)->property("paperAppearance").toString(),preset);QCOMPARE(readerSurfaceForTest(reopened.window)->property("appearance").toString(),appearance);}
        const auto snapshot=qEnvironmentVariable("LYRA_READER_READING_PRESET_EVIDENCE");if(!snapshot.isEmpty())QVERIFY(view.window->grabWindow().save(snapshot+"-"+preset+".png"));
        QVariant accepted;QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"applyReadingPreset",Q_RETURN_ARG(QVariant,accepted),Q_ARG(QVariant,"unsupported-future-preset")));QVERIFY(!accepted.toBool());QCOMPARE(view.workspace.preference("paper").toString(),preset);
        QVERIFY(file.open(QIODevice::ReadOnly));QCOMPARE(file.readAll(),original);
    }

void ReaderChecks::settingsReasoningControlsNameTheirValuesAndRevealKeyboardFocus_data() {
        QTest::addColumn<QString>("route");QTest::addColumn<bool>("dark");for(bool dark:{false,true})for(const auto *route:{"labels","missing","unknown-string","unknown-bool","unknown-null","unknown-object","choose-wire-values","cancel","keyboard-reveal","newer-window"})QTest::newRow(qPrintable(QString(route)+(dark?"-dark":"-light")))<<QString(route)<<dark;
    }

void ReaderChecks::settingsReasoningControlsNameTheirValuesAndRevealKeyboardFocus() {
        QFETCH(QString,route);QFETCH(bool,dark);QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign|Required property).*"));ReadingPreferenceGuard preferences;ChatGptPreferenceGuard profileGuard;QSettings saved;saved.setValue("chatGptPlan/connectionMode","apiKey");saved.remove("chatGptPlan/accounts");saved.sync();
        MockChatServer sentinel;QVERIFY(sentinel.listen());auto *vault=new FakeCredentialStore;WorkspaceController workspace(nullptr,vault);QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
        const QVariant futureMode=route=="unknown-bool" ? QVariant(false) : route=="unknown-null" ? QVariant::fromValue(nullptr) : route=="unknown-object" ? QVariant(QVariantMap{{"future","keep"}}) : QVariant("future-mode");const bool unknown=route.startsWith("unknown");
        QVariantMap original{{"baseUrl",sentinel.baseUrl()},{"model","synthetic-settings-only"},{"reasoningMode",unknown?futureMode:QVariant("default")},{"reasoningEncoding",unknown?QVariant("future-encoding"):QVariant("none")},{"opaque",QVariantMap{{"keep",true}}}};if(route=="missing"){original.remove("reasoningMode");original.remove("reasoningEncoding");}workspace.setPreference("ai",original);readerSurfaceForTest(window)->setProperty("aiSettings",original);readerSurfaceForTest(window)->setProperty("appearance",dark?"dark":"light");
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showSettings"));auto *settings=window->findChild<QQuickWindow *>("settingsWindow");QVERIFY(settings);QTRY_VERIFY(settings->isVisible());QVERIFY(QMetaObject::invokeMethod(settings,"selectPage",Q_ARG(QVariant,"ai")));settings->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),settings);
        std::function<QQuickItem *(QQuickItem *,const QString &,const QString &)> find=[&](QQuickItem *item,const QString &name,const QString &first)->QQuickItem * {if(item->objectName()==name)return item;if(!first.isEmpty() && item->inherits("QQuickComboBox") && item->property("model").toStringList().value(0)==first)return item;if(name=="settingsPageGap" && item->inherits("QQuickSpinBox"))return item;for(auto *child:item->childItems())if(auto *found=find(child,name,first))return found;return nullptr;};
        auto *mode=find(settings->contentItem(),"settingsReasoningMode","default"),*encoding=find(settings->contentItem(),"settingsReasoningEncoding","none"),*gap=find(settings->contentItem(),"settingsPageGap",QString{});QVERIFY(mode && encoding && gap);
        const auto currentSettings=[&]{const auto value=readerSurfaceForTest(window)->property("aiSettings");return value.metaType()==QMetaType::fromType<QJSValue>()?value.value<QJSValue>().toVariant().toMap():value.toMap();};
        if(route=="labels") {
            for(const auto &entry:QList<QPair<QQuickItem *,QString>>{{mode,"AI reasoning"},{encoding,"AI reasoning encoding"},{gap,"Page gap in points"}}){auto *interface=QAccessible::queryAccessibleInterface(entry.first);QVERIFY(interface);QCOMPARE(interface->text(QAccessible::Name),entry.second);}
            QCOMPARE(mode->property("currentText").toString(),QString("Provider default (send nothing)"));QCOMPARE(encoding->property("currentText").toString(),QString("None"));
            QCOMPARE(QAccessible::queryAccessibleInterface(mode)->text(QAccessible::Description),QString("Provider default (send nothing)"));QCOMPARE(QAccessible::queryAccessibleInterface(encoding)->text(QAccessible::Description),QString("None"));
        } else if(route=="missing") {
            QCOMPARE(mode->property("currentIndex").toInt(),0);QCOMPARE(encoding->property("currentIndex").toInt(),0);QVERIFY(QMetaObject::invokeMethod(settings,"save"));QCOMPARE(currentSettings(),original);QCOMPARE(workspace.preference("ai",{}).toMap(),original);
        } else if(unknown) {
            QCOMPARE(mode->property("currentIndex").toInt(),-1);QCOMPARE(encoding->property("currentIndex").toInt(),-1);QVERIFY(mode->property("displayText").toString().contains("Unrecognized"));QVERIFY(encoding->property("displayText").toString().contains("Unrecognized"));
            QVERIFY(QMetaObject::invokeMethod(settings,"save"));QCOMPARE(currentSettings(),original);QCOMPARE(workspace.preference("ai",{}).toMap(),original);
        } else if(route=="choose-wire-values") {
            mode->forceActiveFocus();QTRY_VERIFY(mode->hasActiveFocus());QTest::keyClick(settings,Qt::Key_Home);QTest::keyClick(settings,Qt::Key_Down);QTest::keyClick(settings,Qt::Key_Down);QTRY_COMPARE(mode->property("currentIndex").toInt(),2);
            auto *modeInterface=QAccessible::queryAccessibleInterface(mode);QVERIFY(modeInterface);QCOMPARE(modeInterface->text(QAccessible::Description),QString("Low effort"));
            encoding->forceActiveFocus();QTRY_VERIFY(encoding->hasActiveFocus());QTest::keyClick(settings,Qt::Key_Home);QTest::keyClick(settings,Qt::Key_Down);QTest::keyClick(settings,Qt::Key_Down);QTRY_COMPARE(encoding->property("currentIndex").toInt(),2);QVERIFY(QMetaObject::invokeMethod(settings,"save"));QCOMPARE(currentSettings().value("reasoningMode").toString(),QString("low"));QCOMPARE(currentSettings().value("reasoningEncoding").toString(),QString("reasoning_effort"));QCOMPARE(currentSettings().value("opaque"),original.value("opaque"));
        } else if(route=="newer-window") {
            auto newer=original;newer.insert("reasoningMode","high");newer.insert("reasoningEncoding","output_config");workspace.setPreference("ai",newer);readerSurfaceForTest(window)->setProperty("aiSettings",newer);QVERIFY(QMetaObject::invokeMethod(settings,"save"));QCOMPARE(currentSettings(),newer);QCOMPARE(workspace.preference("ai",{}).toMap(),newer);
        } else if(route=="cancel") {
            mode->setProperty("currentIndex",3);encoding->setProperty("currentIndex",2);QTest::keyClick(settings,Qt::Key_Escape);QTRY_VERIFY(!settings->isVisible());QCOMPARE(currentSettings(),original);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showSettings"));QTRY_VERIFY(settings->isVisible());QCOMPARE(mode->property("currentIndex").toInt(),0);QCOMPARE(encoding->property("currentIndex").toInt(),0);
        } else {
            settings->resize(360,320);auto *scroll=visualItem(settings->contentItem(),"settingsScroll");QVERIFY(scroll);auto *flick=scroll->property("contentItem").value<QQuickItem *>();QVERIFY(flick);flick->setProperty("contentY",0);
            mode->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(mode->hasActiveFocus());QTRY_VERIFY_WITH_TIMEOUT(mode->mapRectToItem(flick,mode->boundingRect()).top()>=-1 && mode->mapRectToItem(flick,mode->boundingRect()).bottom()<=flick->height()+1,3000);
            for(int step=0;step<10 && !encoding->hasActiveFocus();++step)QTest::keyClick(settings,Qt::Key_Tab);QVERIFY(encoding->hasActiveFocus());QTRY_VERIFY(encoding->mapRectToItem(flick,encoding->boundingRect()).bottom()<=flick->height()+1);QVERIFY(flick->property("contentY").toDouble()>0);
        }
        const auto capture=qEnvironmentVariable("LYRA_READER_SETTINGS_CONTROLS_EVIDENCE");
        if(!capture.isEmpty() && settings->isVisible() && (route=="labels" || route=="keyboard-reveal")) {
            mode->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(mode->hasActiveFocus());auto *scroll=visualItem(settings->contentItem(),"settingsScroll");QVERIFY(scroll);auto *flick=scroll->property("contentItem").value<QQuickItem *>();QVERIFY(flick);QTRY_VERIFY(mode->mapRectToItem(flick,mode->boundingRect()).bottom()<=flick->height()+1);QSignalSpy frames(settings,&QQuickWindow::frameSwapped);settings->update();QTRY_VERIFY(settings->isExposed() && !frames.isEmpty());QVERIFY(settings->grabWindow().save(capture+"-"+route+(dark?"-dark.png":"-light.png")));
        }
        QCOMPARE(sentinel.requests.size(),0);QVERIFY(settings->close());
    }

void ReaderChecks::generationSettingsKeepProviderDefaultsUnknownValuesAndNewerDrafts_data() {
        QTest::addColumn<QString>("route");QTest::addColumn<bool>("dark");for(bool dark:{false,true})for(const char *route:{"missing","null","configured","unknown-bool","unknown-object","outside-editor","keyboard-custom","keyboard-default","cancel","newer-window"})QTest::newRow(qPrintable(QString(route)+(dark?"-dark":"-light")))<<QString(route)<<dark;
    }

void ReaderChecks::generationSettingsKeepProviderDefaultsUnknownValuesAndNewerDrafts() {
        QFETCH(QString,route);QFETCH(bool,dark);QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign|Required property).*"));ReadingPreferenceGuard preferences;ChatGptPreferenceGuard profiles;QSettings saved;saved.setValue("chatGptPlan/connectionMode","apiKey");saved.remove("chatGptPlan/accounts");saved.sync();MockChatServer sentinel;QVERIFY(sentinel.listen());auto *vault=new FakeCredentialStore;WorkspaceController workspace(nullptr,vault);QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);readerSurfaceForTest(window)->setProperty("appearance",dark?"dark":"light");
        QVariantMap original{{"baseUrl",sentinel.baseUrl()},{"model","synthetic-settings-only"},{"reasoningMode","default"},{"reasoningEncoding","none"},{"opaque",QVariantMap{{"keep",true}}}};const bool configured=route=="configured" || route=="keyboard-default" || route=="cancel" || route=="newer-window";
        if(configured){original.insert("temperature",.35);original.insert("maxTokens",1024);}else if(route=="null"){original.insert("temperature",QVariant::fromValue(nullptr));original.insert("maxTokens",QVariant::fromValue(nullptr));}else if(route=="unknown-bool"){original.insert("temperature",false);original.insert("maxTokens",true);}else if(route=="unknown-object"){original.insert("temperature",QVariantMap{{"future",1}});original.insert("maxTokens","future-limit");}else if(route=="outside-editor"){original.insert("temperature",3.);original.insert("maxTokens",16384);}
        workspace.setPreference("ai",original);readerSurfaceForTest(window)->setProperty("aiSettings",original);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showSettings"));auto *settings=window->findChild<QQuickWindow *>("settingsWindow");QVERIFY(settings);QVERIFY(QMetaObject::invokeMethod(settings,"selectPage",Q_ARG(QVariant,"ai")));QTRY_VERIFY(settings->isVisible());settings->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),settings);QVERIFY(settings->property("generationSeedsReady").toBool());const auto seeds=workspace.generationDefaults();QVERIFY(qAbs(seeds.value("temperature").toDouble()-.2)<1e-6);QCOMPARE(seeds.value("max_tokens").toInt(),900);
        auto *useTemperature=visualItem(settings->contentItem(),"settingsUseTemperature"),*temperature=visualItem(settings->contentItem(),"settingsTemperature"),*useTokens=visualItem(settings->contentItem(),"settingsUseMaxTokens"),*tokens=visualItem(settings->contentItem(),"settingsMaxTokens");QVERIFY(useTemperature && temperature && useTokens && tokens);const auto toggle=[&](QQuickItem *item){item->forceActiveFocus(Qt::TabFocusReason);if(!QTest::qWaitFor([&]{return item->hasActiveFocus();},3000))return false;QTest::keyClick(settings,Qt::Key_Space);return true;};
        const bool unknown=route.startsWith("unknown") || route=="outside-editor";QCOMPARE(settings->property("unknownTemperature").toBool(),unknown);QCOMPARE(settings->property("unknownMaxTokens").toBool(),unknown);QCOMPARE(useTemperature->property("checked").toBool(),configured || unknown);QCOMPARE(useTokens->property("checked").toBool(),configured || unknown);
        if(configured){QCOMPARE(temperature->property("value").toDouble(),.35);QCOMPARE(tokens->property("value").toInt(),1024);}else if(!unknown){QVERIFY(!temperature->isEnabled());QVERIFY(!tokens->isEnabled());}
        const auto capture=qEnvironmentVariable("LYRA_READER_GENERATION_EVIDENCE");
        if(!capture.isEmpty() && (route=="missing" || route=="configured" || route=="unknown-bool")) {
            useTemperature->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(useTemperature->hasActiveFocus());auto *scroll=visualItem(settings->contentItem(),"settingsScroll");QVERIFY(scroll);auto *flick=scroll->property("contentItem").value<QQuickItem *>();QVERIFY(flick);flick->setProperty("contentY",qMax(0.0,flick->property("contentHeight").toDouble()-flick->height()));QSignalSpy frames(settings,&QQuickWindow::frameSwapped);settings->update();QTRY_VERIFY(settings->isExposed() && !frames.isEmpty());QVERIFY(settings->grabWindow().save(capture+"-"+route+(dark?"-dark.png":"-light.png")));
        }
        if(route=="keyboard-custom") {
            QVERIFY(toggle(useTemperature));QVERIFY(temperature->isEnabled());temperature->forceActiveFocus();QTRY_VERIFY(temperature->hasActiveFocus());QTest::keyClick(settings,Qt::Key_Right);QVERIFY(toggle(useTokens));tokens->forceActiveFocus();QTRY_VERIFY(tokens->hasActiveFocus());QTest::keyClick(settings,Qt::Key_Up);QVERIFY(QMetaObject::invokeMethod(settings,"save"));QTRY_VERIFY(!settings->isVisible());const auto result=workspace.preference("ai",{}).toMap();QVERIFY2(qAbs(result.value("temperature").toDouble()-.3)<1e-6,qPrintable(QString("Stored temperature %1; slider %2; edited %3").arg(result.value("temperature").toString()).arg(temperature->property("value").toDouble()).arg(settings->property("temperatureEdited").toBool())));QCOMPARE(result.value("maxTokens").toInt(),964);QCOMPARE(result.value("opaque"),original.value("opaque"));
        } else if(route=="keyboard-default") {
            QVERIFY(toggle(useTemperature));QVERIFY(toggle(useTokens));QVERIFY(QMetaObject::invokeMethod(settings,"save"));const auto result=workspace.preference("ai",{}).toMap();QVERIFY(result.contains("temperature") && result.value("temperature").isNull());QVERIFY(result.contains("maxTokens") && result.value("maxTokens").isNull());QCOMPARE(result.value("opaque"),original.value("opaque"));
        } else if(route=="cancel") {
            QVERIFY(toggle(useTemperature));QTest::keyClick(settings,Qt::Key_Escape);QTRY_VERIFY(!settings->isVisible());QCOMPARE(workspace.preference("ai",{}).toMap(),original);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showSettings"));QTRY_VERIFY(settings->isVisible());QVERIFY(useTemperature->property("checked").toBool());QCOMPARE(temperature->property("value").toDouble(),.35);QVERIFY(!settings->property("temperatureEdited").toBool());QVERIFY(settings->close());
        } else if(route=="newer-window") {
            auto newer=original;newer.insert("temperature",1.1);newer.insert("maxTokens",2048);workspace.setPreference("ai",newer);readerSurfaceForTest(window)->setProperty("aiSettings",newer);QVERIFY(toggle(visualItem(settings->contentItem(),"settingsReduceMotion")));QVERIFY(QMetaObject::invokeMethod(settings,"save"));QCOMPARE(workspace.preference("ai",{}).toMap(),newer);
        } else {
            QVERIFY(QMetaObject::invokeMethod(settings,"save"));QCOMPARE(workspace.preference("ai",{}).toMap(),original);
        }
        QCOMPARE(sentinel.requests.size(),0);QCOMPARE(workspace.activeReader()->pageCount(),0);
    }

void ReaderChecks::connectionTestRejectsOversizedConfigurationBeforeSerializationOrWorker_data() {
        QTest::addColumn<QString>("field");for(const char *field:{"base-url","model","key","combined"})QTest::newRow(field)<<QString(field);
    }

void ReaderChecks::connectionTestRejectsOversizedConfigurationBeforeSerializationOrWorker() {
        QFETCH(QString,field);MockChatServer sentinel;QVERIFY(sentinel.listen());FakeCredentialStore vault;ConnectionTestController test(&vault);QString base=sentinel.baseUrl(),model="synthetic-probe",key="synthetic-key";const QString large(20000,QLatin1Char('x'));if(field=="base-url")base=large;else if(field=="model")model=large;else if(field=="key")key=large;else {model=QString(9000,QLatin1Char('m'));key=QString(9000,QLatin1Char('k'));}test.start(base,model,key);QVERIFY(!test.busy());QCOMPARE(test.state().value("phase").toString(),QString("failed"));QCOMPARE(test.state().value("code").toString(),QString("InvalidSettings"));QVERIFY(test.findChildren<QFutureWatcherBase *>().isEmpty());QCOMPARE(vault.requests.size(),0);QCOMPARE(sentinel.requests.size(),0);
    }

void ReaderChecks::connectionTestSendsOnlyTheSharedPingAndAuditsEveryAttempt_data() {
        QTest::addColumn<QString>("route");for(const char *route:{"success","unauthorized","protocol","usage-repreview"})QTest::newRow(route)<<QString(route);
    }

void ReaderChecks::connectionTestSendsOnlyTheSharedPingAndAuditsEveryAttempt() {
        QFETCH(QString,route);QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto previous=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",previous);});const auto cache=scratch.filePath("cache");qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",cache.toUtf8());MockChatServer server;QVERIFY(server.listen());
        if(route=="unauthorized")server.responses.append({{QByteArray("{\"error\":{\"message\":\"Synthetic authorization failure\"}}")},0,401});
        else if(route=="protocol")server.responses.append({{QByteArray("not an event stream")},0,200});
        else {if(route=="usage-repreview")server.responses.append({{QByteArray("{\"error\":{\"message\":\"Unsupported parameter: stream_options\"}}")},0,400});server.responses.append({{MockChatServer::delta({{"content","OK"}}),QByteArray("data: [DONE]\n\n")},5,200});}
        auto *vault=new FakeCredentialStore;WorkspaceController workspace(nullptr,vault);auto *reader=workspace.activeReader();const auto path=scratch.filePath("connection-document-not-to-send.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));workspace.openFile(QUrl::fromLocalFile(path));QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());const auto oldAi=reader->aiState();auto *test=workspace.connectionTest();QVariantMap prepared;connect(test,&ConnectionTestController::changed,test,[&]{if(test->state().value("phase").toString()=="preview")prepared=test->state().value("plan").toMap();});
        test->start(server.baseUrl(),"synthetic-connection-model","SYNTHETIC_ONLY_KEY");QTRY_VERIFY_WITH_TIMEOUT(!test->busy(),10000);QByteArray originalPreview;
        if(route=="usage-repreview"){QCOMPARE(test->state().value("phase").toString(),QString("failed"));QCOMPARE(test->state().value("code").toString(),QString("HttpStatus"));QCOMPARE(server.requests.size(),1);originalPreview=prepared.value("parts").toList().first().toMap().value("wire_body").toString().toUtf8();QVERIFY(QJsonDocument::fromJson(originalPreview).object().contains("stream_options"));const auto first=server.requests.first();QCOMPARE(first.mid(first.indexOf("\r\n\r\n")+4),originalPreview);test->start(server.baseUrl(),"synthetic-connection-model","SYNTHETIC_ONLY_KEY");QTRY_VERIFY_WITH_TIMEOUT(!test->busy(),10000);}
        const bool success=route=="success" || route=="usage-repreview";QCOMPARE(test->state().value("phase").toString(),success?QString("success"):QString("failed"));if(!success)QCOMPARE(test->state().value("code").toString(),route=="unauthorized"?QString("HttpStatus"):QString("Protocol"));QVERIFY(!prepared.isEmpty());const auto expected=prepared.value("parts").toList().first().toMap().value("wire_body").toString().toUtf8();QVERIFY(!expected.isEmpty());const auto body=QJsonDocument::fromJson(expected).object();QCOMPARE(body.value("max_tokens").toInt(),16);QVERIFY(!body.contains("temperature"));const auto messages=body.value("messages").toArray();QCOMPARE(messages.size(),2);QCOMPARE(messages[0].toObject().value("content").toString(),QString("Reply OK."));QCOMPARE(messages[1].toObject().value("content").toString(),QString("ping"));
        const int count=route=="usage-repreview"?2:1;QCOMPARE(server.requests.size(),count);const auto sent=server.requests.last();QCOMPARE(sent.mid(sent.indexOf("\r\n\r\n")+4),expected);if(count==2){auto fallback=QJsonDocument::fromJson(originalPreview).object();fallback.remove("stream_options");QCOMPARE(body,fallback);QVERIFY(!body.contains("stream_options"));}
        AuditController audit;audit.reload();QTRY_VERIFY_WITH_TIMEOUT(!audit.busy(),10000);QVERIFY2(audit.error().isEmpty(),qPrintable(audit.error()));const auto rows=audit.state().value("records").toList();QCOMPARE(rows.size(),count);for(const auto &v:rows){const auto row=v.toMap();QCOMPARE(row.value("action").toString(),QString("document_chat"));QVERIFY(row.value("outcome").toString()!="in_progress");}QCOMPARE(rows.first().toMap().value("outcome").toString(),success?QString("sent"):QString("failed"));const auto metadata=audit.metadata().toUtf8();for(const auto &forbidden:{QByteArray("SYNTHETIC_ONLY_KEY"),QByteArray("connection-document-not-to-send.pdf"),QByteArray("Reply OK."),QByteArray("ping"),server.baseUrl().toUtf8()})QVERIFY(!metadata.contains(forbidden));QCOMPARE(reader->aiState(),oldAi);QVERIFY(!reader->hasUnsavedChanges());QCOMPARE(vault->requests.size(),0);
    }

void ReaderChecks::connectionTestCancellationReplacementAndOwnerDestruction_data() {
        QTest::addColumn<QString>("route");for(const char *route:{"cancel","replace","destroy"})QTest::newRow(route)<<QString(route);
    }

void ReaderChecks::connectionTestCancellationReplacementAndOwnerDestruction() {
        QFETCH(QString,route);QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto previous=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",previous);});qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",scratch.filePath("cache").toUtf8());MockChatServer server;QVERIFY(server.listen());server.responses.append({{MockChatServer::delta({{"content","PARTIAL_PROBE"}}),QByteArray("data: [DONE]\n\n")},5,200,true});server.responses.append({{MockChatServer::delta({{"content","OK"}}),QByteArray("data: [DONE]\n\n")},5,200});auto workspace=std::make_unique<WorkspaceController>(nullptr,new FakeCredentialStore);auto *test=workspace->connectionTest();test->start(server.baseUrl(),"first-synthetic-model","synthetic-key");QTRY_COMPARE(server.requests.size(),1);QTRY_COMPARE(server.activeConnections(),1);
        if(route=="destroy")workspace.reset();else {test->cancel();QCOMPARE(test->state().value("phase").toString(),QString("idle"));QVERIFY(!test->busy());if(route=="replace"){test->start(server.baseUrl(),"replacement-synthetic-model","synthetic-key");QTRY_VERIFY_WITH_TIMEOUT(!test->busy(),10000);QCOMPARE(test->state().value("phase").toString(),QString("success"));QCOMPARE(test->state().value("model").toString(),QString("replacement-synthetic-model"));}}
        QTRY_COMPARE_WITH_TIMEOUT(server.activeConnections(),0,10000);AuditController audit;const int count=route=="replace"?2:1;const auto ready=[&]{audit.reload();return QTest::qWaitFor([&]{return !audit.busy();},3000) && audit.state().value("records").toList().size()==count;};QTRY_VERIFY(ready());QTRY_VERIFY([&]{audit.reload();return QTest::qWaitFor([&]{return !audit.busy();},3000) && [&]{for(const auto &row:audit.state().value("records").toList()){const auto record=row.toMap();if(record.value("model").toString()=="first-synthetic-model")return record.value("outcome").toString()=="cancelled";}return false;}();}());QCOMPARE(server.requests.size(),count);if(route=="replace"){bool sent=false;for(const auto &row:audit.state().value("records").toList()){const auto record=row.toMap();if(record.value("model").toString()=="replacement-synthetic-model")sent=record.value("outcome").toString()=="sent";}QVERIFY(sent);}
    }

void ReaderChecks::connectionProbeDoesNotCancelOrReplaceTheForegroundAssistant() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto previous=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",previous);});qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",scratch.filePath("cache").toUtf8());MockChatServer server;QVERIFY(server.listen());server.responses.append({{MockChatServer::delta({{"content","FOREGROUND_PARTIAL"}}),QByteArray("data: [DONE]\n\n")},5,200,true});server.responses.append({{MockChatServer::delta({{"content","OK"}}),QByteArray("data: [DONE]\n\n")},5,200});WorkspaceController workspace(nullptr,new FakeCredentialStore);const auto path=scratch.filePath("foreground-synthetic.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));workspace.openFile(QUrl::fromLocalFile(path));auto *reader=workspace.activeReader();QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());
        const QVariantMap request{{"action","SummarizePage"},{"current_page",0},{"base_url",server.baseUrl()},{"model","foreground-synthetic-model"},{"temperature",QVariant{}},{"max_tokens",QVariant{}},{"reasoning_mode","default"},{"reasoning_encoding","none"},{"selection",QVariant{}},{"question",QVariant{}},{"language",QVariant{}},{"history",QVariantList{}},{"region",QVariant{}},{"document_knowledge",false},{"document_knowledge_text",QVariant{}},{"document_knowledge_pages",QVariantList{}}};reader->prepareAi(request);QTRY_VERIFY(!reader->aiState().value("plan").toMap().isEmpty());QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(reader->startAi("synthetic",reader->aiState().value("plan").toMap()));QTRY_COMPARE(server.requests.size(),1);QTRY_VERIFY(reader->aiState().value("output").toString().contains("FOREGROUND_PARTIAL"));QVERIFY(reader->aiState().value("running").toBool());auto *test=workspace.connectionTest();test->start(server.baseUrl(),"independent-probe-model","synthetic");QTRY_VERIFY_WITH_TIMEOUT(!test->busy(),10000);QCOMPARE(test->state().value("phase").toString(),QString("success"));test->cancel();QCOMPARE(server.requests.size(),2);QVERIFY(reader->aiState().value("running").toBool());QVERIFY(reader->aiState().value("output").toString().contains("FOREGROUND_PARTIAL"));QCOMPARE(reader->aiState().value("plan").toMap().value("model").toString(),QString("foreground-synthetic-model"));reader->cancelAi();QTRY_VERIFY(!reader->aiState().value("running").toBool());QTRY_COMPARE_WITH_TIMEOUT(server.activeConnections(),0,10000);AuditController audit;const auto settled=[&]{audit.reload();if(!QTest::qWaitFor([&]{return !audit.busy();},3000))return false;const auto rows=audit.state().value("records").toList();if(rows.size()!=2)return false;bool cancelled=false,sent=false;for(const auto &row:rows){const auto record=row.toMap();if(record.value("model").toString()=="foreground-synthetic-model")cancelled=record.value("outcome").toString()=="cancelled";if(record.value("model").toString()=="independent-probe-model")sent=record.value("outcome").toString()=="sent";}return cancelled && sent;};QTRY_VERIFY(settled());
    }

void ReaderChecks::settingsConnectionTestShowsReadableResultsWithoutSavingDrafts_data() {
        QTest::addColumn<bool>("dark");QTest::addColumn<bool>("valid");QTest::addColumn<QString>("model");for(bool dark:{false,true})for(const QString &route:{QString("missing-model"),QString("success"),QString("literal-model"),QString("long-model")}){const bool valid=route!="missing-model";const QString model=!valid?QString{}:route=="literal-model"?QString("synthetic-ui-%2"):route=="long-model"?QString("synthetic-")+QString(400,QLatin1Char('m')):QString("synthetic-ui-probe");QTest::newRow(qPrintable(route+(dark?"-dark":"-light")))<<dark<<valid<<model;}
    }

void ReaderChecks::settingsConnectionTestShowsReadableResultsWithoutSavingDrafts() {
        QFETCH(bool,dark);QFETCH(bool,valid);QFETCH(QString,model);QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign|Required property).*"));ReadingPreferenceGuard preferences;ChatGptPreferenceGuard profiles;QSettings saved;saved.setValue("chatGptPlan/connectionMode","apiKey");saved.remove("chatGptPlan/accounts");saved.sync();QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto previous=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",previous);});qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",scratch.filePath("cache").toUtf8());MockChatServer server;QVERIFY(server.listen());server.responses.append({{MockChatServer::delta({{"content","OK"}}),QByteArray("data: [DONE]\n\n")},5,200});auto *vault=new FakeCredentialStore;WorkspaceController workspace(nullptr,vault);QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);readerSurfaceForTest(window)->setProperty("appearance",dark?"dark":"light");const QVariantMap original{{"baseUrl",server.baseUrl()},{"model",model},{"temperature",1.7},{"maxTokens",8192},{"reasoningMode","high"},{"reasoningEncoding","thinking"},{"opaque",QVariantMap{{"keep",true}}}};workspace.setPreference("ai",original);readerSurfaceForTest(window)->setProperty("aiSettings",original);QVERIFY(workspace.chatGptAccounts()->refreshConnection());QSignalSpy ownerReady(window,&QQuickWindow::frameSwapped);window->update();QTRY_VERIFY(window->isExposed() && !ownerReady.isEmpty());window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showSettings"));auto *settings=window->findChild<QQuickWindow *>("settingsWindow");QVERIFY(settings);QVERIFY(QMetaObject::invokeMethod(settings,"selectPage",Q_ARG(QVariant,"ai")));QSignalSpy frames(settings,&QQuickWindow::frameSwapped);settings->requestActivate();settings->update();QTRY_VERIFY(settings->isExposed() && !frames.isEmpty());settings->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),settings);auto *key=visualItem(settings->contentItem(),"settingsApiKey"),*start=visualItem(settings->contentItem(),"testAiConnection"),*status=visualItem(settings->contentItem(),"aiConnectionTestStatus");QVERIFY(key && start && status);key->setProperty("text","SYNTHETIC_UI_KEY");start->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(start->hasActiveFocus());QTest::keyClick(settings,Qt::Key_Space);auto *test=workspace.connectionTest();QTRY_VERIFY_WITH_TIMEOUT(!test->busy(),10000);QCOMPARE(test->state().value("phase").toString(),valid?QString("success"):QString("failed"));QVERIFY(status->isVisible());QVERIFY(status->property("readOnly").toBool());const auto text=status->property("text").toString();QVERIFY(valid?text.startsWith(QString("Connected to ")+model+" in "):text.contains("model",Qt::CaseInsensitive));QVERIFY(text==test->state().value("message").toString() || valid);QCOMPARE(server.requests.size(),valid?1:0);QCOMPARE(vault->requests.size(),0);if(valid){const auto sent=server.requests.first();const auto body=QJsonDocument::fromJson(sent.mid(sent.indexOf("\r\n\r\n")+4)).object();QCOMPARE(body.value("max_tokens").toInt(),16);QVERIFY(!body.contains("temperature") && !body.contains("thinking"));}
        const auto capture=qEnvironmentVariable("LYRA_READER_CONNECTION_TEST_EVIDENCE");if(!capture.isEmpty()){status->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(status->hasActiveFocus());QSignalSpy frame(settings,&QQuickWindow::frameSwapped);settings->update();QTRY_VERIFY(!frame.isEmpty());QVERIFY(settings->grabWindow().save(capture+"-"+QString::fromLatin1(QTest::currentDataTag())+".png"));}settings->resize(360,320);status->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(status->hasActiveFocus());QTRY_VERIFY(status->property("contentWidth").toDouble()<=status->width()+1);verifyReadOnlyKeyboard(settings,status);QVERIFY(!QTest::currentTestFailed());QCOMPARE(workspace.preference("ai",{}).toMap(),original);QCOMPARE(workspace.activeReader()->pageCount(),0);if(valid){auto *dialog=settings->findChild<QObject *>("auditDialog");QVERIFY(dialog);QVariant name;QVERIFY(QMetaObject::invokeMethod(dialog->property("contentItem").value<QQuickItem *>(),"actionName",Q_RETURN_ARG(QVariant,name),Q_ARG(QVariant,"connection_test")));QCOMPARE(name.toString(),QString("Connection test"));}
        QVERIFY(settings->close());QSignalSpy ownerFrames(window,&QQuickWindow::frameSwapped);window->update();QTRY_VERIFY(window->isExposed() && !ownerFrames.isEmpty());
    }

void ReaderChecks::settingsConnectionTestCancelsLateVaultReplies_data() {
        QTest::addColumn<QString>("route");QTest::addColumn<bool>("dark");for(bool dark:{false,true})for(const char *route:{"close","cancel-test","base-url","model","key","mode","external-config"})QTest::newRow(qPrintable(QString(route)+(dark?"-dark":"-light")))<<QString(route)<<dark;
    }

void ReaderChecks::settingsConnectionTestCancelsLateVaultReplies() {
        QFETCH(QString,route);QFETCH(bool,dark);QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign|Required property).*"));ReadingPreferenceGuard preferences;ChatGptPreferenceGuard profiles;QSettings saved;saved.setValue("chatGptPlan/connectionMode","apiKey");saved.remove("chatGptPlan/accounts");saved.sync();MockChatServer server;QVERIFY(server.listen());auto *vault=new FakeCredentialStore;WorkspaceController workspace(nullptr,vault);QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);readerSurfaceForTest(window)->setProperty("appearance",dark?"dark":"light");const QVariantMap original{{"baseUrl",server.baseUrl()},{"model","synthetic-connection-model"},{"opaque",QVariantMap{{"keep",true}}}};workspace.setPreference("ai",original);readerSurfaceForTest(window)->setProperty("aiSettings",original);QVERIFY(workspace.chatGptAccounts()->refreshConnection());QSignalSpy ownerReady(window,&QQuickWindow::frameSwapped);window->update();QTRY_VERIFY(window->isExposed() && !ownerReady.isEmpty());window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showSettings"));auto *settings=window->findChild<QQuickWindow *>("settingsWindow");QVERIFY(settings);QVERIFY(QMetaObject::invokeMethod(settings,"selectPage",Q_ARG(QVariant,"ai")));QSignalSpy frames(settings,&QQuickWindow::frameSwapped);settings->requestActivate();settings->update();QTRY_VERIFY(settings->isExposed() && !frames.isEmpty());settings->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),settings);auto *start=visualItem(settings->contentItem(),"testAiConnection"),*cancel=visualItem(settings->contentItem(),"cancelAiConnectionTest");QVERIFY(start && cancel);auto *colors=readerSurfaceForTest(window)->property("colors").value<QObject *>();QVERIFY(colors);auto *startBackground=start->property("background").value<QQuickItem *>();QVERIFY(startBackground);QCOMPARE(QQmlProperty(startBackground,"border.color").read().value<QColor>(),colors->property("controlBorder").value<QColor>());start->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(start->hasActiveFocus());QCOMPARE(QQmlProperty(startBackground,"border.color").read().value<QColor>(),colors->property("focusRing").value<QColor>());QTest::keyClick(settings,Qt::Key_Space);QTRY_COMPARE(vault->requests.size(),1);auto *test=workspace.connectionTest();QVERIFY(test->busy());QVERIFY(cancel->isVisible());QVERIFY(!start->isEnabled());auto *startText=start->property("contentItem").value<QQuickItem *>();QVERIFY(startText);QCOMPARE(startText->property("color").value<QColor>(),colors->property("textDisabled").value<QColor>());cancel->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(cancel->hasActiveFocus());auto *cancelBackground=cancel->property("background").value<QQuickItem *>();QVERIFY(cancelBackground);QCOMPARE(QQmlProperty(cancelBackground,"border.color").read().value<QColor>(),colors->property("focusRing").value<QColor>());QCOMPARE(server.requests.size(),0);auto *status=visualItem(settings->contentItem(),"aiConnectionTestStatus");QVERIFY(status);QVERIFY(status->property("text").toString().contains("synthetic-connection-model"));
        const auto capture=qEnvironmentVariable("LYRA_READER_CONNECTION_TEST_EVIDENCE");if(!capture.isEmpty() && route=="cancel-test"){status->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(status->hasActiveFocus());QSignalSpy frame(settings,&QQuickWindow::frameSwapped);settings->update();QTRY_VERIFY(!frame.isEmpty());QVERIFY(settings->grabWindow().save(capture+(dark?"-pending-dark.png":"-pending-light.png")));}
        if(route=="close")QVERIFY(settings->close());else if(route=="cancel-test"){cancel->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(cancel->hasActiveFocus());QTest::keyClick(settings,Qt::Key_Space);}else if(route=="mode"){QVERIFY(workspace.chatGptAccounts()->selectConnectionMode("chatGPT"));}else if(route=="external-config"){auto changed=original;changed.insert("model","newer-window-model");readerSurfaceForTest(window)->setProperty("aiSettings",changed);}else {const auto name=route=="base-url"?"settingsBaseUrl":route=="model"?"settingsAiModel":"settingsApiKey";auto *field=visualItem(settings->contentItem(),name);QVERIFY(field);field->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(field->hasActiveFocus());QTest::keyClick(settings,Qt::Key_A,Qt::ControlModifier);for(const auto ch:QStringLiteral("synthetic-edited-draft"))QTest::keyClick(settings,ch.toLatin1());}
        QTRY_VERIFY(!test->busy());vault->reply(0,"SYNTHETIC_LATE_KEY");QCoreApplication::sendPostedEvents(test,QEvent::MetaCall);QTest::qWait(60);QTRY_VERIFY(test->findChildren<QFutureWatcherBase *>().isEmpty());QCOMPARE(server.requests.size(),0);QCOMPARE(test->state().value("phase").toString(),QString("idle"));QCOMPARE(workspace.preference("ai",{}).toMap(),original);if(settings->isVisible())QVERIFY(settings->close());QSignalSpy ownerFrames(window,&QQuickWindow::frameSwapped);window->update();QTRY_VERIFY(window->isExposed() && !ownerFrames.isEmpty());
    }

void ReaderChecks::globalOutputLanguageDoesNotCancelOrAlterTheFixedConnectionProbe() {
        ReadingPreferenceGuard preferences;
        QSettings saved;saved.setValue("reader/preferences/aiOutputLanguage","French");saved.sync();
        QTemporaryDir scratch;QVERIFY(scratch.isValid());
        const auto oldCache=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");
        const auto restoreCache=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",oldCache);});
        qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",scratch.filePath("cache").toUtf8());
        MockChatServer server;QVERIFY(server.listen());
        server.responses.append({{MockChatServer::delta({{"content","OK"}}),QByteArray("data: [DONE]\n\n")},5,200,true});
        WorkspaceController workspace(nullptr,new FakeCredentialStore);
        auto *probe=workspace.connectionTest();
        probe->start(server.baseUrl(),"synthetic-language-probe","SYNTHETIC_LANGUAGE_PROBE_KEY");
        QTRY_COMPARE(server.requests.size(),1);QTRY_VERIFY(probe->busy());
        QVERIFY(workspace.setAiOutputLanguage("Esperanto"));QTest::qWait(100);
        QVERIFY(probe->busy());QCOMPARE(server.activeConnections(),1);QCOMPARE(server.requests.size(),1);
        const auto request=server.requests.first();const auto body=request.mid(request.indexOf("\r\n\r\n")+4);
        QVERIFY(!body.contains("French") && !body.contains("Esperanto"));
        const auto wire=QJsonDocument::fromJson(body).object();QCOMPARE(wire.value("max_tokens").toInt(),16);
        QCOMPARE(wire.value("messages").toArray().at(1).toObject().value("content").toString(),QString("ping"));
        probe->cancel();QTRY_COMPARE(server.activeConnections(),0);
    }

void ReaderChecks::unreadableGlobalOutputLanguageIsKeptUntilRecovery() {
        QVERIFY(WorkspaceController::allWorkspaces().isEmpty());
        QSettings stored;const QString key=QStringLiteral("reader/preferences/aiOutputLanguage");
        const bool existed=stored.contains(key);const auto previous=stored.value(key);
        const auto restore=qScopeGuard([&]{if(existed)stored.setValue(key,previous);else stored.remove(key);stored.sync();});
        stored.setValue(key,QVariant{});stored.sync();QCOMPARE(stored.status(),QSettings::NoError);
        QVERIFY(stored.contains(key));QVERIFY(!stored.value(key).isValid());
        QFile file(stored.fileName());QVERIFY(file.open(QIODevice::ReadOnly));const auto original=file.readAll();file.close();
        WorkspaceController workspace;QSignalSpy published(&workspace,&WorkspaceController::aiOutputLanguageChanged);
        QVERIFY(!workspace.aiOutputLanguage().isValid());
        QVERIFY(!workspace.setAiOutputLanguage("French"));
        QVERIFY(!workspace.aiOutputLanguage().isValid());QCOMPARE(published.size(),0);
        QVERIFY(workspace.activeReader()->aiState().isEmpty());
        stored.sync();QVERIFY(file.open(QIODevice::ReadOnly));QCOMPARE(file.readAll(),original);
    }

void ReaderChecks::globalOutputLanguageCanRetryAfterASettingsWriteFailure() {
#ifndef Q_OS_LINUX
        QSKIP("The read-only file fixture applies to Linux settings storage");
#else
        QVERIFY(WorkspaceController::allWorkspaces().isEmpty());
        QSettings current;
        const auto format=current.format();
        QDir previousRoot(QFileInfo(current.fileName()).absolutePath());
        QCOMPARE(previousRoot.dirName(),QCoreApplication::organizationName());
        QVERIFY(previousRoot.cdUp());
        QTemporaryDir scratch;QVERIFY(scratch.isValid());
        QSettings::setPath(format,QSettings::UserScope,scratch.path());
        const auto restorePath=qScopeGuard([&]{QSettings::setPath(format,QSettings::UserScope,previousRoot.absolutePath());});
        WorkspaceController workspace;
        QVERIFY(workspace.setAiOutputLanguage("French"));
        QVERIFY(workspace.applyReduceMotion(true));
        QSignalSpy motionUpdates(&workspace, &WorkspaceController::reduceMotionChanged);
        QSettings fixture;
        const auto file=fixture.fileName(),directory=QFileInfo(file).absolutePath();
        QVERIFY(file.startsWith(scratch.path()+"/"));
        QFile original(file);QVERIFY(original.open(QIODevice::ReadOnly));const auto before=original.readAll();original.close();
        const auto filePermissions=QFile::permissions(file),directoryPermissions=QFile::permissions(directory);
        const auto restorePermissions=qScopeGuard([&]{QFile::setPermissions(directory,directoryPermissions);QFile::setPermissions(file,filePermissions);});
        QVERIFY(QFile::setPermissions(file,QFileDevice::ReadOwner));
        QVERIFY(QFile::setPermissions(directory,QFileDevice::ReadOwner|QFileDevice::ExeOwner));
        QFile probe(directory+"/write-probe");
        if(probe.open(QIODevice::WriteOnly)){probe.close();QVERIFY(probe.remove());QSKIP("This runtime bypasses read-only fixture permissions");}
        QVERIFY(!workspace.setAiOutputLanguage("German"));
        // A failed Save must leave both the backing file and live readers untouched.
        QVERIFY(!workspace.applyReduceMotion(false));
        QVERIFY(workspace.reduceMotion());
        QCOMPARE(motionUpdates.count(), 0);
        QVERIFY(original.open(QIODevice::ReadOnly));QCOMPARE(original.readAll(),before);original.close();
        QCOMPARE(workspace.aiOutputLanguage(),QVariant("French"));
        QCOMPARE(workspace.activeReader()->aiState().value("input").toMap().value("summaryLanguage").toString(),QString("French"));
        QVERIFY(QFile::setPermissions(directory,directoryPermissions));
        QVERIFY(QFile::setPermissions(file,filePermissions));
        QVERIFY(workspace.setAiOutputLanguage("German"));
        QCOMPARE(workspace.aiOutputLanguage(),QVariant("German"));
        QCOMPARE(workspace.activeReader()->aiState().value("input").toMap().value("summaryLanguage").toString(),QString("German"));
        QVERIFY(workspace.applyReduceMotion(false));
        QVERIFY(!workspace.reduceMotion());
        QCOMPARE(motionUpdates.count(), 1);
#endif
    }

void ReaderChecks::globalOutputLanguagePreservesAnUnappliedSummaryDraft() {
        ReadingPreferenceGuard preferences;ChatGptPreferenceGuard profiles;
        QSettings saved;saved.setValue("chatGptPlan/connectionMode","apiKey");saved.remove("chatGptPlan/accounts");
        saved.setValue("reader/preferences/aiOutputLanguage","French");saved.sync();
        QTemporaryDir scratch;QVERIFY(scratch.isValid());
        const auto path=scratch.filePath("synthetic-language-unit-draft.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        WorkspaceController workspace;workspace.openFile(QUrl::fromLocalFile(path));auto *reader=workspace.activeReader();
        QTRY_VERIFY(!reader->loading() && reader->pageCount()==1 && !reader->pendingCommands());
        reader->loadSummaryCatalog("Page");
        QTRY_VERIFY(!reader->pendingCommands() && !reader->summaryCatalog().value("rows").toList().isEmpty());
        const auto id=reader->summaryCatalog().value("rows").toList().first().toMap().value("id").toString();
        reader->openCachedSummary(id,"synthetic-language-draft");QTRY_COMPARE(reader->pendingCommands(),0);
        QCOMPARE(reader->summaryUnitContext().value("id").toString(),id);
        QVERIFY(reader->setSummaryLanguageDraft("Unfinished language draft",reader->documentGeneration()));
        QVERIFY(workspace.setAiOutputLanguage("German"));
        const auto input=reader->aiState().value("input").toMap();
        QCOMPARE(input.value("summaryLanguage").toString(),QString("German"));
        QCOMPARE(input.value("summaryLanguageDraft").toString(),QString("Unfinished language draft"));
        QVERIFY(reader->applySummaryLanguage(reader->documentGeneration()));
        QCOMPARE(reader->aiState().value("input").toMap().value("summaryLanguage").toString(),QString("Unfinished language draft"));
    }

void ReaderChecks::unknownGlobalOutputLanguageBlocksOnlyNewAiPreparation() {
        ReadingPreferenceGuard preferences;ChatGptPreferenceGuard profiles;
        QSettings saved;saved.setValue("chatGptPlan/connectionMode","apiKey");saved.remove("chatGptPlan/accounts");
        const QVariantMap raw{{"future",true}};saved.setValue("reader/preferences/aiOutputLanguage",raw);saved.sync();
        MockChatServer server;QVERIFY(server.listen());
        NativeCorpus::Viewer view;QVERIFY(view.window);
        view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));auto *reader=view.workspace.activeReader();
        QTRY_VERIFY(!reader->loading() && reader->pageCount()==1 && !reader->pendingCommands());
        readerSurfaceForTest(view.window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic-unknown-language"}});
        QVERIFY(view.workspace.chatGptAccounts()->refreshConnection());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"showAiPanel",Q_ARG(QVariant,true)));
        auto *panel=view.window->findChild<QObject *>("aiPanel");QVERIFY(panel);reader->setAiInput("action",1);
        QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_COMPARE(reader->pendingCommands(),0);
        QVERIFY(reader->aiState().value("plan").toMap().isEmpty());
        QVERIFY(readerSurfaceForTest(view.window)->property("operationStatus").toString().contains("output language"));
        QCOMPARE(view.workspace.aiOutputLanguage().toMap(),raw);
        QCOMPARE(server.requests.size(),0);QVERIFY(!reader->hasUnsavedChanges());
    }

void ReaderChecks::globalOutputLanguageKeepsNewerWindowsAndUndoneDrafts() {
        ReadingPreferenceGuard preferences;ChatGptPreferenceGuard profiles;
        QSettings saved;saved.setValue("chatGptPlan/connectionMode","apiKey");saved.remove("chatGptPlan/accounts");
        saved.setValue("reader/preferences/aiOutputLanguage","French");saved.sync();
        NativeCorpus::Viewer first,second;QVERIFY(first.window && second.window);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(first.window),"showSettings"));
        auto *settings=first.window->findChild<QQuickWindow *>("settingsWindow");QVERIFY(settings);QVERIFY(QMetaObject::invokeMethod(settings,"selectPage",Q_ARG(QVariant,"workflow")));
        auto *field=visualItem(settings->contentItem(),"settingsOutputLanguage");QVERIFY(field);
        QVERIFY(second.workspace.setAiOutputLanguage("German"));
        QCOMPARE(field->property("text").toString(),QString("German"));
        const auto edit=[&](const QString &text) {
            settings->requestActivate();
            if(!QTest::qWaitFor([&]{return QGuiApplication::focusWindow()==settings;},3000))return false;
            field->forceActiveFocus(Qt::TabFocusReason);
            QTest::keyClick(settings,Qt::Key_A,Qt::ControlModifier);
            for(const auto ch:text)QTest::keyClick(settings,ch.toLatin1());
            return field->property("text").toString()==text;
        };
        QVERIFY(edit("Italian"));
        QVERIFY(second.workspace.setAiOutputLanguage("Japanese"));
        QCOMPARE(field->property("text").toString(),QString("Italian"));
        QVERIFY(QMetaObject::invokeMethod(settings,"save"));
        QTRY_VERIFY(!settings->isVisible());
        QCOMPARE(first.workspace.aiOutputLanguage(),QVariant("Italian"));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(first.window),"showSettings"));
        QVERIFY(edit("German"));
        QTest::keyClick(settings,Qt::Key_Z,Qt::ControlModifier);
        QCOMPARE(field->property("text").toString(),QString("Italian"));
        QVERIFY(second.workspace.setAiOutputLanguage("Spanish"));
        QVERIFY(QMetaObject::invokeMethod(settings,"save"));
        QCOMPARE(first.workspace.aiOutputLanguage(),QVariant("Spanish"));
    }

void ReaderChecks::globalOutputLanguageRetiresAnObsoleteCredentialIntent() {
        ReadingPreferenceGuard preferences;
        ChatGptPreferenceGuard profiles;
        QSettings saved;
        saved.setValue("chatGptPlan/connectionMode","apiKey");saved.remove("chatGptPlan/accounts");
        saved.setValue("reader/preferences/aiOutputLanguage","French");saved.sync();
        MockChatServer server;QVERIFY(server.listen());
        QTemporaryDir scratch;QVERIFY(scratch.isValid());
        const auto oldCache=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");
        const auto restoreCache=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",oldCache);});
        qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",scratch.filePath("cache").toUtf8());
        const auto path=scratch.filePath("synthetic-language-credential.pdf");
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);
        view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_VERIFY(!reader->loading() && reader->pageCount()==1 && !reader->pendingCommands());
        readerSurfaceForTest(view.window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic-language-credential"}});
        QVERIFY(view.workspace.chatGptAccounts()->refreshConnection());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"showAiPanel",Q_ARG(QVariant,true)));
        auto *panel=view.window->findChild<QObject *>("aiPanel");QVERIFY(panel);
        reader->setAiInput("action",1);
        QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));
        QTRY_VERIFY2(!reader->pendingCommands() && !reader->aiState().value("plan").toMap().isEmpty(),
            qPrintable(reader->aiState().value("status").toString()+" | "+readerSurfaceForTest(view.window)->property("operationStatus").toString()));
        const auto reviewed=reader->aiState().value("plan").toMap();
        // Stage only the asynchronous intent, without requesting the real vault.
        readerSurfaceForTest(view.window)->setProperty("credentialReadId",123);
        readerSurfaceForTest(view.window)->setProperty("pendingAiReader",QVariant::fromValue(reader));
        readerSurfaceForTest(view.window)->setProperty("pendingAiPlan",reviewed);
        readerSurfaceForTest(view.window)->setProperty("pendingAiPurpose","assistant");
        QVERIFY(view.workspace.setAiOutputLanguage("German"));
        QVERIFY(reader->aiState().value("plan").toMap().isEmpty());
        QCOMPARE(readerSurfaceForTest(view.window)->property("credentialReadId").toDouble(),-1.);
        QVERIFY(!readerSurfaceForTest(view.window)->property("pendingAiReader").value<QObject *>());
        emit view.workspace.credentials()->finished(123,"read",{},{});
        QCoreApplication::processEvents();
        auto *dialog=view.window->findChild<QObject *>("aiCredentialDialog");QVERIFY(dialog);
        QVERIFY(!dialog->property("visible").toBool());
        QVERIFY(!reader->startAi("local",reviewed));
        QCOMPARE(server.requests.size(),0);
    }

void ReaderChecks::globalOutputLanguagePreservesRunningAndExplicitTranslationRequests_data() {
        QTest::addColumn<QString>("route");
        for(const char *route:{"prepared-summary","prepared-translation","running-summary","running-translation"})
            QTest::newRow(route)<<QString(route);
    }

void ReaderChecks::globalOutputLanguagePreservesRunningAndExplicitTranslationRequests() {
        QFETCH(QString,route);
        ReadingPreferenceGuard preferences;ChatGptPreferenceGuard profiles;
        QSettings saved;saved.setValue("chatGptPlan/connectionMode","apiKey");saved.remove("chatGptPlan/accounts");
        saved.setValue("reader/preferences/aiOutputLanguage","French");saved.sync();
        MockChatServer server;QVERIFY(server.listen());
        server.responses.append({{MockChatServer::delta({{"content","SYNTHETIC_LANGUAGE_PARTIAL"}}),QByteArray("data: [DONE]\n\n")},5,200,true});
        QTemporaryDir scratch;QVERIFY(scratch.isValid());
        const auto oldCache=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");
        const auto restoreCache=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",oldCache);});
        qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",scratch.filePath("cache").toUtf8());
        const auto path=scratch.filePath("synthetic-language-lifetime.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(path));
        auto *reader=view.workspace.activeReader();QTRY_VERIFY(!reader->loading() && reader->pageCount()==1 && !reader->pendingCommands());
        readerSurfaceForTest(view.window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic-language-lifetime"}});
        QVERIFY(view.workspace.chatGptAccounts()->refreshConnection());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"showAiPanel",Q_ARG(QVariant,true)));
        auto *panel=view.window->findChild<QObject *>("aiPanel");QVERIFY(panel);
        const bool translating=route.endsWith("translation"),running=route.startsWith("running");
        reader->setAiInput("view",translating?"translation":"summary");
        if(translating)reader->setAiInput("translationScope","document");else reader->setAiInput("action",1);
        QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));
        QTRY_VERIFY2(!reader->pendingCommands() && !reader->aiState().value("plan").toMap().isEmpty(),
            qPrintable(reader->aiState().value("status").toString()+" | "+readerSurfaceForTest(view.window)->property("operationStatus").toString()));
        const auto reviewed=reader->aiState().value("plan").toMap();
        const auto exact=reviewed.value("parts").toList().first().toMap().value("wire_body").toString().toUtf8();
        QVERIFY(exact.contains("French"));
        if(running) {
            QVERIFY(reader->startAi("local",reviewed));QTRY_COMPARE(server.requests.size(),1);
            QTRY_VERIFY(reader->aiState().value("output").toString().contains("SYNTHETIC_LANGUAGE_PARTIAL"));
        }
        QVERIFY(view.workspace.setAiOutputLanguage("German"));
        QCOMPARE(reader->aiState().value("input").toMap().value("language").toString(),QString("French"));
        QCOMPARE(reader->aiState().value("input").toMap().value("summaryLanguage").toString(),QString("German"));
        if(!running && !translating) {
            QVERIFY(reader->aiState().value("plan").toMap().isEmpty());QVERIFY(!reader->startAi("local",reviewed));
            QCOMPARE(server.requests.size(),0);return;
        }
        QCOMPARE(reader->aiState().value("plan").toMap(),reviewed);
        if(!running)QVERIFY(reader->startAi("local",reviewed));
        QTRY_COMPARE(server.requests.size(),1);QTest::qWait(100);
        QVERIFY(reader->aiState().value("running").toBool());QCOMPARE(server.activeConnections(),1);
        const auto actual=server.requests.first();QCOMPARE(actual.mid(actual.indexOf("\r\n\r\n")+4),exact);
        reader->cancelAi();QTRY_COMPARE(server.activeConnections(),0);
    }

void ReaderChecks::globalOutputLanguageMatchesTheActualReadingRequest_data() {
        QTest::addColumn<QString>("route");
        for(const char *route:{"summary","selection","unit","translation","custom-translation","document-reading","region-note","region-control","document-language","unicode-language"})
            QTest::newRow(route)<<QString(route);
    }

void ReaderChecks::globalOutputLanguageMatchesTheActualReadingRequest() {
        QFETCH(QString,route);
        ReadingPreferenceGuard preferences;
        ChatGptPreferenceGuard profiles;
        QSettings saved;
        saved.setValue("chatGptPlan/connectionMode","apiKey");
        saved.remove("chatGptPlan/accounts");
        saved.setValue("reader/preferences/aiOutputLanguage","Esperanto");
        if(route=="document-language")saved.remove("reader/preferences/aiOutputLanguage");
        if(route=="unicode-language")saved.setValue("reader/preferences/aiOutputLanguage",QString::fromUtf8("简体中文"));
        saved.sync();
        MockChatServer server;
        QVERIFY(server.listen());
        const auto respond=[&] {
            server.responses.append({{MockChatServer::delta({{"content","Synthetic completed reading answer [p.1]."}}),QByteArray("data: [DONE]\n\n")},5,200});
        };
        respond();respond();
        QTemporaryDir scratch;
        QVERIFY(scratch.isValid());
        const auto previous=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");
        const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",previous);});
        qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",scratch.filePath("cache").toUtf8());
        const auto path=scratch.filePath("synthetic-default-language.pdf");
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        NativeCorpus::Viewer view;
        QVERIFY(view.window);
        QVERIFY(readerSurfaceForTest(view.window)->property("aiOutputLanguageValid").toBool());
        view.workspace.openFile(QUrl::fromLocalFile(path));
        auto *reader=view.workspace.activeReader();
        QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());
        const QVariantMap settings{{"baseUrl",server.baseUrl()},{"model","synthetic-default-language"}};
        readerSurfaceForTest(view.window)->setProperty("aiSettings",settings);
        QVERIFY(view.workspace.chatGptAccounts()->refreshConnection());
        auto *panel=view.window->findChild<QObject *>("aiPanel");
        QVERIFY(panel);
        QString expected=route=="unicode-language"?QString::fromUtf8("简体中文"):QString("Esperanto"),token;
        QVariantMap plan;
        if(route=="document-reading") {
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"openDocumentReading"));
            auto *reading=view.window->findChild<QObject *>("documentReadingPopup");
            QVERIFY(reading);
            QVERIFY(QMetaObject::invokeMethod(reading,"prepare"));
            QTRY_COMPARE(reader->documentReading().value("phase").toString(),QString("preview"));
            plan=reader->documentReading().value("plan").toMap();
            token=reader->documentReading().value("token").toString();
        } else if(route.startsWith("region-")) {
            QVERIFY(reader->captureAiRegion(0,{{"x",60},{"y",55},{"width",420},{"height",180}},1));
            QTRY_VERIFY(!reader->aiRegion().value("image_png").toString().isEmpty());
            // Autosave can already own this snapshot. Flush is idempotent while
            // it is in flight; durability, not admission of a second save, is required.
            reader->flushAiRegionNote(false);reader->flushAiRegionNote(false);
            QTRY_VERIFY(!reader->regionPersistencePending() && !reader->pendingCommands()
                && reader->aiRegion().value("persisted").toBool());
            reader->setAiRegionQuestion("Explain this synthetic discussion.");
            QTRY_VERIFY(!reader->hasUnsavedReadingNotes() && !reader->pendingCommands());
            reader->prepareAiRegion(settings);
            QTRY_VERIFY(!reader->pendingCommands() && !reader->aiState().value("plan").toMap().isEmpty());
            plan=reader->aiState().value("plan").toMap();
            QVERIFY(!plan.value("parts").toList().first().toMap().value("wire_body").toString().contains("Esperanto"));
            if(route=="region-note") {
                QVERIFY(reader->startAi("local",plan));
                QTRY_VERIFY(!reader->aiState().value("running").toBool());
                reader->flushAiRegionNote(false);
                QTRY_VERIFY(!reader->regionPersistencePending() && !reader->pendingCommands());
                reader->prepareAiRegion(settings,true);
                QTRY_VERIFY(!reader->pendingCommands() && reader->aiState().value("plan").toMap().value("kind").toString()=="region_knowledge_note");
                plan=reader->aiState().value("plan").toMap();
            }
        } else {
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"showAiPanel",Q_ARG(QVariant,true)));
            if(route=="unit") {
                reader->loadSummaryCatalog("Page");
                QTRY_VERIFY(!reader->pendingCommands() && !reader->summaryCatalog().value("rows").toList().isEmpty());
                const auto id=reader->summaryCatalog().value("rows").toList().first().toMap().value("id");
                QVERIFY(QMetaObject::invokeMethod(panel,"prepareUnit",Q_ARG(QVariant,id)));
            } else {
                const bool translating=route.endsWith("translation");
                reader->setAiInput("view",translating?"translation":"summary");
                if(translating) {
                    reader->setAiInput("translationScope","document");
                    if(route=="custom-translation") {
                        reader->setAiInput("language","French");
                        QVERIFY(view.workspace.setAiOutputLanguage("German"));
                        expected="French";
                    }
                } else {
                    reader->setAiInput("action",route=="selection"?5:1);
                    if(route=="selection")readerSurfaceForTest(view.window)->setProperty("selection",QVariantMap{{"page",0},{"start",0},{"end",17}});
                }
                QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));
            }
            QTRY_VERIFY2(!reader->pendingCommands() && !reader->aiState().value("plan").toMap().isEmpty(),qPrintable(reader->aiState().value("status").toString()));
            plan=reader->aiState().value("plan").toMap();
        }
        const auto parts=plan.value("parts").toList();
        QCOMPARE(parts.size(),1);
        const auto exact=parts.first().toMap().value("wire_body").toString().toUtf8();
        QVERIFY(!exact.isEmpty());
        QCOMPARE(exact.contains(expected.toUtf8()),route!="region-control" && route!="document-language");
        if(route=="custom-translation")QVERIFY(!exact.contains("German"));
        const int previousRequests=server.requests.size();
        QCOMPARE(previousRequests,route=="region-note"?1:0);
        if(route=="document-reading") {
            QVERIFY(reader->startDocumentReading("local",plan,token));
            QTRY_COMPARE_WITH_TIMEOUT(reader->documentReading().value("phase").toString(),QString("ready"),10000);
        } else {
            QVERIFY(reader->startAi("local",plan));
            QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("running").toBool(),10000);
        }
        QTRY_COMPARE(server.requests.size(),previousRequests+1);
        const auto actual=server.requests.last();
        QCOMPARE(actual.mid(actual.indexOf("\r\n\r\n")+4),exact);
    }

void ReaderChecks::preparedUiTasksRetireAfterTheirSourceOrReviewPolicyChanges_data() {
        QTest::addColumn<QString>("change");
        for(const auto *name:{"policy-enable","policy-disable","selection","question","tab","reopen","window-close"})
            QTest::newRow(name)<<QString::fromLatin1(name);
    }

void ReaderChecks::preparedUiTasksRetireAfterTheirSourceOrReviewPolicyChanges() {
        QFETCH(QString,change);ReadingPreferenceGuard preferences;ChatGptPreferenceGuard profiles;
        QSettings stored;stored.setValue("reader/preferences/aiReviewBeforeSending",change=="policy-disable");
        stored.setValue("chatGptPlan/connectionMode","apiKey");stored.remove("chatGptPlan/accounts");stored.sync();
        MockChatServer server;QVERIFY(server.listen());
        server.responses.append({{MockChatServer::delta({{"content","SHOULD_NOT_BE_SENT"}}),QByteArray("data: [DONE]\n\n")},10,200});
        QTemporaryDir scratch;const auto path=scratch.filePath("synthetic-stale-intent.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());
        readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic-stale-intent"}});
        QVERIFY(view.workspace.chatGptAccounts()->refreshConnection());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,"summary")));
        reader->setAiInput("action",5);readerSurfaceForTest(window)->setProperty("selection",QVariantMap{{"page",0},{"start",0},{"end",20}});
        QTRY_COMPARE(reader->pendingCommands(),0);
        bool changed=false;
        const auto connection=connect(reader,&ReaderController::aiStateChanged,this,[&] {
            if(changed || reader->aiState().value("status").toString()!=QStringLiteral("Preparing request locally…"))return;
            changed=true;
            if(change=="policy-enable")QVERIFY(view.workspace.setAiReviewBeforeSending(true));
            else if(change=="policy-disable")QVERIFY(view.workspace.setAiReviewBeforeSending(false));
            else if(change=="selection")readerSurfaceForTest(window)->setProperty("selection",QVariantMap{{"page",0},{"start",30},{"end",50}});
            else if(change=="question")reader->setAiInput("question","A newer unsent draft");
            else if(change=="tab")view.workspace.newTab();
            else if(change=="reopen")reader->openFile(QUrl::fromLocalFile(path));
            else QVERIFY(window->close());
        });
        auto *panel=window->findChild<QObject *>("aiPanel");QVERIFY(panel);QVERIFY(QMetaObject::invokeMethod(panel,"prepareFromUi"));QVERIFY(changed);
        QTRY_VERIFY(!reader->loading() && !reader->pendingCommands());QTest::qWait(100);disconnect(connection);
        QCOMPARE(server.requests.size(),0);QVERIFY(!reader->aiState().value("planSent").toBool());QVERIFY(!reader->aiState().value("running").toBool());
        auto *review=window->findChild<QQuickWindow *>("aiTaskReviewWindow");QVERIFY(review);QVERIFY(!review->isVisible());
        if(change=="question")QCOMPARE(reader->aiState().value("input").toMap().value("question").toString(),QString("A newer unsent draft"));
        if(change=="tab")QVERIFY(view.workspace.activeReader()!=reader);
        if(change=="window-close")QVERIFY(!window->isVisible());
    }

void ReaderChecks::readingWorkflowSettingsSavePairsOutsideProvidersAndKeepUnknownDrafts_data() {
        QTest::addColumn<bool>("chatgpt");QTest::addColumn<bool>("present");QTest::addColumn<QVariant>("raw");
        for(bool chatgpt:{false,true}) {
            const auto prefix=QByteArray(chatgpt?"chatgpt-":"api-");
            QTest::newRow((prefix+"missing").constData())<<chatgpt<<false<<QVariant{};
            QTest::newRow((prefix+"enabled").constData())<<chatgpt<<true<<QVariant(true);
            QTest::newRow((prefix+"disabled").constData())<<chatgpt<<true<<QVariant(false);
            QTest::newRow((prefix+"unknown").constData())<<chatgpt<<true<<QVariant("future-review-policy");
            QTest::newRow((prefix+"unreadable").constData())<<chatgpt<<true<<QVariant{};
        }
    }

void ReaderChecks::readingWorkflowSettingsSavePairsOutsideProvidersAndKeepUnknownDrafts() {
        QFETCH(bool,chatgpt);QFETCH(bool,present);QFETCH(QVariant,raw);
        ReadingPreferenceGuard preferences;ChatGptPreferenceGuard profiles;
        QSettings stored;const QString key=QStringLiteral("reader/preferences/aiReviewBeforeSending");
        if(present)stored.setValue(key,raw);else stored.remove(key);
        stored.setValue("reader/preferences/aiOutputLanguage","French");
        stored.setValue("chatGptPlan/connectionMode",chatgpt?"chatGPT":"apiKey");stored.remove("chatGptPlan/accounts");
        MockChatServer server;QVERIFY(server.listen());
        const QVariantMap provider{{"baseUrl",server.baseUrl()},{"model","synthetic-workflow"},{"temperature",.5},{"maxTokens",123},
            {"reasoningMode","default"},{"reasoningEncoding","none"},{"imageInput",false},{"opaque",QVariantMap{{"keep",true}}}};
        stored.setValue("reader/preferences/ai",provider);stored.sync();
        NativeCorpus::Viewer first,second;QVERIFY(first.window && second.window);
        auto *settings=first.window->findChild<QQuickWindow *>("settingsWindow");QVERIFY(settings);QVERIFY(QMetaObject::invokeMethod(settings,"selectPage",Q_ARG(QVariant,"workflow")));
        const auto open=[&]{return QMetaObject::invokeMethod(readerSurfaceForTest(first.window),"showSettings") && QTest::qWaitFor([&]{return settings->isVisible();},3000);};
        const auto focus=[&](QQuickItem *control) {
            settings->requestActivate();if(!QTest::qWaitFor([&]{return QGuiApplication::focusWindow()==settings;},3000))return false;
            control->forceActiveFocus(Qt::TabFocusReason);
            auto *scroll=visualItem(settings->contentItem(),"settingsScroll");if(!scroll)return false;
            return QTest::qWaitFor([&]{const auto rect=control->mapRectToItem(scroll,control->boundingRect());return control->hasActiveFocus() && rect.top()>=-.5 && rect.bottom()<=scroll->height()+.5;},3000);
        };
        QVERIFY(open());auto *review=visualItem(settings->contentItem(),"settingsAiReviewBeforeSending");
        auto *language=visualItem(settings->contentItem(),"settingsOutputLanguage");QVERIFY(review && language);
        const bool known=!present || raw.metaType()==QMetaType::fromType<bool>();
        QCOMPARE(review->property("checkState").toInt(),known ? ((!present || raw.toBool())?int(Qt::Checked):int(Qt::Unchecked)) : int(Qt::PartiallyChecked));
        const auto edit=[&] {
            if(!focus(language))return false;QTest::keyClick(settings,Qt::Key_A,Qt::ControlModifier);
            for(const auto ch:QByteArray("German"))QTest::keyClick(settings,ch);
            if(!focus(review))return false;QTest::keyClick(settings,Qt::Key_Space);return true;
        };
        QVERIFY(edit());QTest::keyClick(settings,Qt::Key_Escape);QTRY_VERIFY(!settings->isVisible());
        QCOMPARE(first.workspace.aiOutputLanguage(),QVariant("French"));QCOMPARE(stored.contains(key),present);if(present)QCOMPARE(stored.value(key),raw);
        QCOMPARE(first.workspace.preference("ai",{}).toMap(),provider);
        QVERIFY(open());QVERIFY(edit());const bool wanted=review->property("checked").toBool();
        QVERIFY(QMetaObject::invokeMethod(settings,"save"));
        if(present && !raw.isValid()) {
            QVERIFY(settings->isVisible());QCOMPARE(first.workspace.aiOutputLanguage(),QVariant("French"));QVERIFY(!stored.value(key).isValid());
            auto *issue=visualItem(settings->contentItem(),"settingsWorkflowSaveIssue");QVERIFY(issue && issue->isVisible());
            QVERIFY(issue->property("text").toString().contains("could not be read"));
            const auto frame=issue->mapRectToScene(issue->boundingRect());QVERIFY(frame.top()>=0 && frame.bottom()<=settings->height()+.5);
            QTest::keyClick(settings,Qt::Key_Escape);QTRY_VERIFY(!settings->isVisible());
        } else {
            QTRY_VERIFY(!settings->isVisible());
            for(auto *workspace:{&first.workspace,&second.workspace}) {
                QCOMPARE(workspace->aiOutputLanguage(),QVariant("German"));QCOMPARE(workspace->aiReviewBeforeSending(),QVariant(wanted));
                QCOMPARE(workspace->activeReader()->aiState().value("input").toMap().value("summaryLanguage").toString(),QString("German"));
            }
        }
        QCOMPARE(first.workspace.preference("ai",{}).toMap(),provider);QCOMPARE(server.requests.size(),0);
    }

void ReaderChecks::readingWorkflowRejectsMalformedPairsAndPublishesOnlyTheLatestLanguage() {
        ReadingPreferenceGuard preferences;
        WorkspaceController first,second;auto *initial=first.activeReader();first.newTab();
        QVERIFY(first.setAiReadingWorkflow({{"outputLanguage","French"},{"reviewBeforeSending",true}}));
        for(const auto &bad:{QVariantMap{{"outputLanguage","German"},{"reviewBeforeSending","false"}},
                QVariantMap{{"outputLanguage",false},{"reviewBeforeSending",false}},QVariantMap{{"outputLanguage","German"},{"future",true}}}) {
            QVERIFY(!first.setAiReadingWorkflow(bad));QCOMPARE(first.aiOutputLanguage(),QVariant("French"));QCOMPARE(first.aiReviewBeforeSending(),QVariant(true));
        }
        bool replaced=false;
        const auto connection=connect(initial,&ReaderController::aiStateChanged,this,[&] {
            if(!replaced && initial->aiState().value("input").toMap().value("summaryLanguage").toString()=="German") {
                replaced=true;QVERIFY(first.setAiReadingWorkflow({{"outputLanguage","Italian"},{"reviewBeforeSending",false}}));
            }
        });
        QVERIFY(first.setAiOutputLanguage("German"));QVERIFY(replaced);disconnect(connection);
        for(auto *workspace:{&first,&second}) {
            QCOMPARE(workspace->aiOutputLanguage(),QVariant("Italian"));QCOMPARE(workspace->aiReviewBeforeSending(),QVariant(false));
            for(const auto &value:workspace->tabs()) {
                const auto tab=value.toMap();auto *reader=qobject_cast<ReaderController *>(tab.value("reader").value<QObject *>());QVERIFY(reader);
                QCOMPARE(reader->aiState().value("input").toMap().value("summaryLanguage").toString(),QString("Italian"));
            }
        }
    }

void ReaderChecks::readingWorkflowPairFailureRestoresBothValuesAndRetriesDurably() {
#ifndef Q_OS_LINUX
        QSKIP("The read-only file fixture applies to Linux settings storage");
#else
        QVERIFY(WorkspaceController::allWorkspaces().isEmpty());
        QSettings current;const auto format=current.format();QDir previous(QFileInfo(current.fileName()).absolutePath());
        QCOMPARE(previous.dirName(),QCoreApplication::organizationName());QVERIFY(previous.cdUp());
        QTemporaryDir scratch;QSettings::setPath(format,QSettings::UserScope,scratch.path());
        const auto restorePath=qScopeGuard([&]{QSettings::setPath(format,QSettings::UserScope,previous.absolutePath());});
        WorkspaceController workspace;QVERIFY(workspace.setAiReadingWorkflow({{"outputLanguage","French"},{"reviewBeforeSending",true},{"prereadingPolicy","ask"}}));
        QSettings fixture;const auto path=fixture.fileName(),directory=QFileInfo(path).absolutePath();const bool existed=fixture.contains("reader/preferences/aiReviewBeforeSending");
        QFile file(path);QVERIFY(file.open(QIODevice::ReadOnly));const auto original=file.readAll();file.close();
        const auto fp=QFile::permissions(path),dp=QFile::permissions(directory);
        const auto restorePermissions=qScopeGuard([&]{QFile::setPermissions(directory,dp);QFile::setPermissions(path,fp);});
        QVERIFY(QFile::setPermissions(path,QFileDevice::ReadOwner));QVERIFY(QFile::setPermissions(directory,QFileDevice::ReadOwner|QFileDevice::ExeOwner));
        QFile probe(directory+"/write-probe");if(probe.open(QIODevice::WriteOnly)){probe.close();QVERIFY(probe.remove());QSKIP("This runtime bypasses read-only fixture permissions");}
        QSignalSpy language(&workspace,&WorkspaceController::aiOutputLanguageChanged),review(&workspace,&WorkspaceController::aiReviewBeforeSendingChanged);
        QSignalSpy prereading(&workspace,&WorkspaceController::aiPrereadingPolicyChanged);
        const QVariantMap patch{{"outputLanguage","German"},{"reviewBeforeSending",false},{"prereadingPolicy","always"}};
        QVERIFY(!workspace.setAiReadingWorkflow(patch));QCOMPARE(language.size(),0);QCOMPARE(review.size(),0);
        QCOMPARE(prereading.size(),0);QCOMPARE(workspace.aiPrereadingPolicy(),QVariant("ask"));
        QCOMPARE(workspace.aiOutputLanguage(),QVariant("French"));QCOMPARE(workspace.aiReviewBeforeSending(),QVariant(true));
        QCOMPARE(fixture.contains("reader/preferences/aiReviewBeforeSending"),existed);
        QVERIFY(file.open(QIODevice::ReadOnly));QCOMPARE(file.readAll(),original);file.close();
        QVERIFY(QFile::setPermissions(directory,dp));QVERIFY(QFile::setPermissions(path,fp));
        QVERIFY(workspace.setAiReadingWorkflow(patch));QCOMPARE(language.size(),1);QCOMPARE(review.size(),1);
        QCOMPARE(prereading.size(),1);QCOMPARE(workspace.aiPrereadingPolicy(),QVariant("always"));
        QCOMPARE(workspace.aiOutputLanguage(),QVariant("German"));QCOMPARE(workspace.aiReviewBeforeSending(),QVariant(false));
        QCOMPARE(workspace.activeReader()->aiState().value("input").toMap().value("summaryLanguage").toString(),QString("German"));
#endif
    }

void ReaderChecks::prereadingSettingsKeepUnknownValuesCancelDraftsAndFollowOtherWindows() {
        ReadingPreferenceGuard preferences;ChatGptPreferenceGuard profiles;QSettings stored;
        const QString key="reader/preferences/aiPrereadingPolicy";stored.remove(key);stored.sync();
        WorkspaceController plain;QCOMPARE(plain.aiPrereadingPolicy(),QVariant("ask"));
        QVERIFY(!plain.setAiReadingWorkflow({{"outputLanguage","German"},{"prereadingPolicy",false}}));
        QVERIFY(!plain.setAiPrereadingPolicy("future"));QVERIFY(!stored.contains(key));
        stored.setValue(key,"future-prereading");stored.setValue("chatGptPlan/connectionMode","apiKey");stored.remove("chatGptPlan/accounts");stored.sync();
        QVERIFY(ChatGptAccounts::instance()->refreshConnection());
        NativeCorpus::Viewer first,second;QVERIFY(first.window && second.window);
        auto *a=first.window->findChild<QQuickWindow *>("settingsWindow"),*b=second.window->findChild<QQuickWindow *>("settingsWindow");QVERIFY(a && b);QVERIFY(QMetaObject::invokeMethod(a,"selectPage",Q_ARG(QVariant,"workflow")));QVERIFY(QMetaObject::invokeMethod(b,"selectPage",Q_ARG(QVariant,"workflow")));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(first.window),"showSettings"));
        QTRY_VERIFY(a->isVisible());
        auto *ac=visualItem(a->contentItem(),"settingsAiPrereadingPolicy"),*bc=visualItem(b->contentItem(),"settingsAiPrereadingPolicy");QVERIFY(ac && bc);
        QCOMPARE(ac->property("currentIndex").toInt(),-1);
        auto *accessible=QAccessible::queryAccessibleInterface(ac);QVERIFY(accessible);
        QVERIFY(accessible->text(QAccessible::Description).startsWith("Unrecognized saved preference."));
        const auto evidence=qEnvironmentVariable("LYRA_READER_PREREADING_EVIDENCE");
        if(!evidence.isEmpty()) {
            QVERIFY(QDir().mkpath(evidence));a->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),a);
            QSignalSpy frames(a,&QQuickWindow::frameSwapped);a->update();QTRY_VERIFY(!frames.isEmpty());
            QVERIFY(a->grabWindow().save(evidence+"/settings-unknown-prereading.png"));
        }
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(second.window),"showSettings"));QTRY_VERIFY(b->isVisible());
        QCOMPARE(bc->property("currentIndex").toInt(),-1);
        ac->setProperty("currentIndex",2);QVERIFY(QMetaObject::invokeMethod(ac,"activated",Q_ARG(int,2)));
        QVERIFY(QMetaObject::invokeMethod(a,"close"));QTRY_VERIFY(!a->isVisible());QCOMPARE(stored.value(key),QVariant("future-prereading"));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(first.window),"showSettings"));QTRY_VERIFY(a->isVisible());QCOMPARE(ac->property("currentIndex").toInt(),-1);
        ac->setProperty("currentIndex",1);QVERIFY(QMetaObject::invokeMethod(ac,"activated",Q_ARG(int,1)));
        QVERIFY(QMetaObject::invokeMethod(a,"save"));QTRY_VERIFY(!a->isVisible());
        QCOMPARE(first.workspace.aiPrereadingPolicy(),QVariant("always"));QTRY_COMPARE(bc->property("currentIndex").toInt(),1);
        bc->setProperty("currentIndex",2);QVERIFY(QMetaObject::invokeMethod(bc,"activated",Q_ARG(int,2)));
        QVERIFY(first.workspace.setAiPrereadingPolicy("ask"));QCOMPARE(bc->property("currentIndex").toInt(),2);
        QVERIFY(QMetaObject::invokeMethod(b,"close"));QTRY_VERIFY(!b->isVisible());QCOMPARE(stored.value(key),QVariant("ask"));
        const QVariantMap opaque{{"future",true}};stored.setValue(key,opaque);
        QVERIFY(first.workspace.setAiReviewBeforeSending(false));QCOMPARE(stored.value(key),QVariant(opaque));
    }

void ReaderChecks::automaticPrereadingUsesTheWholeDocumentConnectionWithoutReadingAnyCredential_data() {
        QTest::addColumn<bool>("legacy");QTest::addColumn<bool>("wholeDocument");
        for(bool legacy:{true,false})for(bool wholeDocument:{true,false})
            QTest::newRow(qPrintable(QString(legacy?"legacy":"unified")+(wholeDocument?"-granted":"-not-granted")))<<legacy<<wholeDocument;
    }

void ReaderChecks::automaticPrereadingUsesTheWholeDocumentConnectionWithoutReadingAnyCredential() {
        QFETCH(bool,legacy);QFETCH(bool,wholeDocument);
        ReadingPreferenceGuard preferences;ChatGptPreferenceGuard profiles;QSettings stored;
        stored.setValue("reader/preferences/aiPrereadingPolicy","always");stored.setValue("reader/preferences/aiReviewBeforeSending",true);
        if(legacy)stored.remove("chatGptPlan/connectionMode");else stored.setValue("chatGptPlan/connectionMode","chatGPT");
        stored.setValue("chatGptPlan/accounts",QVariantList{QVariantMap{{"id","synthetic-prereading-account"},{"connected",true},{"model","synthetic-chatgpt"}}});
        stored.setValue("chatGptPlan/selected","synthetic-prereading-account");stored.setValue("chatGptPlan/useForChat",true);stored.setValue("chatGptPlan/useForWholeDocument",wholeDocument);stored.sync();
        QVERIFY(ChatGptAccounts::instance()->refreshConnection());
        auto *vault=new FakeCredentialStore;WorkspaceController workspace(nullptr,vault);
        QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());
        engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
        QVERIFY(readerSurfaceForTest(window)->property("requiresAiTaskReview").toBool());
        QTemporaryDir scratch;const auto path=scratch.filePath("synthetic-prereading-connection.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        workspace.openFile(QUrl::fromLocalFile(path));auto *reader=workspace.activeReader();QTRY_VERIFY(reader->pageCount()==1 && !reader->pendingCommands());
        MockChatServer sentinel;QVERIFY(sentinel.listen());readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",sentinel.baseUrl()},{"model","synthetic-api"}});
        QVERIFY(workspace.chatGptAccounts()->refreshConnection());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,"chat")));reader->setAiInput("question","A synthetic question with an explicit reading preference");
        auto *panel=window->findChild<QObject *>("aiPanel");QVERIFY(panel);QVERIFY(QMetaObject::invokeMethod(panel,"prepareFromUi"));
        auto *review=window->findChild<QQuickWindow *>("aiTaskReviewWindow");QVERIFY(review);QTRY_VERIFY(review->isVisible());QTRY_VERIFY(review->property("canSend").toBool());
        const auto plan=reader->documentReading().value("plan").toMap();
        const bool chatGpt=!legacy || wholeDocument;
        QCOMPARE(plan.contains("chatgpt_account"),chatGpt);QCOMPARE(plan.value("model").toString(),QString(chatGpt?"synthetic-chatgpt":"synthetic-api"));
        if(chatGpt)QCOMPARE(plan.value("endpoint").toString(),QString("https://api.openai.com/v1/responses"));
        QCOMPARE(vault->requests.size(),0);QCOMPARE(sentinel.requests.size(),0);
        auto *choice=window->findChild<QObject *>("documentReadingPopup");QVERIFY(choice);QVERIFY(QMetaObject::invokeMethod(choice,"close"));
        QTRY_VERIFY(!review->isVisible());QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(vault->requests.size(),0);QCOMPARE(sentinel.requests.size(),0);
    }

void ReaderChecks::visibleTaskReviewRejectsRetiredOwnersAndLateVaultReplies_data() {
        QTest::addColumn<QString>("change");
        for(const auto *name:{"policy","connection","new-plan","workspace","hide","tab","reopen","window-close","late-vault"})
            QTest::newRow(name)<<QString::fromLatin1(name);
    }

void ReaderChecks::visibleTaskReviewRejectsRetiredOwnersAndLateVaultReplies() {
        QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign|Required property).*"));
        QFETCH(QString,change);ReadingPreferenceGuard preferences;ChatGptPreferenceGuard profiles;QSettings stored;
        stored.setValue("reader/preferences/aiReviewBeforeSending",true);
        stored.setValue("chatGptPlan/connectionMode","apiKey");stored.remove("chatGptPlan/accounts");stored.sync();
        MockChatServer server;QVERIFY(server.listen());QTemporaryDir scratch;
        const auto path=scratch.filePath("synthetic-retired-review.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());
        readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic-retired-review"}});QVERIFY(view.workspace.chatGptAccounts()->refreshConnection());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,"summary")));reader->setAiInput("action",5);
        readerSurfaceForTest(window)->setProperty("selection",QVariantMap{{"page",0},{"start",0},{"end",20}});QTRY_COMPARE(reader->pendingCommands(),0);
        auto *panel=window->findChild<QObject *>("aiPanel");QVERIFY(panel);QVERIFY(QMetaObject::invokeMethod(panel,"prepareFromUi"));
        auto *review=window->findChild<QQuickWindow *>("aiTaskReviewWindow");QVERIFY(review);QTRY_VERIFY(review->isVisible());
        const auto prepared=reader->aiState().value("plan").toMap();QVERIFY(!prepared.isEmpty());
        if(change=="policy")QVERIFY(view.workspace.setAiReviewBeforeSending(false));
        else if(change=="connection")readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","newer-synthetic-model"}});
        else if(change=="new-plan")reader->invalidateAiPlan();
        else if(change=="workspace")QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,"chat")));
        else if(change=="hide")QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showAiPanel",Q_ARG(QVariant,false)));
        else if(change=="tab")view.workspace.newTab();
        else if(change=="reopen")reader->openFile(QUrl::fromLocalFile(path));
        else if(change=="window-close")QVERIFY(window->close());
        else {
            // Emulate only an outstanding credential callback, never reading the system vault.
            readerSurfaceForTest(window)->setProperty("credentialReadId",12345.);readerSurfaceForTest(window)->setProperty("pendingAiReader",QVariant::fromValue(reader));
            readerSurfaceForTest(window)->setProperty("pendingAiPlan",prepared);readerSurfaceForTest(window)->setProperty("pendingAiPurpose","assistant");
            QVERIFY(view.workspace.setAiReviewBeforeSending(false));
            QCOMPARE(readerSurfaceForTest(window)->property("credentialReadId").toDouble(),-1.);QVERIFY(!readerSurfaceForTest(window)->property("pendingAiReader").value<QObject *>());
            emit view.workspace.credentials()->finished(12345,"read","synthetic-unused-secret",{});
        }
        QTRY_VERIFY(!review->isVisible());QVERIFY(QMetaObject::invokeMethod(review,"send"));
        QTRY_VERIFY(!reader->loading() && !reader->pendingCommands());QTest::qWait(80);
        QCOMPARE(server.requests.size(),0);QVERIFY(!reader->aiState().value("running").toBool());
        auto *credential=window->findChild<QObject *>("aiCredentialDialog");QVERIFY(credential);QVERIFY(!credential->property("visible").toBool());
    }

void ReaderChecks::auxiliaryAiTasksUseTheSameOptionalReview_data() {
        QTest::addColumn<QString>("route");QTest::addColumn<bool>("reviewEnabled");QTest::addColumn<bool>("cancelOwner");QTest::addColumn<bool>("chatGpt");QTest::addColumn<bool>("prereading");
        for(const auto &route:{QString("region"),QString("region-note"),QString("term"),QString("document-reading")})
            for(bool enabled:{true,false})QTest::newRow(qPrintable(route+(enabled?"-review":"-direct")))<<route<<enabled<<false<<false<<false;
        for(const auto &route:{QString("region"),QString("term"),QString("document-reading")})
            QTest::newRow(qPrintable(route+"-owner-close"))<<route<<true<<true<<false<<false;
        for(const auto &route:{QString("region"),QString("term"),QString("document-reading")})
            QTest::newRow(qPrintable(route+"-chatgpt-cancel"))<<route<<true<<true<<true<<false;
        for(const auto &route:{QString("region"),QString("term")})for(bool enabled:{true,false})
            QTest::newRow(qPrintable(route+(enabled?"-prereading-review":"-prereading-direct")))<<route<<enabled<<false<<false<<true;
    }

void ReaderChecks::auxiliaryAiTasksUseTheSameOptionalReview() {
        QFETCH(QString,route);QFETCH(bool,reviewEnabled);QFETCH(bool,cancelOwner);QFETCH(bool,chatGpt);QFETCH(bool,prereading);
        QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign|Required property).*"));
        ReadingPreferenceGuard preferences;ChatGptPreferenceGuard profiles;QSettings stored;
        stored.setValue("reader/preferences/aiReviewBeforeSending",reviewEnabled);
        stored.setValue("reader/preferences/aiPrereadingPolicy",prereading?"ask":"never");
        stored.setValue("chatGptPlan/connectionMode",chatGpt?"chatGPT":"apiKey");stored.remove("chatGptPlan/accounts");
        if(chatGpt) {stored.setValue("chatGptPlan/accounts",QVariantList{QVariantMap{{"id","synthetic-review-account"},{"connected",true},{"model","synthetic-responses-model"}}});stored.setValue("chatGptPlan/selected","synthetic-review-account");}stored.sync();
        MockChatServer server;QVERIFY(server.listen());QTemporaryDir scratch;
        const auto path=scratch.filePath("synthetic-auxiliary-review.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());
        const QVariantMap settings{{"baseUrl",server.baseUrl()},{"model","synthetic-auxiliary-review"}};
        readerSurfaceForTest(window)->setProperty("aiSettings",settings);readerSurfaceForTest(window)->setProperty("reduceMotion",true);QVERIFY(view.workspace.chatGptAccounts()->refreshConnection());
        QObject *origin=nullptr;QVariantMap prepared;QString token;int initialRequests=0;
        server.responses.append({{MockChatServer::delta({{"content","SYNTHETIC_AUXILIARY_REVIEW [p.1]"}}),QByteArray("data: [DONE]\n\n")},5,200});
        const auto skipChoice=[&] {
            auto *choice=window->findChild<QObject *>("documentReadingPopup");QVERIFY(choice);
            QTRY_VERIFY(choice->property("opened").toBool());QTRY_COMPARE(reader->documentReading().value("phase").toString(),QString("preview"));
            QCOMPARE(server.requests.size(),0);QVERIFY(QMetaObject::invokeMethod(choice,"continueWithout"));
            QTRY_COMPARE(reader->documentReading().value("phase").toString(),QString("skipped"));
        };
        if(route.startsWith("region")) {
            QVERIFY(reader->captureAiRegion(0,{{"x",60},{"y",55},{"width",420},{"height",180}},1));
            QTRY_VERIFY(!reader->aiRegion().value("image_png").toString().isEmpty());
            reader->setAiRegionQuestion("Explain this synthetic region.");QTRY_VERIFY(!reader->hasUnsavedReadingNotes() && !reader->pendingCommands());
            origin=window->findChild<QObject *>("aiRegionCard");QVERIFY(origin);QVERIFY(QMetaObject::invokeMethod(origin,"open"));
            if(route=="region-note") {
                reader->prepareAiRegion(settings);QTRY_VERIFY(!reader->pendingCommands() && !reader->aiState().value("plan").toMap().isEmpty());
                QVERIFY(reader->startAi("local",reader->aiState().value("plan").toMap()));
                QTRY_VERIFY(!reader->aiState().value("running").toBool());reader->flushAiRegionNote(false);
                QTRY_VERIFY(!reader->regionPersistencePending() && !reader->pendingCommands());QCOMPARE(server.requests.size(),1);initialRequests=1;
                server.responses.append({{MockChatServer::delta({{"content","SYNTHETIC_NOTE_RESULT [p.1]"}}),QByteArray("data: [DONE]\n\n")},5,200});
            }
            QVERIFY(QMetaObject::invokeMethod(origin,"prepareFromUi",Q_ARG(QVariant,route=="region-note")));
            if(prereading)skipChoice();
            if(reviewEnabled)QTRY_VERIFY(!reader->aiState().value("plan").toMap().isEmpty());
            else {QTRY_COMPARE(server.requests.size(),initialRequests+1);QTRY_VERIFY(!reader->aiState().value("running").toBool());}
            QTRY_COMPARE(reader->pendingCommands(),0);prepared=reader->aiState().value(reviewEnabled?"plan":"responsePlan").toMap();
        } else if(route=="document-reading") {
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openDocumentReading"));origin=window->findChild<QObject *>("documentReadingPopup");QVERIFY(origin);
            QVERIFY(QMetaObject::invokeMethod(origin,"prepare"));QTRY_COMPARE(reader->documentReading().value("phase").toString(),QString("preview"));
            prepared=reader->documentReading().value("plan").toMap();token=reader->documentReading().value("token").toString();
            auto *start=window->findChild<QObject *>("startDocumentReading");QVERIFY(start);QVERIFY(QMetaObject::invokeMethod(start,"clicked"));
        } else {
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,"translation")));
            auto *task=visualItem(window->contentItem(),"aiTranslationTask");QVERIFY(task);origin=task->findChild<QObject *>("aiTermPopup");QVERIFY(origin);
            QVariantMap request{{"action","SummarizeDocument"},{"current_page",0},{"question","LyraReader"},{"language","English"},
                {"base_url",server.baseUrl()},{"model","synthetic-auxiliary-review"},{"document_knowledge_pages",QVariantList{}},
                {"reasoning_mode","default"},{"reasoning_encoding","none"}};
            if(chatGpt){request.insert("chatgpt_account","synthetic-review-account");request.insert("model","synthetic-responses-model");}
            QVariant opened;QVERIFY(QMetaObject::invokeMethod(origin,"openFor",Q_RETURN_ARG(QVariant,opened),Q_ARG(QVariant,QVariant::fromValue(reader)),
                Q_ARG(QVariant,reader->documentGeneration()),Q_ARG(QVariant,request),Q_ARG(QVariant,QVariant::fromValue(window->contentItem())),Q_ARG(QVariant,QVariant{})));QCOMPARE(opened.toBool(),!prereading);
            if(prereading)skipChoice();
            QTRY_VERIFY(reader->readingTerm()->property("state").toMap().value("phase").toString()==(reviewEnabled?"preview":"done"));
            prepared=reader->readingTerm()->property("state").toMap().value("plan").toMap();
        }
        auto *review=window->findChild<QQuickWindow *>("aiTaskReviewWindow");QVERIFY(review);
        QByteArray reviewed;
        if(reviewEnabled) {
            QTRY_VERIFY(review->isVisible());QCOMPARE(server.requests.size(),initialRequests);
            if(cancelOwner) {
                if(chatGpt) {
                    QCOMPARE(prepared.value("chatgpt_account").toString(),QString("synthetic-review-account"));
                    QCOMPARE(prepared.value("endpoint").toString(),QString("https://api.openai.com/v1/responses"));
                    auto *show=review->findChild<QObject *>("showAiReviewBody");QVERIFY(show);QVERIFY(QMetaObject::invokeMethod(show,"clicked"));
                    auto *body=review->findChild<QObject *>("aiReviewWireBody");QVERIFY(body);
                    QCOMPARE(body->property("text").toString(),prepared.value("parts").toList().first().toMap().value("wire_body").toString());
                    QVERIFY(!view.workspace.credentials()->busy());
                }
                QVERIFY(QMetaObject::invokeMethod(origin,"close"));QTRY_VERIFY(!review->isVisible());
                QVERIFY(QMetaObject::invokeMethod(review,"send"));QTest::qWait(80);QCOMPARE(server.requests.size(),initialRequests);return;
            }
            QVERIFY(QMetaObject::invokeMethod(review,"cancel"));QTRY_VERIFY(!review->isVisible());QTest::qWait(50);QCOMPARE(server.requests.size(),initialRequests);
            if(route.startsWith("region"))QVERIFY(QMetaObject::invokeMethod(origin,"submitQuestion"));
            else if(route=="document-reading") {auto *start=window->findChild<QObject *>("startDocumentReading");QVERIFY(start);QVERIFY(QMetaObject::invokeMethod(start,"clicked"));}
            else QVERIFY(QMetaObject::invokeMethod(origin,"showReview"));
            QTRY_VERIFY(review->isVisible());auto *show=review->findChild<QObject *>("showAiReviewBody");QVERIFY(show);QVERIFY(QMetaObject::invokeMethod(show,"clicked"));
            auto *body=review->findChild<QObject *>("aiReviewWireBody");QVERIFY(body);reviewed=body->property("text").toString().toUtf8();
            QVERIFY(!reviewed.isEmpty());QCOMPARE(reviewed,prepared.value("parts").toList().first().toMap().value("wire_body").toString().toUtf8());
            // A mapped review can still be waiting for a reader command. Match
            // the enabled Send control rather than invoking its guarded handler early.
            qInfo()<<"Auxiliary review admission"<<review->property("canSend")<<reader->pendingCommands();
            QTRY_VERIFY2(review->property("canSend").toBool(),qPrintable(QString("Review current=%1 pending=%2 visible=%3 term=%4")
                .arg(review->property("current").toBool()).arg(reader->pendingCommands()).arg(review->isVisible())
                .arg(reader->readingTerm()->property("state").toMap().value("phase").toString())));
            QVERIFY(QMetaObject::invokeMethod(review,"send"));
        }
        QTRY_COMPARE(server.requests.size(),initialRequests+1);
        if(route=="document-reading")QTRY_COMPARE(reader->documentReading().value("phase").toString(),QString("ready"));
        else if(route=="term")QTRY_COMPARE(reader->readingTerm()->property("state").toMap().value("phase").toString(),QString("done"));
        else QTRY_VERIFY(!reader->aiState().value("running").toBool());
        const auto actual=server.requests.last();const auto wire=actual.mid(actual.indexOf("\r\n\r\n")+4);
        if(reviewEnabled)QCOMPARE(wire,reviewed);
        else QCOMPARE(wire,prepared.value("parts").toList().first().toMap().value("wire_body").toString().toUtf8());
        QVERIFY(!review->isVisible());QVERIFY(QMetaObject::invokeMethod(origin,"close"));
    }

void ReaderChecks::readingTasksUseAnIndependentOptionalReviewBeforeSending_data() {
        QTest::addColumn<QVariant>("savedReview");
        QTest::addColumn<bool>("requiresReview");
        QTest::newRow("enabled")<<QVariant(true)<<true;
        QTest::newRow("missing-keeps-existing-review")<<QVariant{}<<true;
        QTest::newRow("unknown-requires-review")<<QVariant("future-review-policy")<<true;
        QTest::newRow("explicitly-disabled")<<QVariant(false)<<false;
    }

void ReaderChecks::readingTasksUseAnIndependentOptionalReviewBeforeSending() {
        QFETCH(QVariant,savedReview);QFETCH(bool,requiresReview);
        ReadingPreferenceGuard preferences;ChatGptPreferenceGuard profiles;
        QSettings stored;const QString key=QStringLiteral("reader/preferences/aiReviewBeforeSending");
        if(savedReview.isValid())stored.setValue(key,savedReview);else stored.remove(key);
        stored.setValue("chatGptPlan/connectionMode","apiKey");stored.remove("chatGptPlan/accounts");stored.sync();
        MockChatServer server;QVERIFY(server.listen());
        server.responses.append({{MockChatServer::delta({{"content","SYNTHETIC_REVIEW_ANSWER [p.1]"}}),MockChatServer::usage(),QByteArray("data: [DONE]\n\n")},20,200});
        QTemporaryDir scratch;const auto path=scratch.filePath("synthetic-task-review.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        QFile source(path);QVERIFY(source.open(QIODevice::ReadOnly));const auto original=source.readAll();source.close();
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());
        readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic-review"}});
        QVERIFY(view.workspace.chatGptAccounts()->refreshConnection());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,"summary")));
        reader->setAiInput("action",5);readerSurfaceForTest(window)->setProperty("selection",QVariantMap{{"page",0},{"start",0},{"end",20}});
        QTRY_COMPARE(reader->pendingCommands(),0);
        const auto activate=[&](QQuickWindow *host,QQuickItem *button) {
            if(!QTest::qWaitForWindowExposed(host,3000)){qInfo()<<"Review activation: host not exposed"<<host;return false;}
            host->requestActivate();
            if(!QTest::qWaitFor([&]{return QGuiApplication::focusWindow()==host;},3000)) {
                qInfo()<<"Review activation: compositor focus did not reach host"<<host<<QGuiApplication::focusWindow();return false;
            }
            button->forceActiveFocus(Qt::TabFocusReason);
            if(!QTest::qWaitFor([&]{return button->hasActiveFocus() && host->activeFocusItem()==button;},3000)) {
                qInfo()<<"Review activation: item focus did not settle"<<button<<host->activeFocusItem();return false;
            }
            QSignalSpy rendered(host,&QQuickWindow::frameSwapped);host->update();
            if(!QTest::qWaitFor([&]{return !rendered.isEmpty();},3000)) {
                qInfo()<<"Review activation: focused host has no scene frame"<<host;return false;
            }
            if(!QTest::qWaitFor([&]{return button->isVisible() && button->isEnabled()
                    && button->hasActiveFocus() && host->activeFocusItem()==button
                    && QGuiApplication::focusWindow()==host;},3000)) {
                qInfo()<<"Review activation: focused control is not ready for input"<<button
                    <<button->isVisible()<<button->isEnabled()<<reader->pendingCommands();return false;
            }
            class KeyDelivery : public QObject {
            public:
                QStringList events;
                bool eventFilter(QObject *target,QEvent *event) override {
                    if(event->type()==QEvent::KeyPress || event->type()==QEvent::KeyRelease || event->type()==QEvent::ShortcutOverride) {
                        const auto *key=static_cast<QKeyEvent *>(event);
                        events.append(QStringLiteral("%1:%2:%3:%4").arg(target->objectName()).arg(int(event->type())).arg(key->key()).arg(key->isAutoRepeat()));
                    }
                    return false;
                }
            } delivery;
            host->installEventFilter(&delivery);button->installEventFilter(&delivery);
            connect(button,&QQuickItem::activeFocusChanged,&delivery,[&]{delivery.events.append(QStringLiteral("item-focus:%1").arg(button->hasActiveFocus()));});
            connect(button,&QQuickItem::enabledChanged,&delivery,[&]{delivery.events.append(QStringLiteral("item-enabled:%1").arg(button->isEnabled()));});
            connect(host,&QWindow::activeChanged,&delivery,[&]{delivery.events.append(QStringLiteral("window-active:%1").arg(host->isActive()));});
            connect(host,&QQuickWindow::activeFocusItemChanged,&delivery,[&]{delivery.events.append(QStringLiteral("window-focus:%1").arg(host->activeFocusItem()?host->activeFocusItem()->objectName():QStringLiteral("none")));});
            QSignalSpy pressed(button,SIGNAL(pressed()));
            QSignalSpy released(button,SIGNAL(released()));
            QSignalSpy clicked(button,SIGNAL(clicked()));
            const bool enabledBefore=button->isEnabled();const auto pendingBefore=reader->pendingCommands();
            const auto pressedBefore=button->property("pressed"),downBefore=button->property("down");
            if(button->objectName()==QStringLiteral("prepareAiRequest")) {
                auto *task=visualItem(host->contentItem(),"aiSummaryTaskScroll");
                if(!task)return false;
                // A deferred history query must not cancel a held activation.
                QTest::keyPress(host,Qt::Key_Space);
                const bool refreshed=QMetaObject::invokeMethod(task,"refreshMetadata");
                const bool held=button->isEnabled() && button->hasActiveFocus() && button->property("pressed").toBool();
                QTest::keyRelease(host,Qt::Key_Space);
                if(!refreshed || !held) {
                    qInfo()<<"Review activation: history refresh cancelled held Generate"<<delivery.events;
                    return false;
                }
            } else QTest::keyClick(host,Qt::Key_Space);
            const bool accepted=QTest::qWaitFor([&]{return !clicked.isEmpty();},3000);
            if(!accepted)qInfo()<<"Review activation: Space did not click the focused control"<<button<<host->activeFocusItem()<<QGuiApplication::focusWindow()
                <<"enabled before/after"<<enabledBefore<<button->isEnabled()<<"pending before/after"<<pendingBefore<<reader->pendingCommands()
                <<"pressed/down before"<<pressedBefore<<downBefore<<"after"<<button->property("pressed")<<button->property("down")
                <<"reader"<<reader->aiState().value("status")<<"operation"<<readerSurfaceForTest(window)->property("operationStatus")
                <<"events"<<delivery.events<<"press/release signals"<<pressed.size()<<released.size();
            return accepted;
        };
        QByteArray reviewedBody;
        for(int attempt=0;attempt<(requiresReview?2:1);++attempt) {
            QQuickItem *generate=nullptr;QTRY_VERIFY((generate=visualItem(window->contentItem(),"prepareAiRequest")) && generate->isEnabled());
            QVERIFY(activate(window,generate));QTRY_COMPARE(reader->pendingCommands(),0);
            if(!requiresReview)break;
            auto *review=window->findChild<QQuickWindow *>("aiTaskReviewWindow");QVERIFY(review);
            QTRY_VERIFY2(review->isVisible(),qPrintable(QString("attempt=%1 focus=%2 pending=%3 requires=%4 status=%5 plan=%6")
                .arg(attempt).arg(QGuiApplication::focusWindow()==window).arg(reader->pendingCommands())
                .arg(readerSurfaceForTest(window)->property("requiresAiTaskReview").toBool()).arg(readerSurfaceForTest(window)->property("operationStatus").toString())
                .arg(!reader->aiState().value("plan").toMap().isEmpty())));QCOMPARE(review->modality(),Qt::NonModal);QCOMPARE(review->transientParent(),window);
            QCOMPARE(review->flags()&Qt::WindowType_Mask,Qt::WindowFlags(Qt::Dialog));
            QVERIFY(review->minimumWidth()<review->maximumWidth());QCOMPARE(server.requests.size(),0);
            auto *disclosure=visualItem(review->contentItem(),"showAiReviewBody");QVERIFY(disclosure);
            QVERIFY(activate(review,disclosure));
            auto *body=review->findChild<QObject *>("aiReviewWireBody");QVERIFY(body);QVERIFY(body->property("readOnly").toBool());
            const auto parts=reader->aiState().value("plan").toMap().value("parts").toList();QCOMPARE(parts.size(),1);
            reviewedBody=parts.first().toMap().value("wire_body").toString().toUtf8();QVERIFY(!reviewedBody.isEmpty());
            QCOMPARE(body->property("text").toString().toUtf8(),reviewedBody);
            const auto evidence=qEnvironmentVariable("LYRA_READER_AI_REVIEW_EVIDENCE");
            // Keep real overflow on both attempts, independently of the platform font.
            review->resize(380,320);QTRY_COMPARE(review->width(),380);
            auto *primary=visualItem(review->contentItem(),"sendReviewedAiTask");QVERIFY(primary);
            QTRY_VERIFY(primary->mapRectToScene(primary->boundingRect()).bottom()<=review->height());
            auto *scroll=visualItem(review->contentItem(),"aiReviewBodyScroll");QVERIFY(scroll);
            QTRY_VERIFY2(qAbs(scroll->width()-(review->width()-40))<1 && scroll->height()>60,qPrintable(QString("review=%1x%2 content=%3x%4 scroll=%5x%6 parent=%7x%8").arg(review->width()).arg(review->height()).arg(review->contentItem()->width()).arg(review->contentItem()->height()).arg(scroll->width()).arg(scroll->height()).arg(scroll->parentItem()->width()).arg(scroll->parentItem()->height())));
            QVERIFY(!QAccessible::queryAccessibleInterface(body)->state().editable);
            auto *field=qobject_cast<QQuickItem *>(body);QVERIFY(field);review->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),review);
            field->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(field->hasActiveFocus());
            auto *viewport=scroll->property("contentItem").value<QQuickItem *>();QVERIFY(viewport);
            QTest::keyClick(review,Qt::Key_End,Qt::ControlModifier);
            QTRY_COMPARE(field->property("cursorPosition").toInt(),body->property("text").toString().size());
            QTRY_VERIFY(viewport->property("contentHeight").toDouble()>viewport->height());
            QTRY_VERIFY2(viewport->property("contentY").toDouble()>0,qPrintable(QString("cursor=%1 length=%2 rectY=%3 fieldH=%4 textH=%5 viewportH=%6 contentH=%7 y=%8").arg(field->property("cursorPosition").toInt()).arg(body->property("text").toString().size()).arg(field->property("cursorRectangle").toRectF().y()).arg(field->height()).arg(field->property("contentHeight").toDouble()).arg(viewport->height()).arg(viewport->property("contentHeight").toDouble()).arg(viewport->property("contentY").toDouble())));
            const auto cursor=field->property("cursorRectangle").toRectF();
            QTRY_VERIFY(field->mapRectToItem(viewport,cursor).bottom()<=viewport->height()+1);
            QCOMPARE(body->property("text").toString().toUtf8(),reviewedBody);
            QVERIFY(QMetaObject::invokeMethod(scroll,"applyReadingWheel",Q_ARG(QVariant,0),Q_ARG(QVariant,-5000)));
            QTRY_COMPARE(viewport->property("contentY").toDouble(),0.);
            review->resize(review->width()+20,review->height());QTest::qWait(60);
            QCOMPARE(viewport->property("contentY").toDouble(),0.);
            QTest::keyClick(review,Qt::Key_Home,Qt::ControlModifier);
            if(!evidence.isEmpty()) {
                QTest::qWait(60);
                QSignalSpy frames(review,&QQuickWindow::frameSwapped);review->update();QTRY_VERIFY(!frames.isEmpty());
                QVERIFY(review->grabWindow().save(evidence+"-"+QString::fromLatin1(QTest::currentDataTag())+QString("-%1.png").arg(attempt)));
            }
            if(attempt==0) {
                QTest::keyClick(review,Qt::Key_Escape);QTRY_VERIFY(!review->isVisible());
                QCOMPARE(server.requests.size(),0);QVERIFY(!reader->aiState().value("planSent").toBool());continue;
            }
            auto *send=visualItem(review->contentItem(),"sendReviewedAiTask");QVERIFY(send && send->isEnabled());QVERIFY(activate(review,send));
            QTRY_VERIFY(!review->isVisible());
        }
        QTRY_COMPARE(server.requests.size(),1);QTRY_VERIFY(!reader->aiState().value("running").toBool());QTRY_COMPARE(reader->pendingCommands(),0);
        const auto plan=reader->aiState().value("responsePlan").toMap();const auto sent=server.requests.first().mid(server.requests.first().indexOf("\r\n\r\n")+4);
        QCOMPARE(sent,plan.value("parts").toList().first().toMap().value("wire_body").toString().toUtf8());
        if(requiresReview)QCOMPARE(sent,reviewedBody);
        QCOMPARE(stored.contains(key),savedReview.isValid());if(savedReview.isValid())QCOMPARE(stored.value(key),savedReview);
        QVERIFY(!reader->hasUnsavedChanges());QVERIFY(source.open(QIODevice::ReadOnly));QCOMPARE(source.readAll(),original);
    }

void ReaderChecks::globalOutputLanguageSavesOutsideTheProviderAndReachesEveryReader_data() {
        QTest::addColumn<bool>("chatGpt");
        QTest::addColumn<bool>("unknown");
        for(bool account:{false,true})for(bool unknown:{false,true})
            QTest::newRow(qPrintable(QString(account?"chatgpt":"api")+(unknown?"-unknown":"-known")))<<account<<unknown;
    }

void ReaderChecks::globalOutputLanguageSavesOutsideTheProviderAndReachesEveryReader() {
        QFETCH(bool,chatGpt);
        QFETCH(bool,unknown);
        ReadingPreferenceGuard preferences;
        ChatGptPreferenceGuard profiles;
        QSettings saved;
        saved.setValue("chatGptPlan/connectionMode",chatGpt?"chatGPT":"apiKey");
        saved.remove("chatGptPlan/accounts");
        const QVariant original=unknown?QVariant(QVariantMap{{"future",true}}):QVariant("French");
        saved.setValue("reader/preferences/aiOutputLanguage",original);
        MockChatServer server;
        QVERIFY(server.listen());
        const QVariantMap provider{{"baseUrl",server.baseUrl()},{"model","synthetic-global-language"},{"opaque",true}};
        saved.setValue("reader/preferences/ai",provider);
        saved.sync();
        NativeCorpus::Viewer first,second;
        QVERIFY(first.window && second.window);
        readerSurfaceForTest(first.window)->setProperty("appearance",chatGpt?"dark":"light");
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(first.window),"showSettings"));
        auto *settings=first.window->findChild<QQuickWindow *>("settingsWindow");
        QVERIFY(settings);QVERIFY(QMetaObject::invokeMethod(settings,"selectPage",Q_ARG(QVariant,"workflow")));
        auto *field=visualItem(settings->contentItem(),"settingsOutputLanguage");
        QVERIFY2(field,"The global output language must be available in both connection modes");
        auto *issue=visualItem(settings->contentItem(),"settingsOutputLanguageIssue");
        QVERIFY(issue);
        QCOMPARE(issue->isVisible(),unknown);
        QCOMPARE(field->property("text").toString(),unknown?QString{}:QString("French"));
        const auto evidence=qEnvironmentVariable("LYRA_READER_OUTPUT_LANGUAGE_EVIDENCE");
        if(!evidence.isEmpty()) {
            QSignalSpy frames(settings,&QQuickWindow::frameSwapped);settings->update();
            QTRY_VERIFY(settings->isExposed() && !frames.isEmpty());
            settings->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),settings);
            field->forceActiveFocus(Qt::TabFocusReason);
            if(unknown) {
                auto *scroll=visualItem(settings->contentItem(),"settingsScroll");QVERIFY(scroll);
                QVERIFY(QMetaObject::invokeMethod(scroll,"revealItem",Q_ARG(QVariant,QVariant::fromValue(issue))));
            }
            QSignalSpy rendered(settings,&QQuickWindow::frameSwapped);settings->update();QTRY_VERIFY(!rendered.isEmpty());
            QVERIFY(settings->grabWindow().save(evidence+"-"+QTest::currentDataTag()+".png"));
        }
        // Saving unrelated settings must retain an unknown future representation.
        QVERIFY(QMetaObject::invokeMethod(settings,"save"));
        QTRY_VERIFY(!settings->isVisible());
        QCOMPARE(first.workspace.preference("aiOutputLanguage",{}),original);
        const auto edit=[&] {
            settings->requestActivate();
            if(!QTest::qWaitFor([&]{return QGuiApplication::focusWindow()==settings;},3000))return false;
            field->forceActiveFocus(Qt::TabFocusReason);
            QTest::keyClick(settings,Qt::Key_A,Qt::ControlModifier);
            for(const auto ch:QString("German"))QTest::keyClick(settings,ch.toLatin1());
            return field->property("text").toString()=="German";
        };
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(first.window),"showSettings"));
        QVERIFY(edit());
        QTest::keyClick(settings,Qt::Key_Escape);
        QTRY_VERIFY(!settings->isVisible());
        QCOMPARE(first.workspace.preference("aiOutputLanguage",{}),original);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(first.window),"showSettings"));
        QVERIFY(edit());
        QVERIFY(QMetaObject::invokeMethod(settings,"save"));
        QTRY_VERIFY(!settings->isVisible());
        QCOMPARE(first.workspace.preference("aiOutputLanguage",{}),QVariant("German"));
        for(auto *workspace:{&first.workspace,&second.workspace}) {
            QCOMPARE(workspace->activeReader()->aiState().value("input").toMap().value("summaryLanguage").toString(),QString("German"));
            QCOMPARE(workspace->preference("ai",{}).toMap(),provider);
        }
        first.workspace.newTab();
        QCOMPARE(first.workspace.activeReader()->aiState().value("input").toMap().value("language").toString(),QString("German"));
        first.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));
        QTRY_VERIFY(!first.workspace.activeReader()->loading() && first.workspace.activeReader()->pageCount()==1);
        QCOMPARE(first.workspace.activeReader()->aiState().value("input").toMap().value("summaryLanguage").toString(),QString("German"));
        QCOMPARE(server.requests.size(),0);
    }

void ReaderChecks::settingsProviderFieldsHaveVisibleBoundariesAndKeepDraftsPrivate_data() {
        QTest::addColumn<bool>("dark");
        QTest::newRow("light") << false;
        QTest::newRow("dark") << true;
    }

void ReaderChecks::settingsProviderFieldsHaveVisibleBoundariesAndKeepDraftsPrivate() {
        QFETCH(bool,dark);
        QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign|Required property).*"));
        ReadingPreferenceGuard preferences;
        ChatGptPreferenceGuard profiles;
        QSettings saved;
        saved.setValue("chatGptPlan/connectionMode","apiKey");
        saved.remove("chatGptPlan/accounts");
        saved.sync();
        auto *vault=new FakeCredentialStore;
        WorkspaceController workspace(nullptr,vault);
        const QVariantMap original{{"baseUrl","http://127.0.0.1:1/v1"},{"model","synthetic-settings-model"}};
        workspace.setPreference("ai",original);
        QQmlApplicationEngine engine;
        engine.addImageProvider("lyrapreview",new NativeImageProvider);
        engine.rootContext()->setContextProperty("workspace",&workspace);
        engine.load(QUrl("qrc:/qml/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        readerSurfaceForTest(window)->setProperty("appearance",dark?"dark":"light");
        QSignalSpy ownerFrames(window,&QQuickWindow::frameSwapped);
        window->update();
        QTRY_VERIFY(window->isExposed() && !ownerFrames.isEmpty());
        window->requestActivate();
        QTRY_COMPARE(QGuiApplication::focusWindow(),window);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showSettings"));
        auto *settings=window->findChild<QQuickWindow *>("settingsWindow");
        QVERIFY(settings);
        QVERIFY(QMetaObject::invokeMethod(settings,"selectPage",Q_ARG(QVariant,"ai")));
        QSignalSpy frames(settings,&QQuickWindow::frameSwapped);
        settings->update();
        QTRY_VERIFY(settings->isExposed() && !frames.isEmpty());
        settings->requestActivate();
        QTRY_COMPARE(QGuiApplication::focusWindow(),settings);
        const auto luminance=[](const QColor &color) {
            const auto linear=[](double value) {return value<=.04045 ? value/12.92 : std::pow((value+.055)/1.055,2.4);};
            return .2126*linear(color.redF())+.7152*linear(color.greenF())+.0722*linear(color.blueF());
        };
        const auto contrast=[&](const QColor &a,const QColor &b) {
            const auto x=luminance(a),y=luminance(b);
            return (qMax(x,y)+.05)/(qMin(x,y)+.05);
        };
        for(const char *name:{"settingsBaseUrl","settingsAiModel","settingsApiKey"}) {
            auto *field=visualItem(settings->contentItem(),name);
            QVERIFY2(field,name);
            field->setFocus(false);
            auto *background=field->property("background").value<QQuickItem *>();
            QVERIFY(background);
            const auto border=QQmlProperty(background,"border.color").read().value<QColor>();
            const auto fill=background->property("color").value<QColor>();
            QVERIFY2(contrast(border,fill)>=3,qPrintable(QString("%1 boundary contrast is %2").arg(name).arg(contrast(border,fill))));
            QVERIFY(contrast(field->property("color").value<QColor>(),fill)>=4.5);
            if(QByteArray(name)=="settingsBaseUrl")field->forceActiveFocus(Qt::TabFocusReason);
            else {
                for(int step=0;step<40 && !field->hasActiveFocus();++step) {
                    QTest::keyClick(settings,Qt::Key_Tab);
                    QCoreApplication::processEvents();
                }
            }
            QTRY_VERIFY(field->hasActiveFocus());
            auto *scroll=visualItem(settings->contentItem(),"settingsScroll");
            QVERIFY(scroll);
            auto *flick=scroll->property("contentItem").value<QQuickItem *>();
            QVERIFY(flick);
            QTRY_VERIFY(field->mapRectToItem(flick,field->boundingRect()).top()>=-1
                && field->mapRectToItem(flick,field->boundingRect()).bottom()<=flick->height()+1);
            QVERIFY(contrast(QQmlProperty(background,"border.color").read().value<QColor>(),settings->color())>=3);
            const auto prior=field->property("text").toString();
            QTest::keyClick(settings,Qt::Key_A,Qt::ControlModifier);
            const QString draft="SYNTHETIC_UNSAVED_DRAFT";
            for(const auto ch:draft)QTest::keyClick(settings,ch.toLatin1());
            QCOMPARE(field->property("text").toString(),draft);
            if(QByteArray(name)=="settingsApiKey") {
                QCOMPARE(field->property("echoMode").toInt(),2);
                QVERIFY(!field->property("displayText").toString().contains(draft));
            } else {
                QTest::keyClick(settings,Qt::Key_Z,Qt::ControlModifier);
                QCOMPARE(field->property("text").toString(),prior);
            }
            const auto capture=qEnvironmentVariable("LYRA_READER_SETTINGS_FIELDS_EVIDENCE");
            if(!capture.isEmpty()) {
                QSignalSpy ready(settings,&QQuickWindow::frameSwapped);
                settings->update();
                QTRY_VERIFY(!ready.isEmpty());
                QVERIFY(settings->grabWindow().save(capture+"-"+name+(dark?"-dark.png":"-light.png")));
            }
        }
        QTest::keyClick(settings,Qt::Key_Escape);
        QTRY_VERIFY(!settings->isVisible());
        QCOMPARE(workspace.preference("ai",{}).toMap(),original);
        QCOMPARE(vault->requests.size(),0);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showSettings"));
        QTRY_VERIFY(settings->isVisible());QVERIFY(QMetaObject::invokeMethod(settings,"selectPage",Q_ARG(QVariant,"ai")));
        QCOMPARE(visualItem(settings->contentItem(),"settingsBaseUrl")->property("text").toString(),original.value("baseUrl").toString());
        QCOMPARE(visualItem(settings->contentItem(),"settingsAiModel")->property("text").toString(),original.value("model").toString());
        QVERIFY(visualItem(settings->contentItem(),"settingsApiKey")->property("text").toString().isEmpty());
        QVERIFY(settings->close());
    }

void ReaderChecks::settingsCheckboxesHaveVisibleBordersAndKeyboardFocus_data() {
        QTest::addColumn<bool>("dark");QTest::newRow("light")<<false;QTest::newRow("dark")<<true;
    }

void ReaderChecks::settingsCheckboxesHaveVisibleBordersAndKeyboardFocus() {
        QFETCH(bool,dark);ReadingPreferenceGuard preferences;ChatGptPreferenceGuard profiles;QSettings saved;saved.setValue("chatGptPlan/connectionMode","apiKey");saved.remove("chatGptPlan/accounts");saved.sync();NativeCorpus::Viewer view;QVERIFY(view.window);readerSurfaceForTest(view.window)->setProperty("appearance",dark?"dark":"light");QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"showSettings"));auto *settings=view.window->findChild<QQuickWindow *>("settingsWindow");QVERIFY(settings);QTRY_VERIFY(settings->isVisible());settings->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),settings);auto *colors=readerSurfaceForTest(view.window)->property("colors").value<QObject *>();QVERIFY(colors);
        const auto luminance=[](const QColor &color){const auto linear=[](double channel){return channel<=.04045 ? channel/12.92 : std::pow((channel+.055)/1.055,2.4);};return .2126*linear(color.redF())+.7152*linear(color.greenF())+.0722*linear(color.blueF());};
        const auto contrast=[&](const QColor &a,const QColor &b){const auto x=luminance(a),y=luminance(b);return (qMax(x,y)+.05)/(qMin(x,y)+.05);};
        for(const char *name:{"settingsReduceMotion","settingsAiImageInput","settingsUseTemperature","settingsUseMaxTokens"}) {
            auto *control=visualItem(settings->contentItem(),name);QVERIFY2(control,name);QVERIFY(QMetaObject::invokeMethod(settings,"revealSetting",Q_ARG(QVariant,QVariant::fromValue<QObject *>(control))));QTRY_VERIFY(control->isVisible());control->setProperty("checked",false);control->setFocus(false);auto *indicator=control->property("indicator").value<QQuickItem *>();QVERIFY(indicator);const auto normalBorder=QQmlProperty(indicator,"border.color").read().value<QColor>(),fill=indicator->property("color").value<QColor>();QVERIFY2(contrast(normalBorder,fill)>=3,qPrintable(QString("%1 normal border %2 on %3 has contrast %4").arg(name,normalBorder.name(),fill.name()).arg(contrast(normalBorder,fill))));
            control->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(control->hasActiveFocus());QVERIFY(control->property("visualFocus").toBool());auto *ring=indicator->findChild<QQuickItem *>("checkboxFocusRing");QVERIFY(ring);QVERIFY(ring->isVisible());QCOMPARE(QQmlProperty(ring,"border.color").read().value<QColor>(),colors->property("focusRing").value<QColor>());QVERIFY(contrast(QQmlProperty(ring,"border.color").read().value<QColor>(),settings->color())>=3);
            QTest::keyClick(settings,Qt::Key_Space);const bool checked=control->property("checked").toBool();QVERIFY(checked);QCOMPARE(indicator->property("color").value<QColor>(),colors->property("selectedBg").value<QColor>());auto *mark=indicator->findChild<QQuickItem *>("checkboxMark");QVERIFY(mark);QVERIFY(mark->isVisible());QVERIFY(contrast(mark->property("strokeColor").value<QColor>(),indicator->property("color").value<QColor>())>=4.5);
            QTest::keyClick(settings,Qt::Key_Space);QVERIFY(!control->property("checked").toBool());
        }
        QTest::keyClick(settings,Qt::Key_Escape);QTRY_VERIFY(!settings->isVisible());
    }

void ReaderChecks::generationOptionsUseEveryApiRequestEntryAndMatchTheActualBody_data() {
        QTest::addColumn<QString>("route");QTest::addColumn<QString>("options");for(const char *route:{"panel","document-reading","region"})for(const char *options:{"missing","null","configured","zero","limit-only"})QTest::newRow(qPrintable(QString(route)+"-"+options))<<QString(route)<<QString(options);
    }

void ReaderChecks::generationOptionsUseEveryApiRequestEntryAndMatchTheActualBody() {
        QFETCH(QString,route);QFETCH(QString,options);ReadingPreferenceGuard preferences;ChatGptPreferenceGuard profiles;QSettings saved;saved.setValue("chatGptPlan/connectionMode","apiKey");saved.remove("chatGptPlan/accounts");saved.sync();MockChatServer server;QVERIFY(server.listen());server.responses.append({{MockChatServer::delta({{"content","Synthetic generation answer [p.1]."}}),QByteArray("data: [DONE]\n\n")},5});QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("generation.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());QVariantMap settings{{"baseUrl",server.baseUrl()},{"model","synthetic-generation"},{"reasoningMode","default"},{"reasoningEncoding","none"},{"imageInput",false}};
        if(options=="null"){settings.insert("temperature",QVariant::fromValue(nullptr));settings.insert("maxTokens",QVariant::fromValue(nullptr));}else if(options=="configured"){settings.insert("temperature",.7);settings.insert("maxTokens",1024);}else if(options=="zero"){settings.insert("temperature",0.);settings.insert("maxTokens",64);}else if(options=="limit-only"){settings.insert("temperature",QVariant::fromValue(nullptr));settings.insert("maxTokens",4096);}readerSurfaceForTest(view.window)->setProperty("aiSettings",settings);QVERIFY(view.workspace.chatGptAccounts()->refreshConnection());QCOMPARE(view.workspace.chatGptAccounts()->connectionMode(),QString("apiKey"));
        QVariantMap plan;QString token;
        if(route=="panel") {QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"showAiPanel",Q_ARG(QVariant,true)));auto *panel=view.window->findChild<QObject *>("aiPanel");QVERIFY(panel);reader->setAiInput("view","summary");reader->setAiInput("action",0);QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY2(!reader->aiState().value("plan").toMap().isEmpty(),qPrintable(reader->aiState().value("status").toString()+" / "+readerSurfaceForTest(view.window)->property("operationStatus").toString()));plan=reader->aiState().value("plan").toMap();}
        else if(route=="document-reading") {QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"openDocumentReading"));auto *reading=view.window->findChild<QObject *>("documentReadingPopup");QVERIFY(reading);QVERIFY(QMetaObject::invokeMethod(reading,"prepare"));QTRY_COMPARE_WITH_TIMEOUT(reader->documentReading().value("phase").toString(),QString("preview"),10000);plan=reader->documentReading().value("plan").toMap();token=reader->documentReading().value("token").toString();}
        else {QVERIFY(reader->captureAiRegion(0,{{"x",60},{"y",55},{"width",420},{"height",180}},1));QTRY_VERIFY(!reader->aiRegion().value("image_png").toString().isEmpty());reader->setAiRegionQuestion("Explain this synthetic region");QTRY_VERIFY(!reader->hasUnsavedReadingNotes() && !reader->pendingCommands());reader->prepareAiRegion(settings);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY2(!reader->aiState().value("plan").toMap().isEmpty(),qPrintable(reader->aiState().value("status").toString()+" / "+readerSurfaceForTest(view.window)->property("operationStatus").toString()));plan=reader->aiState().value("plan").toMap();}
        const auto parts=plan.value("parts").toList();QCOMPARE(parts.size(),1);const auto body=parts.first().toMap().value("wire_body").toString().toUtf8();const auto json=QJsonDocument::fromJson(body).object();const bool customTemperature=options=="configured" || options=="zero",customLimit=customTemperature || options=="limit-only";QCOMPARE(json.contains("temperature"),customTemperature);QCOMPARE(json.contains("max_tokens"),customLimit);if(customTemperature)QVERIFY(qAbs(json.value("temperature").toDouble()-(options=="zero"?0.:.7))<1e-6);if(customLimit)QCOMPARE(json.value("max_tokens").toInt(),options=="zero"?64:options=="limit-only"?4096:1024);QCOMPARE(server.requests.size(),0);
        if(route=="document-reading"){QVERIFY(reader->startDocumentReading("local",plan,token));QTRY_VERIFY_WITH_TIMEOUT(reader->documentReading().value("phase").toString()=="ready" || reader->documentReading().value("phase").toString()=="failed",10000);QVERIFY2(reader->documentReading().value("phase").toString()=="ready",qPrintable(reader->documentReading().value("message").toString()));}else {QVERIFY(reader->startAi("local",plan));QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("running").toBool(),10000);}QTRY_COMPARE(server.requests.size(),1);const auto sent=server.requests.first();QCOMPARE(sent.mid(sent.indexOf("\r\n\r\n")+4),body);
    }

void ReaderChecks::generationOptionsRejectNonJsonValuesBeforeAnyProviderDefault_data() {
        QTest::addColumn<QString>("route");QTest::addColumn<QString>("field");QTest::addColumn<QVariant>("bad");for(const char *route:{"panel","document-reading","term"})for(const char *field:{"temperature","max_tokens"})for(const auto &entry:QList<QPair<QString,QVariant>>{{"nan",std::numeric_limits<double>::quiet_NaN()},{"infinity",std::numeric_limits<double>::infinity()},{"bool",false},{"string","unsupported"},{"object",QVariantMap{{"future",true}}}})QTest::newRow(qPrintable(QString(route)+"-"+field+"-"+entry.first))<<QString(route)<<QString(field)<<entry.second;
    }

void ReaderChecks::generationOptionsRejectNonJsonValuesBeforeAnyProviderDefault() {
        QFETCH(QString,route);QFETCH(QString,field);QFETCH(QVariant,bad);if(bad.metaType().id()==QMetaType::Double)QVERIFY(QJsonObject::fromVariantMap({{field,bad}}).value(field).isNull());MockChatServer server;QVERIFY(server.listen());QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("invalid-generation.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));ReaderController reader;reader.openFile(QUrl::fromLocalFile(path));QTRY_VERIFY(reader.pageCount()==1 && !reader.loading() && !reader.pendingCommands());QVariantMap request{{"action","SummarizePage"},{"current_page",0},{"base_url",server.baseUrl()},{"model","synthetic-generation"},{"temperature",QVariant{}},{"max_tokens",QVariant{}},{"reasoning_mode","default"},{"reasoning_encoding","none"},{"selection",QVariant{}},{"question",QVariant{}},{"language",QVariant{}},{"history",QVariantList{}},{"region",QVariant{}},{"document_knowledge",false},{"document_knowledge_text",QVariant{}},{"document_knowledge_pages",QVariantList{}}};request.insert(field,bad);
        if(route=="document-reading") {request.insert("action","SummarizeDocument");request.insert("document_knowledge",true);reader.prepareDocumentReading(request);QTRY_COMPARE_WITH_TIMEOUT(reader.documentReading().value("phase").toString(),QString("failed"),10000);QVERIFY(reader.documentReading().value("message").toString().contains(field));QVERIFY(reader.documentReading().value("plan").toMap().isEmpty());}
        else if(route=="term") {auto *term=qobject_cast<ReadingTermController *>(reader.readingTerm());QVERIFY(term);request.insert("question","synthetic term");request.insert("action","SummarizeDocument");QVERIFY(term->prepare(request));QTRY_COMPARE_WITH_TIMEOUT(term->state().value("phase").toString(),QString("failed"),10000);QVERIFY(term->state().value("status").toString().contains(field));QVERIFY(term->state().value("plan").toMap().isEmpty());}
        else {reader.prepareAi(request);QTRY_VERIFY_WITH_TIMEOUT(!reader.pendingCommands() && reader.aiState().value("status").toString().contains(field),10000);QVERIFY(reader.aiState().value("plan").toMap().isEmpty());}
        QCOMPARE(server.requests.size(),0);QVERIFY(!reader.hasUnsavedChanges());
    }

void ReaderChecks::reasoningSettingsInspectTheActualWireFieldAndRejectNewInvalidDrafts_data() {
        QTest::addColumn<bool>("dark");QTest::newRow("light")<<false;QTest::newRow("dark")<<true;
    }

void ReaderChecks::reasoningSettingsInspectTheActualWireFieldAndRejectNewInvalidDrafts() {
        QFETCH(bool,dark);QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign|Required property).*"));ReadingPreferenceGuard preferences;ChatGptPreferenceGuard profiles;QSettings saved;saved.setValue("chatGptPlan/connectionMode","apiKey");saved.remove("chatGptPlan/accounts");saved.sync();MockChatServer sentinel;QVERIFY(sentinel.listen());auto *vault=new FakeCredentialStore;WorkspaceController workspace(nullptr,vault);QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);readerSurfaceForTest(window)->setProperty("appearance",dark?"dark":"light");
        const auto ownerFrame=[&]{QSignalSpy frames(window,&QQuickWindow::frameSwapped);window->update();return QTest::qWaitFor([&]{return window->isExposed() && !frames.isEmpty();},3000);};
        const QStringList modes{"default","off","low","high","max"},encodings{"none","thinking","reasoning_effort","output_config","reasoning.effort"};const QVariantMap original{{"baseUrl",sentinel.baseUrl()},{"model","synthetic-settings-only"},{"reasoningMode","default"},{"reasoningEncoding","none"},{"opaque",QVariantMap{{"keep",true}}}};
        for(int mode=0;mode<modes.size();++mode)for(int encoding=0;encoding<encodings.size();++encoding) {
            qInfo()<<"Reasoning inspection"<<modes[mode]<<encodings[encoding];workspace.setPreference("ai",original);readerSurfaceForTest(window)->setProperty("aiSettings",original);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showSettings"));auto *settings=window->findChild<QQuickWindow *>("settingsWindow");QVERIFY(settings);QVERIFY(QMetaObject::invokeMethod(settings,"selectPage",Q_ARG(QVariant,"ai")));QTRY_VERIFY(settings->isVisible());QSignalSpy exposedFrame(settings,&QQuickWindow::frameSwapped);settings->requestActivate();settings->update();QTRY_VERIFY(settings->isExposed() && !exposedFrame.isEmpty());auto *modeItem=visualItem(settings->contentItem(),"settingsReasoningMode"),*encodingItem=visualItem(settings->contentItem(),"settingsReasoningEncoding"),*description=visualItem(settings->contentItem(),"settingsReasoningInspection");QVERIFY(modeItem && encodingItem && description);modeItem->setProperty("currentIndex",mode);encodingItem->setProperty("currentIndex",encoding);
            const bool valid=mode==0 || (mode==1 && (encoding==1 || encoding==4)) || (mode>=2 && encoding>=2);const auto inspected=workspace.inspectReasoning(modes[mode],encodings[encoding]);QCOMPARE(inspected.value("valid").toBool(),valid);QCOMPARE(settings->property("reasoningBlocksSave").toBool(),!valid);
            QQuickItem *saveButton=nullptr;std::function<void(QQuickItem *)> findSave=[&](QQuickItem *item){if(item->inherits("QQuickButton") && item->property("text").toString()=="Save")saveButton=item;for(auto *child:item->childItems())findSave(child);};findSave(settings->contentItem());QVERIFY(saveButton);QCOMPARE(saveButton->isEnabled(),valid);auto *colors=readerSurfaceForTest(window)->property("colors").value<QObject *>();QVERIFY(colors);const auto expectedColor=colors->property(valid?"textPrimary":"textDisabled").value<QColor>();QCOMPARE(QQmlProperty(saveButton,"palette.buttonText").read().value<QColor>(),expectedColor);auto *saveText=saveButton->property("contentItem").value<QQuickItem *>();QVERIFY(saveText);QCOMPARE(saveText->property("color").value<QColor>(),expectedColor);
            const auto evidence=qEnvironmentVariable("LYRA_READER_REASONING_INSPECTION_EVIDENCE");if(!evidence.isEmpty() && mode==1 && (encoding==0 || encoding==1)){auto *scroll=visualItem(settings->contentItem(),"settingsScroll");QVERIFY(scroll);auto *flick=scroll->property("contentItem").value<QQuickItem *>();QVERIFY(flick);flick->setProperty("contentY",qMax(0.0,flick->property("contentHeight").toDouble()-flick->height()));QSignalSpy frames(settings,&QQuickWindow::frameSwapped);settings->update();QTRY_VERIFY(!frames.isEmpty());QVERIFY(settings->grabWindow().save(evidence+(valid?"-valid":"-invalid")+(dark?"-dark.png":"-light.png")));}
            if(valid) {
                QString field;QVariant value;
                if(mode==1 && encoding==1){field="thinking";value=QVariantMap{{"type","disabled"}};}
                else if(mode>0){field=encoding==2?"reasoning_effort":encoding==3?"output_config":"reasoning";const QString effort=mode==1?"none":modes[mode];value=encoding==2?QVariant(effort):QVariant(QVariantMap{{"effort",effort}});}
                QCOMPARE(inspected.value("field").toString(),field);if(!field.isEmpty()){QCOMPARE(inspected.value("value"),value);QVERIFY(description->property("text").toString().contains(field));}else QVERIFY(description->property("text").toString().contains("No reasoning JSON field"));
                QVERIFY(QMetaObject::invokeMethod(settings,"save"));QTRY_VERIFY(!settings->isVisible());QVERIFY(ownerFrame());const auto stored=workspace.preference("ai",{}).toMap();QCOMPARE(stored.value("reasoningMode").toString(),modes[mode]);QCOMPARE(stored.value("reasoningEncoding").toString(),encodings[encoding]);QCOMPARE(stored.value("opaque"),original.value("opaque"));
            } else {
                QCOMPARE(inspected.value("code").toString(),QString("invalid_settings"));QVERIFY(!inspected.value("message").toString().isEmpty());QCOMPARE(description->property("text").toString(),inspected.value("message").toString());auto *accessible=QAccessible::queryAccessibleInterface(encodingItem);QVERIFY(accessible);QVERIFY(accessible->text(QAccessible::Description).contains(inspected.value("message").toString()));const bool initialMotion=readerSurfaceForTest(window)->property("reduceMotion").toBool();const int initialGap=readerSurfaceForTest(window)->property("pageGap").toInt();auto *motion=visualItem(settings->contentItem(),"settingsReduceMotion"),*gap=visualItem(settings->contentItem(),"settingsPageGap");QVERIFY(motion && gap);motion->setProperty("checked",!initialMotion);gap->setProperty("value",initialGap+1);QVERIFY(QMetaObject::invokeMethod(settings,"save"));QVERIFY(settings->isVisible());QCOMPARE(workspace.preference("ai",{}).toMap(),original);QCOMPARE(readerSurfaceForTest(window)->property("reduceMotion").toBool(),initialMotion);QCOMPARE(readerSurfaceForTest(window)->property("pageGap").toInt(),initialGap);QVERIFY(settings->close());QVERIFY(ownerFrame());
            }
        }
        for(const QString &newerEncoding:{QString("thinking"),QString("output_config")}) {
            auto paired=original;paired.insert("reasoningMode","high");paired.insert("reasoningEncoding","reasoning_effort");workspace.setPreference("ai",paired);readerSurfaceForTest(window)->setProperty("aiSettings",paired);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showSettings"));auto *settings=window->findChild<QQuickWindow *>("settingsWindow");QVERIFY(settings);QTRY_VERIFY(settings->isVisible());auto *modeItem=visualItem(settings->contentItem(),"settingsReasoningMode"),*encodingItem=visualItem(settings->contentItem(),"settingsReasoningEncoding"),*description=visualItem(settings->contentItem(),"settingsReasoningInspection");QVERIFY(modeItem && encodingItem && description);modeItem->setProperty("currentIndex",2);QVERIFY(!settings->property("reasoningBlocksSave").toBool());auto newer=paired;newer.insert("reasoningEncoding",newerEncoding);workspace.setPreference("ai",newer);readerSurfaceForTest(window)->setProperty("aiSettings",newer);QVERIFY(settings->property("reasoningBlocksSave").toBool());QVERIFY(description->property("text").toString().contains("another window"));QVERIFY(QMetaObject::invokeMethod(settings,"save"));QVERIFY(settings->isVisible());QCOMPARE(workspace.preference("ai",{}).toMap(),newer);QVERIFY(settings->close());QVERIFY(ownerFrame());QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showSettings"));QTRY_VERIFY(settings->isVisible());QCOMPARE(modeItem->property("currentIndex").toInt(),3);QCOMPARE(encodingItem->property("currentIndex").toInt(),newerEncoding=="thinking"?1:3);QVERIFY(!settings->property("reasoningBlocksSave").toBool());QVERIFY(settings->close());QVERIFY(ownerFrame());
        }
        QCOMPARE(sentinel.requests.size(),0);QCOMPARE(workspace.activeReader()->pageCount(),0);
    }

void ReaderChecks::readingSettingsAnnounceCurrentAndUnknownValues_data() {
        QTest::addColumn<QString>("control");QTest::addColumn<QString>("purpose");QTest::addColumn<bool>("dark");
        for(bool dark:{false,true})for(const auto &entry:QList<QPair<QString,QString>>{{"settingsAppearance","Interface appearance"},{"settingsPaper","Paper appearance preset"},{"settingsRegionConversationStyle","Region conversation style"}})QTest::newRow(qPrintable(entry.first+(dark?"-dark":"-light")))<<entry.first<<entry.second<<dark;
    }

void ReaderChecks::readingSettingsAnnounceCurrentAndUnknownValues() {
        QFETCH(QString,control);QFETCH(QString,purpose);QFETCH(bool,dark);ReadingPreferenceGuard preferences;ChatGptPreferenceGuard profiles;auto *vault=new FakeCredentialStore;WorkspaceController workspace(nullptr,vault);QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
        const QString appearance=dark?"dark":"light";readerSurfaceForTest(window)->setProperty("appearance",appearance);readerSurfaceForTest(window)->setProperty("paperAppearance","original");QVERIFY(workspace.applyRegionConversationStyle("parchment"));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showSettings"));auto *settings=window->findChild<QQuickWindow *>("settingsWindow");QVERIFY(settings);QTRY_VERIFY(settings->isVisible());settings->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),settings);settings->resize(680,650);auto *item=visualItem(settings->contentItem(),control);QVERIFY(item);QVERIFY(QMetaObject::invokeMethod(settings,"revealSetting",Q_ARG(QVariant,QVariant::fromValue<QObject *>(item))));QTRY_VERIFY(item->isVisible());auto *accessible=QAccessible::queryAccessibleInterface(item);QVERIFY(accessible);QCOMPARE(accessible->text(QAccessible::Name),purpose);
        const QString initial=item->property("displayText").toString();QVERIFY(!initial.isEmpty());QVERIFY(!initial.contains("Unrecognized"));QCOMPARE(accessible->text(QAccessible::Description),initial);
        item->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(item->hasActiveFocus());QTest::keyClick(settings,Qt::Key_End);if(item->property("displayText").toString()==initial)QTest::keyClick(settings,Qt::Key_Home);QTRY_VERIFY(item->property("displayText").toString()!=initial);QCOMPARE(accessible->text(QAccessible::Description),item->property("displayText").toString());
        QTest::keyClick(settings,Qt::Key_Escape);QTRY_VERIFY(!settings->isVisible());QCOMPARE(readerSurfaceForTest(window)->property("appearance").toString(),appearance);QCOMPARE(readerSurfaceForTest(window)->property("paperAppearance").toString(),QString("original"));QCOMPARE(readerSurfaceForTest(window)->property("regionConversationStyle").toString(),QString("parchment"));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showSettings"));QTRY_VERIFY(settings->isVisible());QCOMPARE(accessible->text(QAccessible::Description),initial);QVERIFY(settings->close());
        readerSurfaceForTest(window)->setProperty("appearance","future-appearance");readerSurfaceForTest(window)->setProperty("paperAppearance","future-paper");workspace.setPreference("lyra.regionConversationStyle","future-conversation");QVERIFY(QMetaObject::invokeMethod(&workspace,"regionConversationStyleChanged"));QTRY_COMPARE(readerSurfaceForTest(window)->property("regionConversationStyle").toString(),QString("future-conversation"));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showSettings"));QTRY_VERIFY(settings->isVisible());QCOMPARE(item->property("currentIndex").toInt(),-1);QVERIFY(item->property("displayText").toString().contains("Unrecognized"));QCOMPARE(accessible->text(QAccessible::Description),item->property("displayText").toString());QVERIFY(QMetaObject::invokeMethod(settings,"save"));QTRY_VERIFY(!settings->isVisible());QCOMPARE(readerSurfaceForTest(window)->property("appearance").toString(),QString("future-appearance"));QCOMPARE(readerSurfaceForTest(window)->property("paperAppearance").toString(),QString("future-paper"));QCOMPARE(readerSurfaceForTest(window)->property("regionConversationStyle").toString(),QString("future-conversation"));
    }

void ReaderChecks::readingPresetSettingsKeepDraftsUnknownValuesAndNewerWindowChoices() {
        ReadingPreferenceGuard preferences;NativeCorpus::Viewer view,other;QVERIFY(view.window && other.window);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"showSettings"));auto *settings=view.window->findChild<QQuickWindow *>("settingsWindow");QVERIFY(settings);QTRY_VERIFY(settings->isVisible());
        auto *paper=settings->findChild<QObject *>("settingsPaper"),*appearance=settings->findChild<QObject *>("settingsAppearance");QVERIFY(paper && appearance);QCOMPARE(paper->property("count").toInt(),4);
        QVERIFY(settings->close());QVariant accepted;QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"applyReadingPreset",Q_RETURN_ARG(QVariant,accepted),Q_ARG(QVariant,"original")));QVERIFY(accepted.toBool());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"showSettings"));QTRY_VERIFY(settings->isVisible());QVERIFY(paper->setProperty("currentIndex",3));QVERIFY(QMetaObject::invokeMethod(paper,"activated",Q_ARG(int,3)));QCOMPARE(appearance->property("currentIndex").toInt(),1);
        QVERIFY(settings->close());QTRY_VERIFY(!settings->isVisible());QCOMPARE(readerSurfaceForTest(view.window)->property("paperAppearance").toString(),QString("original"));QCOMPARE(readerSurfaceForTest(other.window)->property("appearance").toString(),QString("light"));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"showSettings"));QTRY_VERIFY(settings->isVisible());QVERIFY(paper->setProperty("currentIndex",3));QVERIFY(QMetaObject::invokeMethod(paper,"activated",Q_ARG(int,3)));QVERIFY(QMetaObject::invokeMethod(settings,"save"));QTRY_VERIFY(!settings->isVisible());
        QCOMPARE(readerSurfaceForTest(view.window)->property("paperAppearance").toString(),QString("nightWhite"));QCOMPARE(readerSurfaceForTest(other.window)->property("paperAppearance").toString(),QString("nightWhite"));QCOMPARE(readerSurfaceForTest(other.window)->property("appearance").toString(),QString("dark"));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"showSettings"));QTRY_VERIFY(settings->isVisible());QCOMPARE(paper->property("currentIndex").toInt(),3);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(other.window),"applyReadingPreset",Q_RETURN_ARG(QVariant,accepted),Q_ARG(QVariant,"warm")));QVERIFY(accepted.toBool());
        auto *url=settings->findChild<QObject *>("settingsBaseUrl");QVERIFY(url);url->setProperty("text","http://127.0.0.1:1/reading-preset-test");QVERIFY(QMetaObject::invokeMethod(settings,"save"));QTRY_VERIFY(!settings->isVisible());
        for(auto *window:{view.window,other.window}){QCOMPARE(readerSurfaceForTest(window)->property("paperAppearance").toString(),QString("warm"));QCOMPARE(readerSurfaceForTest(window)->property("appearance").toString(),QString("light"));}
        readerSurfaceForTest(view.window)->setProperty("paperAppearance","future-paper");view.workspace.setPreference("paper","future-paper");QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"showSettings"));QTRY_VERIFY(settings->isVisible());QCOMPARE(paper->property("currentIndex").toInt(),-1);QVERIFY(paper->property("displayText").toString().contains("Unrecognized"));
        QVERIFY(QMetaObject::invokeMethod(settings,"save"));QTRY_VERIFY(!settings->isVisible());QCOMPARE(view.workspace.preference("paper").toString(),QString("future-paper"));QCOMPARE(readerSurfaceForTest(view.window)->property("paperAppearance").toString(),QString("future-paper"));
        readerSurfaceForTest(view.window)->setProperty("paperAppearance","warm");
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"showSettings"));QTRY_VERIFY(settings->isVisible());
        view.workspace.setPreference("paper","newer-unobserved-paper");view.workspace.setPreference("appearance","system");
        url->setProperty("text","http://127.0.0.1:1/unrelated-settings-change");
        QVERIFY(QMetaObject::invokeMethod(settings,"save"));QTRY_VERIFY(!settings->isVisible());
        QCOMPARE(view.workspace.preference("paper").toString(),QString("newer-unobserved-paper"));
        QCOMPARE(view.workspace.preference("appearance").toString(),QString("system"));
    }

void ReaderChecks::reentrantReadingPresetsNeverLeaveAWindowWithAnOldPair() {
        QTest::failOnWarning(QRegularExpression(".*(Binding loop|ReferenceError:|TypeError:).*"));
        ReadingPreferenceGuard preferences;NativeCorpus::Viewer view,other;QVERIFY(view.window && other.window);
        QVERIFY(view.workspace.metaObject()->indexOfMethod("applyReadingPreset(QString)")>=0);
        ReadingPresetObserver observer;bool replaced=false;
        observer.callback=[&]{if(replaced || readerSurfaceForTest(view.window)->property("paperAppearance").toString()!="night")return;replaced=true;bool ok=false;QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(&view.workspace),"applyReadingPreset",Q_RETURN_ARG(bool,ok),Q_ARG(QString,"warm")));QVERIFY(ok);};
        QVERIFY(connect(readerSurfaceForTest(view.window),SIGNAL(paperAppearanceChanged()),&observer,SLOT(notify())));
        bool ok=false;QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(&view.workspace),"applyReadingPreset",Q_RETURN_ARG(bool,ok),Q_ARG(QString,"night")));QVERIFY(ok);QVERIFY(replaced);
        for(auto *window:{view.window,other.window}){QCOMPARE(readerSurfaceForTest(window)->property("paperAppearance").toString(),QString("warm"));QCOMPARE(readerSurfaceForTest(window)->property("appearance").toString(),QString("light"));}
    }

void ReaderChecks::readingPresetPublishingGuardsClosedAndReentrantWorkspaces() {
        ReadingPreferenceGuard preferences;WorkspaceController first;auto middle=std::make_unique<WorkspaceController>();WorkspaceController last;
        QVERIFY(first.metaObject()->indexOfMethod("applyReadingPreset(QString)")>=0);
        ReadingPresetObserver observer;observer.callback=[&]{middle.reset();};
        QVERIFY(connect(&first,SIGNAL(readingPresetChanged()),&observer,SLOT(notify())));QSignalSpy delivered(&last,SIGNAL(readingPresetChanged()));QVERIFY(delivered.isValid());
        bool ok=false;QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(&first),"applyReadingPreset",Q_RETURN_ARG(bool,ok),Q_ARG(QString,"nightWhite")));QVERIFY(ok);QVERIFY(!middle);QCOMPARE(delivered.size(),1);
        bool replaced=false;observer.callback=[&]{if(replaced)return;replaced=true;bool nested=false;QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(&first),"applyReadingPreset",Q_RETURN_ARG(bool,nested),Q_ARG(QString,"warm")));QVERIFY(nested);};
        delivered.clear();QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(&first),"applyReadingPreset",Q_RETURN_ARG(bool,ok),Q_ARG(QString,"night")));QVERIFY(ok);QVERIFY(replaced);QCOMPARE(delivered.size(),1);QCOMPARE(last.property("readingPresetSnapshot").toMap().value("paper").toString(),QString("warm"));
        auto owner=std::make_unique<WorkspaceController>();WorkspaceController tail;QSignalSpy tailDelivered(&tail,SIGNAL(readingPresetChanged()));QVERIFY(tailDelivered.isValid());
        ReadingPresetObserver closing;closing.callback=[&]{owner.reset();};QVERIFY(connect(owner.get(),SIGNAL(readingPresetChanged()),&closing,SLOT(notify())));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(owner.get()),"applyReadingPreset",Q_RETURN_ARG(bool,ok),Q_ARG(QString,"nightWhite")));QVERIFY(ok);QVERIFY(!owner);QCOMPARE(tailDelivered.size(),1);QCOMPARE(tail.property("readingPresetSnapshot").toMap().value("paper").toString(),QString("nightWhite"));
    }

void ReaderChecks::regionConversationStylesKeepTheirDraftsAndGuardReentrantWindowOwners() {
        ReadingPreferenceGuard preferences;NativeCorpus::Viewer view,other;QVERIFY(view.window && other.window);
        QCOMPARE(view.workspace.property("regionConversationStyles").toList().size(),2);
        const auto apply=[](WorkspaceController &workspace,const QString &id){bool ok=false;return QMetaObject::invokeMethod(readerSurfaceForTest(&workspace),"applyRegionConversationStyle",Q_RETURN_ARG(bool,ok),Q_ARG(QString,id)) && ok;};
        QVERIFY(apply(view.workspace,"parchment"));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"showSettings"));auto *settings=view.window->findChild<QQuickWindow *>("settingsWindow");QVERIFY(settings);QTRY_VERIFY(settings->isVisible());
        auto *style=settings->findChild<QObject *>("settingsRegionConversationStyle");QVERIFY(style);QCOMPARE(style->property("count").toInt(),2);QCOMPARE(style->property("currentIndex").toInt(),1);
        style->setProperty("currentIndex",0);QVERIFY(QMetaObject::invokeMethod(style,"activated",Q_ARG(int,0)));QVERIFY(settings->close());
        QCOMPARE(readerSurfaceForTest(other.window)->property("regionConversationStyle").toString(),QString("parchment"));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"showSettings"));QTRY_VERIFY(settings->isVisible());style->setProperty("currentIndex",0);QVERIFY(QMetaObject::invokeMethod(style,"activated",Q_ARG(int,0)));QVERIFY(QMetaObject::invokeMethod(settings,"save"));QTRY_VERIFY(!settings->isVisible());
        for(auto *window:{view.window,other.window})QCOMPARE(readerSurfaceForTest(window)->property("regionConversationStyle").toString(),QString("window"));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"showSettings"));QTRY_VERIFY(settings->isVisible());QVERIFY(apply(other.workspace,"parchment"));QVERIFY(QMetaObject::invokeMethod(settings,"save"));QTRY_VERIFY(!settings->isVisible());
        QCOMPARE(view.workspace.preference("lyra.regionConversationStyle").toString(),QString("parchment"));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"showSettings"));QTRY_VERIFY(settings->isVisible());view.workspace.setPreference("lyra.regionConversationStyle","future-style");QVERIFY(QMetaObject::invokeMethod(settings,"save"));QTRY_VERIFY(!settings->isVisible());QCOMPARE(view.workspace.preference("lyra.regionConversationStyle").toString(),QString("future-style"));
        {NativeCorpus::Viewer reopened;QVERIFY(reopened.window);QCOMPARE(readerSurfaceForTest(reopened.window)->property("regionConversationStyle").toString(),QString("future-style"));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(reopened.window),"showSettings"));auto *unknown=reopened.window->findChild<QQuickWindow *>("settingsWindow");QVERIFY(unknown);QTRY_VERIFY(unknown->isVisible());auto *choice=unknown->findChild<QObject *>("settingsRegionConversationStyle");QVERIFY(choice);QCOMPARE(choice->property("currentIndex").toInt(),-1);QVERIFY(choice->property("displayText").toString().contains("Unrecognized"));QVERIFY(QMetaObject::invokeMethod(unknown,"save"));QCOMPARE(view.workspace.preference("lyra.regionConversationStyle").toString(),QString("future-style"));}
        QVERIFY(!apply(view.workspace,"unsupported"));QCOMPARE(view.workspace.preference("lyra.regionConversationStyle").toString(),QString("future-style"));
        WorkspaceController first;auto middle=std::make_unique<WorkspaceController>();WorkspaceController last;
        ReadingPresetObserver observer;bool replaced=false;observer.callback=[&]{if(replaced)return;replaced=true;middle.reset();QVERIFY(apply(first,"window"));};
        QVERIFY(connect(&first,SIGNAL(regionConversationStyleChanged()),&observer,SLOT(notify())));QSignalSpy delivered(&last,SIGNAL(regionConversationStyleChanged()));QVERIFY(delivered.isValid());
        QVERIFY(apply(first,"parchment"));QVERIFY(replaced);QVERIFY(!middle);QCOMPARE(delivered.size(),1);QCOMPARE(last.property("regionConversationStyle").toString(),QString("window"));
        for(auto *window:{view.window,other.window})QCOMPARE(readerSurfaceForTest(window)->property("regionConversationStyle").toString(),QString("window"));
    }

void ReaderChecks::regionConversationStylesKeepTheirFrozenCaptureAndPreview_data() {
        QTest::addColumn<QString>("appearance");QTest::addColumn<QString>("style");
        for(const auto &appearance:{QString("light"),QString("dark")})for(const auto &style:{QString("window"),QString("parchment")})QTest::newRow(qPrintable(appearance+"-"+style))<<appearance<<style;
    }

void ReaderChecks::regionConversationStylesKeepTheirFrozenCaptureAndPreview() {
        QFETCH(QString,appearance);QFETCH(QString,style);ReadingPreferenceGuard preferences;
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;QCOMPARE(view.workspace.property("regionConversationStyles").toList().size(),2);
        if(qEnvironmentVariableIsSet("LYRA_READER_REGION_STYLE_NARROW"))window->resize(700,600);
        MockChatServer server;QVERIFY(server.listen());readerSurfaceForTest(window)->setProperty("appearance",appearance);readerSurfaceForTest(window)->setProperty("reduceMotion",true);readerSurfaceForTest(window)->setProperty("secondaryRow","lyra");
        readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic-region-style"},{"futureSetting","keep-region-style"}});
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("region-style.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));QFile file(path);QVERIFY(file.open(QIODevice::ReadOnly));const auto sourceBytes=file.readAll();file.close();
        view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==1 && !reader->pendingCommands());QVERIFY(settleReaderViewport(window));reader->requestText(0);QTRY_COMPARE(reader->pendingCommands(),0);
        QVERIFY(reader->captureAiRegion(0,{{"x",60},{"y",55},{"width",420},{"height",180}},1));QTRY_VERIFY_WITH_TIMEOUT(reader->aiRegion().contains("image_png"),10000);
        auto *card=window->findChild<QQuickItem *>("aiRegionCard");QVERIFY(card);QVERIFY(QMetaObject::invokeMethod(card,"open"));QTRY_VERIFY_WITH_TIMEOUT(reader->aiRegionPaper().contains("rows") && !card->property("motionActive").toBool(),10000);
        QTRY_VERIFY_WITH_TIMEOUT(card->y()>=-1 && card->y()+card->height()<=card->parentItem()->height()+1,10000);
        auto *surface=window->findChild<QQuickItem *>("aiRegionCardSurface"),*question=window->findChild<QQuickItem *>("aiRegionQuestion"),*field=window->findChild<QQuickItem *>("aiRegionQuestionSurface");QVERIFY(surface && question && field);
        auto *colors=readerSurfaceForTest(window)->property("colors").value<QObject *>();QVERIFY(colors);const auto apply=[&](const QString &id){bool ok=false;return QMetaObject::invokeMethod(readerSurfaceForTest(&view.workspace),"applyRegionConversationStyle",Q_RETURN_ARG(bool,ok),Q_ARG(QString,id)) && ok;};
        QVERIFY(apply(style=="window" ? "parchment" : "window"));reader->setAiRegionQuestion("Keep this synthetic preview unchanged");QVERIFY(QMetaObject::invokeMethod(card,"prepare"));QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("plan").toMap().isEmpty() && !reader->pendingCommands(),10000);
        QVERIFY(settleRasterWork(reader));const auto capture=reader->aiRegion();const auto plan=reader->aiState().value("plan");const auto generation=reader->documentGeneration(),rasters=reader->completedRasters();const auto image=reader->aiRegionImage();QSignalSpy imageChanges(reader,&ReaderController::aiRegionImageChanged);
        const auto readConfig=[&]{const auto value=readerSurfaceForTest(window)->property("aiSettings");return value.metaType()==QMetaType::fromType<QJSValue>() ? value.value<QJSValue>().toVariant().toMap() : value.toMap();};const auto config=readConfig();
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showSettings"));auto *settings=window->findChild<QQuickWindow *>("settingsWindow");QVERIFY(settings);QTRY_VERIFY(settings->isVisible());auto *choice=settings->findChild<QObject *>("settingsRegionConversationStyle");QVERIFY(choice);const int index=style=="window" ? 0 : 1;choice->setProperty("currentIndex",index);QVERIFY(QMetaObject::invokeMethod(choice,"activated",Q_ARG(int,index)));QVERIFY(QMetaObject::invokeMethod(settings,"save"));QTRY_VERIFY(!settings->isVisible());
        QVERIFY(card->property("opened").toBool());QCOMPARE(readConfig(),config);
        auto *transcript=window->findChild<QQuickItem *>("aiRegionTranscript"),*crop=window->findChild<QQuickItem *>("aiRegionImage");QVERIFY(transcript && crop);
        auto *captureButton=window->findChild<QQuickItem *>("viewAiRegionCapture");QVERIFY(captureButton);
        auto *popup=window->findChild<QObject *>("aiRegionCapturePreview");QVERIFY(popup);
        auto *captureScroll=window->findChild<QQuickItem *>("aiRegionCaptureScroll");QVERIFY(captureScroll);
        QVERIFY(!popup->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(captureButton,"clicked"));QTRY_VERIFY(popup->property("visible").toBool());QTRY_COMPARE(crop->property("status").toInt(),1);
        const auto readable=[&]{const auto imageRect=crop->mapRectToItem(captureScroll,crop->boundingRect());return imageRect.height()>=32 && imageRect.top()>=-1 && imageRect.bottom()<=captureScroll->height()+1;};
        qInfo()<<"Region style actual viewport"<<window->size()<<"card"<<card->size()<<"transcript"<<transcript->height()<<"capture"<<crop->height();QVERIFY2(readable(),"The complete captured-area thumbnail must fit in its popover");
        QVERIFY(QMetaObject::invokeMethod(popup,"close"));QTRY_VERIFY(!popup->property("visible").toBool());
        QCOMPARE(card->property("parchment").toBool(),style=="parchment");QCOMPARE(surface->property("color").value<QColor>(),colors->property(style=="window" ? "raisedBg" : "panelBg").value<QColor>());QCOMPARE(question->property("placeholderTextColor").value<QColor>(),colors->property("textPlaceholder").value<QColor>());
        for(const auto &name:{"aiRegionPaperFold","aiRegionPaperFibres"}) {
            auto *decoration=visualItem(surface,name);QVERIFY(decoration);QCOMPARE(decoration->isVisible(),style=="parchment");
        }
        auto *tear=visualItem(window->contentItem(),"aiRegionPaperTear");QVERIFY(tear && tear->isVisible());
        if(style=="window")QCOMPARE(field->property("color").value<QColor>(),colors->property("fieldBg").value<QColor>());
        QTest::qWait(150);QCOMPARE(reader->aiRegion(),capture);QCOMPARE(reader->aiState().value("plan"),plan);QCOMPARE(reader->aiRegionImage(),image);QCOMPARE(imageChanges.size(),0);QCOMPARE(reader->documentGeneration(),generation);QCOMPARE(reader->completedRasters(),rasters);QCOMPARE(server.requests.size(),0);
        question->forceActiveFocus();QTRY_VERIFY(question->hasActiveFocus());
        if(style=="window")QCOMPARE(QQmlProperty(field,"border.color").read().value<QColor>(),colors->property("focusRing").value<QColor>());
        const auto snapshots=qEnvironmentVariable("LYRA_READER_REGION_STYLE_EVIDENCE");if(!snapshots.isEmpty())QVERIFY(window->grabWindow().save(snapshots+"-"+appearance+"-"+style+"-question.png"));
        reader->setAiRegionQuestion(QString{});QTRY_VERIFY(question->property("text").toString().isEmpty());if(!snapshots.isEmpty())QVERIFY(window->grabWindow().save(snapshots+"-"+appearance+"-"+style+"-empty.png"));
        auto *closeButton=window->findChild<QQuickItem *>("closeAiRegionCard");QVERIFY(closeButton);closeButton->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(closeButton->hasActiveFocus());QVERIFY(!question->hasActiveFocus());if(style=="window")QCOMPARE(QQmlProperty(field,"border.color").read().value<QColor>(),colors->property("controlBorder").value<QColor>());
        reader->setAiRegionQuestion("Preview before an explicit connection edit");QVERIFY(QMetaObject::invokeMethod(card,"prepare"));QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("plan").toMap().isEmpty() && !reader->pendingCommands(),10000);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showSettings"));QTRY_VERIFY(settings->isVisible());auto *baseUrl=settings->findChild<QObject *>("settingsBaseUrl");QVERIFY(baseUrl);baseUrl->setProperty("text",server.baseUrl()+"/changed");QVERIFY(QMetaObject::invokeMethod(settings,"save"));QTRY_VERIFY(reader->aiState().value("plan").toMap().isEmpty());QCOMPARE(readConfig().value("futureSetting").toString(),QString("keep-region-style"));
        if(qEnvironmentVariableIsSet("LYRA_READER_REGION_STYLE_NARROW")) {
            window->resize(640,440);QVERIFY(settleReaderViewport(window));QTRY_VERIFY_WITH_TIMEOUT(card->property("opened").toBool() && !card->property("motionActive").toBool() && card->y()>=-1 && card->y()+card->height()<=card->parentItem()->height()+1,10000);
            QVERIFY(QMetaObject::invokeMethod(captureButton,"clicked"));QTRY_VERIFY(popup->property("visible").toBool());
            QTRY_VERIFY2_WITH_TIMEOUT(readable(),"The complete capture must remain usable at the minimum window size",10000);
            QVERIFY(QMetaObject::invokeMethod(popup,"close"));QTRY_VERIFY(!popup->property("visible").toBool());
            auto *prepare=window->findChild<QQuickItem *>("prepareAiRegion"),*send=window->findChild<QQuickItem *>("sendAiRegion");QVERIFY(prepare && send);auto *status=window->findChild<QQuickItem *>("aiRegionRequestStatus"),*persistence=window->findChild<QQuickItem *>("aiRegionPersistenceStatus");QVERIFY(status && persistence);for(auto *button:{prepare,send,status,persistence}){if(!button->isVisible())continue;const auto bounds=button->mapRectToItem(card,button->boundingRect());QVERIFY(bounds.top()>=0 && bounds.bottom()<=card->height()+1);}
            qInfo()<<"Region style minimum actual viewport"<<window->size()<<"transcript"<<transcript->height()<<"capture"<<crop->height();if(!snapshots.isEmpty())QVERIFY(window->grabWindow().save(snapshots+"-"+appearance+"-"+style+"-minimum.png"));
            auto *actions=window->findChild<QQuickItem *>("aiRegionActions");QVERIFY(actions);
            actions->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(actions->hasActiveFocus());QTest::keyClick(window,Qt::Key_Space);
            auto *saveNote=window->findChild<QQuickItem *>("saveAiRegionNote");QVERIFY(saveNote);QTRY_VERIFY(saveNote->isVisible() && saveNote->isEnabled());
            if(!snapshots.isEmpty())QVERIFY(window->grabWindow().save(snapshots+"-"+appearance+"-"+style+"-minimum-actions.png"));
            QTest::keyClick(window,Qt::Key_Escape);
        }
        QCOMPARE(server.requests.size(),0);QVERIFY(file.open(QIODevice::ReadOnly));QCOMPARE(file.readAll(),sourceBytes);
    }

void ReaderChecks::settingsCredentialOnlyChangesStillInvalidatePendingReadsWithoutSystemVaultAccess() {
        ReadingPreferenceGuard preferences;auto *vault=new FakeCredentialStore;QSignalSpy vaultEvents(vault,&CredentialStore::finished);WorkspaceController workspace(nullptr,vault);QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("workspace",&workspace);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
        readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl","https://synthetic-settings.invalid/v1"},{"model","synthetic"},{"futureSetting","keep-on-key-change"}});
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showSettings"));auto *settings=window->findChild<QQuickWindow *>("settingsWindow");QVERIFY(settings);QVERIFY(QMetaObject::invokeMethod(settings,"selectPage",Q_ARG(QVariant,"ai")));QTRY_VERIFY(settings->isVisible());auto *key=settings->findChild<QObject *>("settingsApiKey");QVERIFY(key);
        readerSurfaceForTest(window)->setProperty("credentialReadId",777);readerSurfaceForTest(window)->setProperty("pendingAiReader",QVariant::fromValue(workspace.activeReader()));readerSurfaceForTest(window)->setProperty("pendingAiPlan",QVariantMap{{"host","synthetic-settings.invalid"}});key->setProperty("text","synthetic-style-settings-key");
        QVERIFY(QMetaObject::invokeMethod(settings,"save"));QTRY_VERIFY(!settings->isVisible());QCOMPARE(readerSurfaceForTest(window)->property("credentialReadId").toDouble(),-1.0);QVERIFY(!readerSurfaceForTest(window)->property("pendingAiReader").value<QObject *>());QCOMPARE(vault->requests.size(),1);QCOMPARE(vault->requests.first().secret,QString("synthetic-style-settings-key"));QVERIFY(key->property("text").toString().isEmpty());
        const auto persisted=workspace.preference("ai").toMap();QCOMPARE(persisted.value("futureSetting").toString(),QString("keep-on-key-change"));QVERIFY(!QJsonDocument::fromVariant(persisted).toJson().contains("synthetic-style-settings-key"));vault->reply(0);QTRY_VERIFY(!vault->busy());QCOMPARE(vaultEvents.size(),1);QCOMPARE(vaultEvents.first()[1].toString(),QString("write"));
    }

void ReaderChecks::auxiliaryGeometryClampsBeforeConvertingSavedValues() {
        QCOMPARE(AuxiliaryWindowPolicy::boundedSize({560,650},{0,0,1920,1080}),QSize(560,650));
        QCOMPARE(AuxiliaryWindowPolicy::boundedSize({3000,2000},{-1200,0,1200,800}),QSize(1168,768));
        QCOMPARE(AuxiliaryWindowPolicy::boundedSize({1e300,1e300},{0,0,1200,800}),QSize(560,650));
        QCOMPARE(AuxiliaryWindowPolicy::boundedSize({qQNaN(),-1},{0,0,800,600}),QSize(560,568));
        QCOMPARE(AuxiliaryWindowPolicy::boundedSize({1,1},{0,0,100,90}),QSize(68,58));
        QVERIFY(AuxiliaryWindowPolicy::boundedSize({560,650},{}).isEmpty());
    }

void ReaderChecks::auxiliaryGeometryPreservesPreferredSizeWhenAnOutputClampsIt() {
        QWindow owner;
        QWindow dialog;
        AuxiliaryWindowPolicy policy;
        QVERIFY(owner.screen());
        const QSize preferred{32768,32768};
        const QVariantMap saved{{"width",preferred.width()},{"height",preferred.height()}};
        QVERIFY(policy.prepare(&dialog,&owner,saved,560,650));
        const auto initial=dialog.size();
        QVERIFY(initial.width()<preferred.width() && initial.height()<preferred.height());
        const auto afterClamping=policy.geometry();
        QCOMPARE(afterClamping.value("width").toInt(),preferred.width());
        QCOMPARE(afterClamping.value("height").toInt(),preferred.height());

        const auto resizedWidth=initial.width()-24;
        QVERIFY(resizedWidth>=dialog.minimumWidth());
        dialog.resize(resizedWidth,initial.height());
        const auto afterResize=policy.geometry();
        QCOMPARE(afterResize.value("width").toInt(),resizedWidth);
        QCOMPARE(afterResize.value("height").toInt(),preferred.height());

        // A dialog already on screen must shrink once, keeping the user's
        // width edit and the still-constrained preferred height independent.
        const QRect smaller{1200,0,resizedWidth-8,initial.height()-12};
        policy.fitVisibleWindow(smaller);
        QCOMPARE(dialog.size(),QSize(resizedWidth,initial.height()));
        owner.show();
        dialog.show();
        QTRY_COMPARE(dialog.visibility(),QWindow::Windowed);
        const auto beforeMove=dialog.size();
        const auto preference=policy.geometry();
        const QRect destination{1200,0,beforeMove.width()-8,beforeMove.height()-12};
        policy.fitVisibleWindow(destination);
        const auto fitted=destination.size()-QSize(32,32);
        QTRY_COMPARE(dialog.size(),fitted);
        QCOMPARE(policy.geometry().value("width"),preference.value("width"));
        QCOMPARE(policy.geometry().value("height"),preference.value("height"));
        policy.fitVisibleWindow(QRect(0,0,4000,3000));
        QCOMPARE(dialog.size(),fitted);
        dialog.resize(fitted.width()+8,fitted.height());
        QCOMPARE(policy.geometry().value("width").toInt(),fitted.width()+8);
        QCOMPARE(policy.geometry().value("height"),preference.value("height"));
    }

void ReaderChecks::preferencesKeysOpenSettingsWithoutADocumentAndYieldToItsWindow() {
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;
        auto *settings=window->findChild<QQuickWindow *>("settingsWindow");QVERIFY(settings);QVERIFY(!settings->isVisible());
        const auto preferences=QKeySequence::fromString(QStringLiteral("Ctrl+,"),QKeySequence::PortableText);QVERIFY(!preferences.isEmpty());
        qInfo()<<"Platform Preferences key"<<preferences.toString(QKeySequence::PortableText);
        window->requestActivate();QVERIFY(QTest::qWaitForWindowActive(window,5000));QTRY_VERIFY(readerSurfaceForTest(window)->property("readerKeyboardEnabled").toBool());
        QTest::keySequence(window,preferences);QTRY_VERIFY(settings->isVisible());
        settings->requestActivate();QVERIFY(QTest::qWaitForWindowActive(settings,5000));QTRY_VERIFY(QGuiApplication::focusWindow()==settings);
        QCOMPARE(view.workspace.activeReader()->pageCount(),0);QCOMPARE(view.workspace.tabs().size(),1);
        auto *action=window->findChild<QObject *>("settingsAction"),*menu=window->findChild<QObject *>("settingsMenuItem");QVERIFY(action && menu);
        QCOMPARE(menu->property("action").value<QObject *>(),action);
        QTRY_VERIFY(!readerSurfaceForTest(window)->property("readerKeyboardEnabled").toBool());QVERIFY(action->property("shortcut").toString().isEmpty());
        QSignalSpy triggered(action,SIGNAL(triggered(QObject*)));QVERIFY(triggered.isValid());
        QTest::keySequence(settings,preferences);QTest::qWait(40);QVERIFY(triggered.isEmpty());QVERIFY(settings->isVisible());
        QTest::keyClick(settings,Qt::Key_Escape);QTRY_VERIFY(!settings->isVisible());QTRY_VERIFY(window->isActive());
        QTRY_VERIFY(readerSurfaceForTest(window)->property("readerKeyboardEnabled").toBool());
        QTest::keySequence(window,preferences);QTRY_VERIFY(settings->isVisible());QCOMPARE(triggered.size(),1);
        settings->requestActivate();QVERIFY(QTest::qWaitForWindowActive(settings,5000));QTRY_VERIFY(QGuiApplication::focusWindow()==settings);QTest::keyClick(settings,Qt::Key_Escape);QTRY_VERIFY(!settings->isVisible());
        QTRY_VERIFY(window->isActive());QTRY_VERIFY(readerSurfaceForTest(window)->property("readerKeyboardEnabled").toBool());QVERIFY(QMetaObject::invokeMethod(action,"trigger"));QTRY_VERIFY(settings->isVisible());
        QCOMPARE(triggered.size(),2);QVERIFY(settings->close());
        QCOMPARE(view.workspace.activeReader()->pageCount(),0);QVERIFY(!view.workspace.activeReader()->hasUnsavedChanges());

        // The offscreen plugin lets us deterministically return keyboard focus to
        // the fullscreen owner without closing its non-modal transient. A real
        // compositor decides whether to honor an activation request.
        if (QGuiApplication::platformName() == QStringLiteral("offscreen")) {
            auto *pane = readerSurfaceForTest(window);
            window->showFullScreen();
            window->requestActivate();
            QTRY_COMPARE(QGuiApplication::focusWindow(), window);
            QVERIFY(QMetaObject::invokeMethod(pane, "showSettings"));
            QTRY_VERIFY(settings->isVisible());
            settings->requestActivate();
            QTRY_COMPARE(QGuiApplication::focusWindow(), settings);
            QTRY_VERIFY(!pane->property("readerKeyboardEnabled").toBool());
            window->requestActivate();
            QTRY_COMPARE(QGuiApplication::focusWindow(), window);
            QVERIFY(settings->isVisible());
            QVERIFY(pane->property("readerKeyboardEnabled").toBool());
            QTest::keyClick(window, Qt::Key_F11);
            QTRY_COMPARE(window->visibility(), QWindow::Windowed);
            QVERIFY(settings->isVisible());
            settings->requestActivate();
            QTRY_COMPARE(QGuiApplication::focusWindow(), settings);
            QTRY_VERIFY(!pane->property("readerKeyboardEnabled").toBool());
            QTest::keyClick(settings, Qt::Key_Escape);
            QTRY_VERIFY(!settings->isVisible());
        }
    }

void ReaderChecks::settingsAreIndependentTransientWindowsWithSafeReopenAndOwnerLifetime() {
        WorkspaceController workspace;QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
        const auto oldMotion = readerSurfaceForTest(window)->property("reduceMotion");
        QSettings preferences;
        const QString motionKey = "reader/preferences/reduceMotion";
        const auto prior = preferences.value(motionKey);
        const auto restoreMotion = qScopeGuard([&] {
            if (prior.isValid()) preferences.setValue(motionKey, prior);
            else preferences.remove(motionKey);
        });
        WorkspaceController peer;
        QSignalSpy motionUpdates(&peer, &WorkspaceController::reduceMotionChanged);
        auto *settings=window->findChild<QQuickWindow *>("settingsWindow");
        QVERIFY(settings);
        QVERIFY(!settings->isVisible());
        const bool wayland=QGuiApplication::platformName().startsWith(QStringLiteral("wayland"));
        bool ownerFrameSubmitted=false,preparedAtFirstShow=false,frameBeforeFirstShow=false;
        QObject observations;
        if(wayland)
            connect(window,&QQuickWindow::frameSwapped,&observations,[&]{ownerFrameSubmitted=true;},Qt::QueuedConnection);
        connect(settings,&QWindow::visibleChanged,&observations,[&](bool shown) {
            if(!shown)return;
            preparedAtFirstShow=settings->transientParent()==window && settings->type()==Qt::Dialog && settings->modality()==Qt::NonModal;
            frameBeforeFirstShow=!wayland || ownerFrameSubmitted;
        });
        workspace.setPreference("auxiliarySettingsGeometry",QVariantMap{{"width",1e300},{"height",-10},{"x",-1e300},{"y",1e300}});
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showSettings"));QTRY_VERIFY(settings->isVisible());QVERIFY(preparedAtFirstShow);QVERIFY(settings->minimumWidth()<settings->maximumWidth());QVERIFY(settings->minimumHeight()<settings->maximumHeight());
        QVERIFY(frameBeforeFirstShow);
        const auto available=settings->screen()->availableGeometry();QVERIFY(settings->width()<=available.width());QVERIFY(settings->height()<=available.height());QVERIFY(!(settings->flags() & Qt::WindowStaysOnTopHint));
        auto *edges=settings->findChild<QQuickItem *>("settingsResizeFrame");
        QVERIFY(edges);
        QTRY_COMPARE(edges->isVisible(),wayland);
        // Hit test the same delegates offscreen without starting a native drag.
        // A compositor retains the right to refuse resizing.
        if(!wayland) edges->setVisible(true);
        QTRY_COMPARE(edges->width(),qreal(settings->width()));
        QTRY_COMPARE(edges->height(),qreal(settings->height()));
        for(const int h:{0,int(Qt::LeftEdge),int(Qt::RightEdge)}) {
            for(const int v:{0,int(Qt::TopEdge),int(Qt::BottomEdge)}) {
                const qreal x=!h ? edges->width()/2 : h==Qt::LeftEdge ? 1 : edges->width()-1;
                const qreal y=!v ? edges->height()/2 : v==Qt::TopEdge ? 1 : edges->height()-1;
                auto *hit=edges->childAt(x,y);
                if(!h && !v) { QVERIFY(!hit); continue; }
                QVERIFY(hit);
                QCOMPARE(hit->property("modelData").toInt(),h|v);
            }
        }
        if(QGuiApplication::platformName()=="offscreen") {
            QSignalSpy warnings(&engine,&QQmlEngine::warnings);
            QTest::mouseClick(settings,Qt::LeftButton,Qt::NoModifier,QPoint(settings->width()-2,settings->height()/2));
            QCOMPARE(warnings.count(),0);
        }
        if(!wayland) edges->setVisible(false);
        const bool observe=qEnvironmentVariableIsSet("LYRA_READER_CHECK_AUX_OBSERVE");
        if(observe) {
            QTRY_COMPARE(QGuiApplication::focusWindow(),settings);
            QTest::qWait(1800);
        }
        if(qEnvironmentVariableIsSet("LYRA_READER_CHECK_AUX_SNAPSHOT")){QTest::qWait(80);QVERIFY(settings->grabWindow().save(qEnvironmentVariable("LYRA_READER_CHECK_AUX_SNAPSHOT")));}
        auto *motion=settings->findChild<QObject *>("settingsReduceMotion");QVERIFY(motion);QCOMPARE(motion->property("checked").toBool(),oldMotion.toBool());motion->setProperty("checked",!oldMotion.toBool());
        auto *url=settings->findChild<QObject *>("settingsBaseUrl");auto *key=settings->findChild<QObject *>("settingsApiKey");QVERIFY(url && key);url->setProperty("text","http://127.0.0.1:1/cancelled");key->setProperty("text","synthetic-local-draft");QVERIFY(settings->close());QTRY_VERIFY(!settings->isVisible());QVERIFY(key->property("text").toString().isEmpty());QCOMPARE(readerSurfaceForTest(window)->property("reduceMotion"),oldMotion);
        if(observe)QTRY_COMPARE(QGuiApplication::focusWindow(),window);
        {
            // The mapped owner does not have to submit another frame to
            // reopen a dialog while compositor frame callbacks are withheld.
            const QSignalBlocker blockOwnerSignals(window);
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showSettings"));
            QTRY_VERIFY(settings->isVisible());
        }
        QVERIFY(url->property("text").toString()!="http://127.0.0.1:1/cancelled");
        const auto newSize=QSize(qMax(settings->minimumWidth(),settings->width()-40),qMax(settings->minimumHeight(),settings->height()-30));settings->resize(newSize);QTRY_COMPARE(settings->size(),newSize);QVERIFY(settings->close());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showSettings"));QTRY_VERIFY(settings->isVisible());QCOMPARE(settings->size(),newSize);QCOMPARE(motion->property("checked").toBool(),oldMotion.toBool());motion->setProperty("checked",!oldMotion.toBool());url->setProperty("text","http://127.0.0.1:1/saved");QVERIFY(QMetaObject::invokeMethod(settings,"save"));QTRY_VERIFY(!settings->isVisible());QCOMPARE(workspace.preference("ai").toMap().value("baseUrl").toString(),QString("http://127.0.0.1:1/saved"));QCOMPARE(workspace.preference("reduceMotion").toBool(),!oldMotion.toBool());
        QCOMPARE(motionUpdates.count(), 1);
        QCOMPARE(peer.reduceMotion(), !oldMotion.toBool());
        QCOMPARE(readerSurfaceForTest(window)->property("reduceMotion").toBool(), peer.reduceMotion());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showSettings"));QTRY_VERIFY(settings->isVisible());window->hide();QTRY_VERIFY(!settings->isVisible());
    }

void ReaderChecks::displayCalibrationValidatesPhysicalMetrics() {
        const auto normal=DisplayCalibration::resolve(1920,508);
        QVERIFY(normal.fallbackReason.isEmpty());QVERIFY(std::abs(normal.factor-4.0/3)<1e-9);
        const auto retina=DisplayCalibration::resolve(960,508);
        QVERIFY(retina.fallbackReason.isEmpty());QVERIFY(std::abs(retina.factor-2.0/3)<1e-9);
        for (const auto &metrics : std::vector<std::pair<double,double>>{{0,508},{1920,0},{1920,24},{1920,3001},{100000,508},{1,508},{qQNaN(),508},{1920,qInf()}}) {
            const auto bad=DisplayCalibration::resolve(metrics.first,metrics.second);
            QCOMPARE(bad.factor,1.0);QVERIFY(!bad.fallbackReason.isEmpty());
        }
        DisplayCalibration calibration;QQuickWindow window;
        calibration.setWindow(&window);QVERIFY(window.screen());
        const auto expected=DisplayCalibration::resolve(window.screen()->geometry().width(),window.screen()->physicalSize().width());
        QCOMPARE(calibration.factor(),expected.factor);
        calibration.setWindow(nullptr);QCOMPARE(calibration.factor(),1.0);QVERIFY(!calibration.fallbackReason().isEmpty());
        auto *closing=new QQuickWindow;calibration.setWindow(closing);QSignalSpy changes(&calibration,&DisplayCalibration::calibrationChanged);
        delete closing;QCOMPARE(changes.size(),0);QVERIFY(!calibration.window());QCOMPARE(calibration.factor(),1.0);
    }

void ReaderChecks::calibratedActualSizeAndFitPresetsPreservePageAndState() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/zoom.pdf";
        QVERIFY(QFile::copy(QCoreApplication::applicationDirPath()+"/fixtures/qt-nine-pages.pdf",path));
        WorkspaceController workspace;auto *reader=workspace.activeReader();QQmlApplicationEngine engine;
        engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("reader",reader);engine.rootContext()->setContextProperty("workspace",&workspace);
        engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
        reader->openFile(QUrl::fromLocalFile(path));QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),9,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(settleReaderViewport(window));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,6),Q_ARG(QVariant,0)));QTRY_COMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),6);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"actualSize"));const auto factor=readerSurfaceForTest(window)->property("calibrationFactor").toDouble();
        QVERIFY(std::abs(readerSurfaceForTest(window)->property("zoom").toDouble()-factor)<1e-9);QVERIFY(std::abs(readerSurfaceForTest(window)->property("zoomPercent").toDouble()-100)<1e-9);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"zoomBy",Q_ARG(QVariant,1.2)));QVERIFY(std::abs(readerSurfaceForTest(window)->property("zoomPercent").toDouble()-110)<1e-9);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"saveReadingPosition"));QVERIFY(std::abs(workspace.viewState(reader).value("zoomPercent").toDouble()-110)<1e-9);
        // Centre-anchored zoom may legitimately put a preceding page under the
        // viewport's reading probe. Select the fit target explicitly.
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,6),Q_ARG(QVariant,0)));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"fitPage"));QTRY_COMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),6);QCOMPARE(readerSurfaceForTest(window)->property("fitPreset").toString(),QStringLiteral("page"));
        const double fit=readerSurfaceForTest(window)->property("zoom").toDouble();auto *view=visualItem(window->contentItem(),"pageList");QVERIFY(view);
        const auto page=reader->pages().at(6).toMap();QVERIFY(page.value("height").toDouble()*fit<=view->height()-16+.01);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"fitPage"));QCOMPARE(readerSurfaceForTest(window)->property("zoom").toDouble(),fit);QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),6);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"saveReadingPosition"));const auto saved=workspace.viewState(reader);QCOMPARE(saved.value("fitPreset").toString(),QStringLiteral("page"));
        const auto spacing=reader->fitPresentation();QVERIFY(!spacing.isEmpty());
        workspace.newTab();workspace.selectTab(0);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QTRY_VERIFY(!readerSurfaceForTest(window)->property("positionRestoring").toBool());
        QCOMPARE(reader->fitPresentation(),spacing);
        auto *restored=visualItem(window->contentItem(),"pdfPage6");QVERIFY(restored);
        QTRY_VERIFY(std::abs(restored->mapToItem(view,QPointF(0,0)).y()-(view->height()-restored->height())/2)<1);
        QCOMPARE(readerSurfaceForTest(window)->property("fitPreset").toString(),QStringLiteral("page"));QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),6);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"fitWidth"));QCOMPARE(readerSurfaceForTest(window)->property("fitPreset").toString(),QStringLiteral("width"));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setPageLayout",Q_ARG(QVariant,QStringLiteral("Facing"))));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,6),Q_ARG(QVariant,0)));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"fitWidth"));
        const auto placements=reader->pages();const double top=placements.at(6).toMap().value("top").toDouble();double left=1e9,right=-1e9;
        for(const auto &entry:placements){const auto p=entry.toMap();if(std::abs(p.value("top").toDouble()-top)<.01){left=std::min(left,p.value("left").toDouble());right=std::max(right,p.value("left").toDouble()+p.value("width").toDouble());}}
        QVERIFY((right-left)*readerSurfaceForTest(window)->property("zoom").toDouble()<=view->width()-64+.01);
    }

void ReaderChecks::singlePageFitsOnlyAfterARealViewportHeightChange() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());
        const auto path=scratch.path()+"/single-page.pdf";
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;
        window->resize(1100,640);view.workspace.openFile(QUrl::fromLocalFile(path));
        auto *reader=view.workspace.activeReader();
        QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),1,10000);
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QTRY_VERIFY(!readerSurfaceForTest(window)->property("positionRestoring").toBool());
        auto *list=visualItem(window->contentItem(),"pageList");QVERIFY(list);
        QVERIFY(settleReaderViewport(window));
        // Opening a tool overlay must not act like a viewport resize.
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"toggleSecondaryRow",Q_ARG(QVariant,"annotate")));QVERIFY(settleReaderViewport(window));
        const double calibration=readerSurfaceForTest(window)->property("calibrationFactor").toDouble();
        auto choose=[&](double percent){readerSurfaceForTest(window)->setProperty("fitting",false);return QMetaObject::invokeMethod(readerSurfaceForTest(window),"changeZoom",Q_ARG(QVariant,percent/100*calibration),Q_ARG(QVariant,0),Q_ARG(QVariant,0));};
        QVERIFY(choose(25));window->resize(window->width()+40,window->height());QVERIFY(settleReaderViewport(window));
        QCOMPARE(readerSurfaceForTest(window)->property("zoomPercent").toDouble(),25.0);
        const auto initialHeight=list->height();
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"toggleSecondaryRow",Q_ARG(QVariant,"annotate")));
        QVERIFY(settleReaderViewport(window));
        QCOMPARE(list->height(),initialHeight);
        QCOMPARE(readerSurfaceForTest(window)->property("zoomPercent").toDouble(),25.0);
        window->resize(window->width(),window->height()+80);
        QTRY_VERIFY(list->height()>initialHeight);
        QVERIFY(settleReaderViewport(window));
        const auto pageHeight=reader->pages().first().toMap().value("height").toDouble();
        const auto pageWidth=reader->pages().first().toMap().value("width").toDouble();
        const auto fit=[&]{return std::clamp(std::floor(std::min((list->height()-16)/pageHeight,(list->width()-64)/pageWidth)/calibration*100),25.0,400.0);};
        QTRY_VERIFY(std::abs(readerSurfaceForTest(window)->property("zoomPercent").toDouble()-fit())<1e-7);
        QVERIFY(fit()>25);QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),0);
        auto *page=visualItem(window->contentItem(),"pdfPage0");QVERIFY(page);
        QTRY_VERIFY(page->mapToItem(list,QPointF(0,0)).y()>=7.9);
        QTRY_VERIFY(std::abs(page->mapToItem(list,QPointF(0,0)).y()-(list->height()-page->height())/2)<1);
        const auto snapshot=qEnvironmentVariable("LYRA_READER_VIEWPORT_SNAPSHOT");
        if(!snapshot.isEmpty()){QTRY_VERIFY(page->property("texturesReady").toBool());QVERIFY(window->grabWindow().save(snapshot+"-single.png"));}
        QVERIFY(choose(25));QTest::qWait(120);
        QCOMPARE(readerSurfaceForTest(window)->property("zoomPercent").toDouble(),25.0);
        const auto height=list->height();readerSurfaceForTest(window)->setProperty("sidebarVisible",!readerSurfaceForTest(window)->property("sidebarVisible").toBool());QTest::qWait(120);
        QCOMPARE(list->height(),height);QCOMPARE(readerSurfaceForTest(window)->property("zoomPercent").toDouble(),25.0);
        QVERIFY(choose(300));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"toggleSecondaryRow",Q_ARG(QVariant,"annotate")));QVERIFY(settleReaderViewport(window));
        QVERIFY(std::abs(readerSurfaceForTest(window)->property("zoomPercent").toDouble()-300)<1e-7);
    }

void ReaderChecks::fittedPagesUseBalancedContentSpacingAndCanonicalPositions() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());
        const auto path=scratch.path()+"/multi-page.pdf";
        QVERIFY(QFile::copy(QCoreApplication::applicationDirPath()+"/fixtures/qt-nine-pages.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;
        window->resize(1100,640);view.workspace.openFile(QUrl::fromLocalFile(path));
        auto *reader=view.workspace.activeReader();
        QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),9,10000);
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(settleReaderViewport(window));
        auto *list=visualItem(window->contentItem(),"pageList");QVERIFY(list);
        auto *canvas=visualItem(window->contentItem(),"documentCanvas");QVERIFY(canvas);
        for(const auto &layout:{QString("Continuous"),QString("Facing")}) {
            readerSurfaceForTest(window)->setProperty("pageGap",0);
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setPageLayout",Q_ARG(QVariant,layout)));
            QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
            QVERIFY(settleReaderViewport(window));
            const auto originalPages=reader->pages(),originalRows=reader->layoutRows();
            for(const int index:{0,4,8}) {
                QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,index),Q_ARG(QVariant,0)));
                QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"fitPage"));QVERIFY(settleReaderViewport(window));
                auto *page=visualItem(window->contentItem(),"pdfPage"+QString::number(index));QVERIFY(page);
                const double expected=(list->height()-page->height())/2;
                QTRY_VERIFY2(std::abs(page->mapToItem(list,QPointF(0,0)).y()-expected)<1,qPrintable(QString("page %1 top %2 expected %3 origin %4 content %5").arg(index).arg(page->mapToItem(list,QPointF(0,0)).y()).arg(expected).arg(list->property("originY").toDouble()).arg(list->property("contentY").toDouble())));
                QCOMPARE(reader->pages(),originalPages);QCOMPARE(reader->layoutRows(),originalRows);
                QVERIFY(list->property("contentY").toDouble()>=list->property("originY").toDouble()-.1);
                QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"saveReadingPosition"));
                const auto saved=view.workspace.viewState(reader);
                QVERIFY(saved.value("viewportAnchor").toMap().contains("y"));
                QVERIFY2(std::abs(saved.value("viewportAnchor").toMap().value("y").toDouble())<.01,qPrintable(QString("%1 page %2 anchor %3 y %4 inset %5 content %6").arg(layout).arg(index).arg(saved.value("viewportAnchor").toMap().value("page").toInt()).arg(saved.value("viewportAnchor").toMap().value("y").toDouble()).arg(reader->fitPresentation().value("inset").toDouble()).arg(list->property("contentY").toDouble())));
                const int anchorPage=saved.value("viewportAnchor").toMap().value("page").toInt();
                QCOMPARE(reader->pages().at(anchorPage).toMap().value("top"),reader->pages().at(index).toMap().value("top"));
                QVERIFY(!saved.contains("fitPresentation"));
                // Adjacent rows cannot intrude into the fitted row's blank space.
                for(const int adjacent:{index-2,index-1,index+1,index+2}) {
                    if(adjacent<0 || adjacent>=reader->pageCount())continue;
                    auto *other=visualItem(window->contentItem(),"pdfPage"+QString::number(adjacent));
                    if(!other)continue;
                    const auto y=other->mapToItem(list,QPointF(0,0)).y();
                    const auto row=reader->pages().at(adjacent).toMap().value("top");
                    if(row==reader->pages().at(index).toMap().value("top"))continue;
                    QVERIFY(y>=list->height()-.5 || y+other->height()<=.5);
                }
            }
            const double calibrated=readerSurfaceForTest(window)->property("calibrationFactor").toDouble();
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"changeZoom",Q_ARG(QVariant,.25*calibrated),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));
            QVERIFY(reader->fitPresentation().isEmpty());
            const auto height=list->height();
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"toggleSecondaryRow",Q_ARG(QVariant,"annotate")));QVERIFY(settleReaderViewport(window));
            QCOMPARE(list->height(),height);QCOMPARE(readerSurfaceForTest(window)->property("zoomPercent").toDouble(),25.0);
            window->resize(window->width(),window->height()+28);QTRY_VERIFY(list->height()>height);QVERIFY(settleReaderViewport(window));
            QVERIFY(readerSurfaceForTest(window)->property("zoomPercent").toDouble()>25);QVERIFY(!reader->fitPresentation().isEmpty());
            const double fitted=readerSurfaceForTest(window)->property("zoomPercent").toDouble();
            readerSurfaceForTest(window)->setProperty("sidebarVisible",!readerSurfaceForTest(window)->property("sidebarVisible").toBool());QTest::qWait(80);
            QCOMPARE(readerSurfaceForTest(window)->property("zoomPercent").toDouble(),fitted);
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"changeZoom",Q_ARG(QVariant,3*calibrated),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"toggleSecondaryRow",Q_ARG(QVariant,"annotate")));QVERIFY(settleReaderViewport(window));
            QCOMPARE(readerSurfaceForTest(window)->property("zoomPercent").toDouble(),300.0);
        }
    }

void ReaderChecks::toolbarMenusAnchorAndOwnTheirKeyboard_data() {
        QTest::addColumn<QString>("buttonName");QTest::addColumn<QString>("menuName");QTest::addColumn<QString>("theme");QTest::addColumn<int>("width");
        QTest::newRow("view-compact")<<QString("viewMenuButton")<<QString("viewSettingsMenu")<<QString("light")<<640;
        for(const auto &kind:{QString("more"),QString("view"),QString("zoom")})for(const auto &theme:{QString("light"),QString("dark")}) {
            const auto button=kind=="more"?QString("moreCommands"):kind=="view"?QString("viewMenuButton"):QString("zoomMenuButton");
            const auto menu=kind=="more"?QString("moreCommandsMenu"):kind=="view"?QString("viewSettingsMenu"):QString("zoomPresetMenu");
            QTest::newRow(qPrintable(kind+"-"+theme))<<button<<menu<<theme<<(theme=="dark"?700:1100);
        }
    }

void ReaderChecks::toolbarMenusAnchorAndOwnTheirKeyboard() {
        QFETCH(QString,buttonName);QFETCH(QString,menuName);QFETCH(QString,theme);QFETCH(int,width);
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("toolbar-menus.pdf");QVERIFY(QFile::copy(QCoreApplication::applicationDirPath()+"/fixtures/qt-nine-pages.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;window->resize(width,width==640?440:700);readerSurfaceForTest(window)->setProperty("appearance",theme);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_VERIFY(reader->pageCount()==9 && !reader->loading() && !reader->pendingCommands());QVERIFY(settleReaderViewport(window));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"actualSize"));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,2),Q_ARG(QVariant,0)));QVERIFY(settleReaderViewport(window));
        auto *button=visualItem(window->contentItem(),buttonName);auto *menu=window->findChild<QObject *>(menuName);QVERIFY(button && menu);
        window->requestActivate();button->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(button->hasActiveFocus());
        QTest::keyClick(window,Qt::Key_Space);QTRY_VERIFY(menu->property("visible").toBool());QTest::qWait(40);
        QTRY_VERIFY(button->property("selected").toBool());
        auto *buttonAccessibility=QAccessible::queryAccessibleInterface(button);QVERIFY(buttonAccessibility);
        QVERIFY(buttonAccessibility->state().selected);QCOMPARE(buttonAccessibility->text(QAccessible::Description),QString("Expanded"));
        auto *body=menu->property("contentItem").value<QQuickItem *>();QVERIFY(body);
        if(buttonName=="moreCommands") {
            QQmlExpression itemAt(QQmlEngine::contextForObject(menu),menu,QStringLiteral("itemAt(0)"));
            auto *fill=itemAt.evaluate().value<QQuickItem *>();QVERIFY(!itemAt.hasError());QVERIFY(fill);
            auto *accessible=QAccessible::queryAccessibleInterface(fill);QVERIFY(accessible);
            QCOMPARE(accessible->text(QAccessible::Name),QStringLiteral("Fill & Sign"));
            QCOMPARE(fill->property("text").toString(),QStringLiteral("Fill && Sign"));
        }
        const auto actual=body->mapToGlobal(QPointF(-menu->property("leftPadding").toDouble(),-menu->property("topPadding").toDouble()));
        // Mac toolbar commands align to the trailing edge, with a 5px gap.
        // An in-window Qt popup also stays inside its owner's visible area.
        auto anchor=button->mapToItem(window->contentItem(),QPointF(button->width()-menu->property("width").toDouble(),button->height()+5));
        anchor.setX(qBound(5.,anchor.x(),window->width()-menu->property("width").toDouble()-5));
        const auto expected=window->contentItem()->mapToGlobal(anchor);
        QVERIFY(anchor.y()+menu->property("height").toDouble()<=window->height());
        qInfo()<<"Toolbar popup anchor"<<buttonName<<actual<<expected<<"window"<<window->size();
        QVERIFY2(QLineF(actual,expected).length()<2,"The menu must open below its own toolbar button");
        QTRY_VERIFY(menu->property("activeFocus").toBool());
        if (qEnvironmentVariableIsSet("LYRA_READER_QT_UI_CAPTURE")) {
            const auto path = qEnvironmentVariable("LYRA_READER_QT_UI_CAPTURE") + "/" + QTest::currentDataTag() + ".png";
            QVERIFY(window->grabWindow().save(path));
        }
        const auto page=readerSurfaceForTest(window)->property("currentPage");QTest::keyClick(window,Qt::Key_End,Qt::ControlModifier);QTest::qWait(40);QCOMPARE(readerSurfaceForTest(window)->property("currentPage"),page);
        QTest::keyClick(window,Qt::Key_Escape);QTRY_VERIFY(!menu->property("visible").toBool());QTRY_VERIFY(button->hasActiveFocus());
        QVERIFY(!button->property("selected").toBool());
        QVERIFY(!buttonAccessibility->state().selected);QCOMPARE(buttonAccessibility->text(QAccessible::Description),QString("Collapsed"));
        QTest::keyClick(window,Qt::Key_End,Qt::ControlModifier);QTRY_COMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),8);
        if(buttonName=="zoomMenuButton") {
            QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,button->mapToScene(button->boundingRect().center()).toPoint());
            QTRY_VERIFY(menu->property("visible").toBool());
            QCOMPARE(menu->property("count").toInt(),10);
            int index=4;
            QQuickItem *target=nullptr;
            for (int percent : {50,75,100,125,150,200}) {
                QQmlExpression itemAt(QQmlEngine::contextForObject(menu),menu,QStringLiteral("itemAt(%1)").arg(index++));
                auto *item=itemAt.evaluate().value<QQuickItem *>();
                QVERIFY(!itemAt.hasError() && item);
                QCOMPARE(item->property("text").toString(),QString::number(percent)+"%");
                if (percent==125) target=item;
            }
            QVERIFY(target);
            QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,target->mapToScene(target->boundingRect().center()).toPoint());
            QTRY_VERIFY(!menu->property("visible").toBool());
            QTRY_COMPARE(readerSurfaceForTest(window)->property("zoomPercent").toDouble(),125.0);
        }
        if(buttonName=="moreCommands") {
            // An opener may not have had focus before popup (e.g. a pointer click).
            // Escape must still return to that button, not the previous PDF item.
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"focusReadingView"));
            QTRY_VERIFY(!button->hasActiveFocus());
            QVERIFY(QMetaObject::invokeMethod(button,"clicked"));
            QTRY_VERIFY(menu->property("activeFocus").toBool());
            QTest::keyClick(window,Qt::Key_Escape);
            QTRY_VERIFY(!menu->property("visible").toBool());
            QTRY_VERIFY(button->hasActiveFocus());
            button->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(window,Qt::Key_Space);QTRY_VERIFY(menu->property("visible").toBool());
            bool selectedSettings=false;
            for(int step=0;step<menu->property("count").toInt()+2;++step) {
                const auto *item=body->property("currentItem").value<QQuickItem *>();
                qInfo()<<"Toolbar keyboard selection"<<menu->property("currentIndex")<<(item?item->property("text"):QVariant());
                if(item && item->property("text").toString()==QString::fromUtf8("Settings…")){selectedSettings=true;break;}
                QTest::keyClick(window,Qt::Key_Down);QTest::qWait(5);
            }
            QVERIFY2(selectedSettings,"Arrow navigation must reach the actual Settings command");QTest::keyClick(window,Qt::Key_Return);
            QQuickWindow *settings=nullptr;QTRY_VERIFY((settings=window->findChild<QQuickWindow *>("settingsWindow")) && settings->isVisible());
            QTRY_COMPARE(QGuiApplication::focusWindow(),settings);QTest::keyClick(settings,Qt::Key_Escape);QTRY_VERIFY(!settings->isVisible());QTRY_COMPARE(QGuiApplication::focusWindow(),window);
        }
        QVERIFY(!reader->hasUnsavedChanges());
    }

void ReaderChecks::closingSearchRejectsLateResultsAndReturnsToReadingKeys() {
        QTemporaryDir scratch;
        QVERIFY(scratch.isValid());
        const auto path=scratch.filePath("search-close.pdf");
        QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",path));
        NativeCorpus::Viewer view;
        QVERIFY(view.window);
        auto *window=view.window;
        window->resize(1100,700);
        view.workspace.openFile(QUrl::fromLocalFile(path));
        window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);
        auto *reader=view.workspace.activeReader();
        QTRY_VERIFY(reader->pageCount()==3 && !reader->pendingCommands());
        QVERIFY(settleReaderViewport(window));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,2),Q_ARG(QVariant,0)));
        QTRY_COMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),2);

        QTest::keyClick(window,Qt::Key_F,Qt::ControlModifier);
        QTRY_VERIFY(readerSurfaceForTest(window)->property("searchVisible").toBool());
        auto *query=visualItem(window->contentItem(),"searchField");
        QVERIFY(query);
        QTRY_VERIFY(query->hasActiveFocus());
        const auto closeSearch=[&] {
            auto *button=visualItem(window->contentItem(),"closeSearchButton");
            return button && QMetaObject::invokeMethod(button,"clicked");
        };

        // The GUI cannot deliver the worker result between these two calls.
        readerSurfaceForTest(window)->setProperty("searchQuery","Page 1 of 3");
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"runSearch"));
        QVERIFY(reader->pendingCommands()>0);
        QVERIFY(closeSearch());
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(!readerSurfaceForTest(window)->property("searchVisible").toBool());
        QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),2);
        QCOMPARE(readerSurfaceForTest(window)->property("searchQuery").toString(),QString{});
        QVERIFY(readerSurfaceForTest(window)->property("searchResults").toList().isEmpty());
        QVERIFY(!query->hasActiveFocus());
        QTest::keyClick(window,Qt::Key_Home,Qt::ControlModifier);
        QTRY_COMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),0);

        QTest::keyClick(window,Qt::Key_F,Qt::ControlModifier);
        QTRY_VERIFY(readerSurfaceForTest(window)->property("searchVisible").toBool());
        readerSurfaceForTest(window)->setProperty("searchQuery","Page 2 of 3");
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"runSearch"));
        QTRY_COMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),1);
        QTRY_COMPARE(readerSurfaceForTest(window)->property("searchResults").toList().size(),1);
    }

void ReaderChecks::ordinaryDocumentEdgesUseSharedSpacingAndCanonicalAnchors_data() {
        QTest::addColumn<QString>("layout");QTest::addColumn<double>("percent");
        for(const auto &layout:{QString("Continuous"),QString("Facing")})
            for(double percent:{25.0,100.0,250.0})QTest::newRow(qPrintable(layout+QString::number(percent)))<<layout<<percent;
    }

void ReaderChecks::ordinaryDocumentEdgesUseSharedSpacingAndCanonicalAnchors() {
        QFETCH(QString,layout);QFETCH(double,percent);
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("edge-spacing.pdf");
        QVERIFY(QFile::copy(QCoreApplication::applicationDirPath()+"/fixtures/qt-nine-pages.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;
        view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),9,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(settleReaderViewport(window));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setPageLayout",Q_ARG(QVariant,layout)));
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(settleReaderViewport(window));
        readerSurfaceForTest(window)->setProperty("fitting",false);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"changeZoom",Q_ARG(QVariant,percent/100*readerSurfaceForTest(window)->property("calibrationFactor").toDouble()),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,0),Q_ARG(QVariant,0)));
        QVERIFY(settleReaderViewport(window));
        auto *list=visualItem(window->contentItem(),"pageList"),*canvas=visualItem(window->contentItem(),"documentCanvas");QVERIFY(list && canvas);
        auto *first=visualItem(window->contentItem(),"pdfPage0");QVERIFY(first);
        QTRY_VERIFY2(std::abs(first->mapToItem(list,QPointF()).y()-8)<.2,"Ordinary zoom must retain the shared eight-point screen inset");
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"saveReadingPosition"));
        const auto start=view.workspace.viewState(reader).value("viewportAnchor").toMap();
        QCOMPARE(start.value("page").toInt(),0);QVERIFY(std::abs(start.value("y").toDouble())<.01);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,2),Q_ARG(QVariant,120.0)));
        QVERIFY(settleReaderViewport(window));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"saveReadingPosition"));
        const auto saved=view.workspace.viewState(reader).value("viewportAnchor").toMap();
        const double expected=reader->pages().at(2).toMap().value("top").toDouble()+120;
        const auto savedPage=saved.value("page").toInt();
        const double canonical=reader->pages().at(savedPage).toMap().value("top").toDouble()+saved.value("y").toDouble();
        qInfo()<<"Ordinary edge anchor"<<percent<<layout<<saved<<"canonical"<<canonical<<"expected"<<expected<<"scroll"<<list->property("contentY")<<"origin"<<list->property("originY")<<"zoom"<<readerSurfaceForTest(window)->property("zoom");
        // ListView pixel-aligns scroll at small zoom. Keep the existing one-device-pixel
        // anchor contract instead of requiring a fraction of a screen pixel in PDF space.
        QVERIFY(std::abs(canonical-expected)*readerSurfaceForTest(window)->property("zoom").toDouble()*window->effectiveDevicePixelRatio()<1);
        view.workspace.newTab();view.workspace.selectTab(0);QVERIFY(settleReaderViewport(window));
        QVariant anchor;QVERIFY(QMetaObject::invokeMethod(canvas,"viewportAnchor",Q_RETURN_ARG(QVariant,anchor),Q_ARG(QVariant,0)));
        const auto restored=anchor.value<QJSValue>().toVariant().toMap();QCOMPARE(restored.value("page"),saved.value("page"));
        const auto stableAnchor=[&](const QVariantMap &value){return std::abs(value.value("y").toDouble()-saved.value("y").toDouble())*readerSurfaceForTest(window)->property("zoom").toDouble()*window->effectiveDevicePixelRatio()<1;};
        qInfo()<<"Restored canonical edge anchor"<<saved<<restored;
        QVERIFY(stableAnchor(restored));
        for(int repeat=0;repeat<10;++repeat) {
            view.workspace.selectTab(1);view.workspace.selectTab(0);QVERIFY(settleReaderViewport(window));
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"saveReadingPosition"));
            const auto current=view.workspace.viewState(reader).value("viewportAnchor").toMap();
            QCOMPARE(current.value("page"),saved.value("page"));QVERIFY2(stableAnchor(current),"Repeated tab restoration must not accumulate reading drift");
        }
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,8),Q_ARG(QVariant,0)));QVERIFY(settleReaderViewport(window));
        list->setProperty("contentY",list->property("originY").toDouble()+std::max(0.0,list->property("contentHeight").toDouble()-list->height()));
        QTest::qWait(30);auto *last=visualItem(window->contentItem(),"pdfPage8");QVERIFY(last);
        const double trailing=list->height()-last->mapToItem(list,QPointF(0,last->height())).y();
        QVERIFY2(trailing>=7.8,qPrintable(QString("Trailing inset: %1").arg(trailing)));
        const auto directory=qEnvironmentVariable("LYRA_READER_CHECK_SNAPSHOTS");
        if(!directory.isEmpty() && layout=="Continuous" && percent==100)QVERIFY(window->grabWindow().save(directory+"/ordinary-edge-spacing.png"));
    }

void ReaderChecks::focusZoomIsTemporaryAndSeparateFromDocumentPositions() {
    ReadingPreferenceGuard preferences;
    QTemporaryDir scratch;
    const auto path=scratch.filePath("focus-zoom.pdf");
    QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",path));
    NativeCorpus::Viewer view;
    auto *window=view.window;
    QVERIFY(window);
    view.workspace.setPreference("focusZoomPercent",127.5);
    view.workspace.setPreference("splitFocusZoomPercent",83);
    view.workspace.openFile(QUrl::fromLocalFile(path));
    auto *reader=view.workspace.activeReader();
    QTRY_COMPARE(reader->pageCount(),3);
    QTRY_COMPARE(reader->pendingCommands(),0);
    QVERIFY(settleReaderViewport(window));
    auto *pane=readerSurfaceForTest(window);
    QVERIFY(QMetaObject::invokeMethod(pane,"fitPage"));
    QVERIFY(settleReaderViewport(window));
    const auto normal=pane->property("zoomPercent").toDouble();
    const auto spacing=reader->fitPresentation();
    QVERIFY(!spacing.isEmpty());
    auto focus=[&](bool enabled) {
        return QMetaObject::invokeMethod(pane,"setFocusReadingMode",Q_ARG(QVariant,enabled)) && settleReaderViewport(window);
    };
    QVERIFY(focus(true));
    QCOMPARE(pane->property("zoomPercent").toDouble(),127.5);
    QVERIFY(QMetaObject::invokeMethod(pane,"changeZoom",Q_ARG(QVariant,pane->property("calibrationFactor").toDouble()*1.4375),
                                     Q_ARG(QVariant,100),Q_ARG(QVariant,100)));
    QVERIFY(QMetaObject::invokeMethod(pane,"navigate",Q_ARG(QVariant,1),Q_ARG(QVariant,0)));
    QVERIFY(settleReaderViewport(window));
    QVERIFY(QMetaObject::invokeMethod(pane,"saveReadingPosition"));
    QCOMPARE(view.workspace.viewState(reader).value("zoomPercent").toDouble(),normal);
    QCOMPARE(view.workspace.viewState(reader).value("page").toInt(),1);
    QVERIFY(focus(false));
    QCOMPARE(pane->property("zoomPercent").toDouble(),normal);
    QCOMPARE(pane->property("currentPage").toInt(),1);
    QCOMPARE(reader->fitPresentation(),spacing);
    QCOMPARE(view.workspace.preference("focusZoomPercent").toDouble(),143.75);
    QCOMPARE(view.workspace.preference("splitFocusZoomPercent").toDouble(),83.0);
    QVERIFY(focus(true));
    QCOMPARE(pane->property("zoomPercent").toDouble(),143.75);
    QVERIFY(focus(false));
    view.workspace.setPreference("focusZoomPercent",9999);
    QVERIFY(focus(true));
    const auto percent=pane->property("zoomPercent").toDouble();
    QVERIFY(percent>=25 && percent<=200);
    QVERIFY(focus(false));
    QCOMPARE(view.workspace.preference("focusZoomPercent").toInt(),9999);
}

void ReaderChecks::focusModePreservesChromeEditorsAndFittedReading_data() {
    QTest::addColumn<bool>("fitted");QTest::addColumn<QString>("appearance");QTest::addColumn<int>("width");QTest::addColumn<bool>("reducedMotion");
    QTest::newRow("percentage-light")<<false<<QString("light")<<1300<<true;
    QTest::newRow("percentage-dark-narrow")<<false<<QString("dark")<<700<<true;
    QTest::newRow("fitted-page")<<true<<QString("light")<<1300<<true;
    QTest::newRow("percentage-motion")<<false<<QString("light")<<1300<<false;
}

void ReaderChecks::focusModePreservesChromeEditorsAndFittedReading() {
    QFETCH(bool,fitted);QFETCH(QString,appearance);QFETCH(int,width);QFETCH(bool,reducedMotion);
    ReadingPreferenceGuard preferences;
    QSettings frameSettings;const QString frameKey="reader/preferences/showFocusModeBorder";
    const auto priorFrame=frameSettings.value(frameKey);
    const auto restoreFrame=qScopeGuard([&]{QSettings saved;if(priorFrame.isValid())saved.setValue(frameKey,priorFrame);else saved.remove(frameKey);});
    frameSettings.setValue(frameKey,true);
    QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign|Required property|Cannot assign).*"));
    QTemporaryDir scratch;QVERIFY(scratch.isValid());
    const auto path=scratch.filePath("focus.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",path));
    NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);window->resize(width,700);
    readerSurfaceForTest(window)->setProperty("appearance",appearance);readerSurfaceForTest(window)->setProperty("reduceMotion",reducedMotion);
    auto *action=window->findChild<QObject *>("focusModeAction");QVERIFY(action);QVERIFY(!action->property("enabled").toBool());
    QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"toggleFocusReadingMode"));QVERIFY(!readerSurfaceForTest(window)->property("focusReadingMode").toBool());
    view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
    QTRY_VERIFY(reader->pageCount()==3 && !reader->pendingCommands());QVERIFY(settleReaderViewport(window));
    const auto secondPath=scratch.filePath("second-focus.pdf");QVERIFY(QFile::copy(path,secondPath));
    view.workspace.openFile(QUrl::fromLocalFile(secondPath));
    QTRY_VERIFY(view.workspace.activeReader()->pageCount()==3 && !view.workspace.activeReader()->pendingCommands());
    view.workspace.selectTab(0);QCOMPARE(view.workspace.activeReader(),reader);QVERIFY(settleReaderViewport(window));
    readerSurfaceForTest(window)->setProperty("sidebarVisible",true);readerSurfaceForTest(window)->setProperty("sidebarTab","outline");
    readerSurfaceForTest(window)->setProperty("aiPanelVisible",true);readerSurfaceForTest(window)->setProperty("searchQuery","Unsent local query");
    readerSurfaceForTest(window)->setProperty("secondaryRow","lyra");QVERIFY(settleReaderViewport(window));
    if(fitted)QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"fitPage"));
    else QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"changeZoom",Q_ARG(QVariant,1.15),Q_ARG(QVariant,180),Q_ARG(QVariant,160)));
    QVERIFY(settleReaderViewport(window));
    QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,1),Q_ARG(QVariant,120)));QVERIFY(settleReaderViewport(window));
    auto *canvas=visualItem(window->contentItem(),"documentCanvas");QVERIFY(canvas);
    const auto anchor=[&]{QVariant v;QMetaObject::invokeMethod(canvas,"viewportAnchor",Q_RETURN_ARG(QVariant,v),Q_ARG(QVariant,0));return v.toMap();};
    const auto before=anchor();const auto zoom=readerSurfaceForTest(window)->property("zoom");const auto fit=reader->fitPresentation();const auto frame=window->geometry();
    auto *sidebar=visualItem(window->contentItem(),"readerSidebar");auto *dock=visualItem(window->contentItem(),"aiDock");QVERIFY(sidebar && dock);
    auto *title=visualItem(window->contentItem(),"focusModeOverlay"),*exit=visualItem(window->contentItem(),"focusModeExit");QVERIFY(title && exit);
    auto *tab=visualItem(window->contentItem(),"readerTabRow"),*tools=visualItem(window->contentItem(),"primaryTools");QVERIFY(tab && tools);
    auto *secondary=visualItem(window->contentItem(),"secondaryTools");QVERIFY(secondary);
    auto enter=[&]{return QMetaObject::invokeMethod(readerSurfaceForTest(window),"setFocusReadingMode",Q_ARG(QVariant,true));};
    QVERIFY(enter());QTRY_VERIFY(title->isVisible() && !tab->isVisible() && !tools->isVisible() && !secondary->isVisible());
    // Only the top 24-pixel edge delegates native window dragging through the pane.
    QVERIFY(settleReaderViewport(window));QTest::qWait(30);
    const auto focusedZoom=readerSurfaceForTest(window)->property("zoom");
    const auto focusedFrame=canvas->mapRectToItem(qobject_cast<QQuickItem *>(readerSurfaceForTest(window)),canvas->boundingRect());
    QCOMPARE(focusedFrame.left(),6.0);QCOMPARE(focusedFrame.top(),6.0);
    QCOMPARE(focusedFrame.width(),qobject_cast<QQuickItem *>(readerSurfaceForTest(window))->width()-12);
    QCOMPARE(focusedFrame.height(),qobject_cast<QQuickItem *>(readerSurfaceForTest(window))->height()-12);
    WorkspaceController preferencePeer;
    QSignalSpy preferenceUpdates(&preferencePeer,&WorkspaceController::focusModeBorderChanged);
    QVERIFY(view.workspace.applyFocusModeBorder(false));QTRY_VERIFY(!preferencePeer.focusModeBorder());
    QCOMPARE(preferenceUpdates.count(),1);QVERIFY(settleReaderViewport(window));
    const auto borderless=canvas->mapRectToItem(qobject_cast<QQuickItem *>(readerSurfaceForTest(window)),canvas->boundingRect());
    QCOMPARE(borderless.topLeft(),QPointF());
    QCOMPARE(borderless.size(),qobject_cast<QQuickItem *>(readerSurfaceForTest(window))->size());
    QCOMPARE(readerSurfaceForTest(window)->property("zoom"),focusedZoom);QCOMPARE(reader->fitPresentation(),fit);
    QCOMPARE(anchor().value("page"),before.value("page"));QVERIFY(std::abs(anchor().value("y").toDouble()-before.value("y").toDouble())<.5);
    QVERIFY(view.workspace.applyFocusModeBorder(true));QVERIFY(settleReaderViewport(window));
    auto *moveArea=visualItem(window->contentItem(),"focusWindowMoveArea");QVERIFY(moveArea && moveArea->isVisible());
    const auto dragPoint=moveArea->mapToScene(moveArea->boundingRect().center()).toPoint();
    QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,dragPoint);
    QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,dragPoint);
    QVERIFY(settleReaderViewport(window));QCOMPARE(window->geometry(),frame);QCOMPARE(readerSurfaceForTest(window)->property("zoom"),focusedZoom);QCOMPARE(reader->fitPresentation(),fit);
    QCOMPARE(anchor().value("page"),before.value("page"));QVERIFY(std::abs(anchor().value("y").toDouble()-before.value("y").toDouble())<.5);
    QVERIFY(readerSurfaceForTest(window)->property("sidebarVisible").toBool());QVERIFY(readerSurfaceForTest(window)->property("aiPanelVisible").toBool());
    QCOMPARE(readerSurfaceForTest(window)->property("sidebarTab").toString(),QString("outline"));QCOMPARE(readerSurfaceForTest(window)->property("secondaryRow").toString(),QString("lyra"));
    QCOMPARE(readerSurfaceForTest(window)->property("searchQuery").toString(),QString("Unsent local query"));
    for(const auto &name:{"leftSidebarDrawer","searchSidebarDrawer","editSidebarDrawer","fillSidebarDrawer","aiSidebarDrawer"}) {
        auto *drawer=visualItem(window->contentItem(),name);QVERIFY(drawer);QVERIFY(!drawer->property("expanded").toBool());
    }
    if(!fitted && appearance=="light" && reducedMotion) {
        auto *hint=visualItem(window->contentItem(),"focusModeExitHint");QVERIFY(hint);
        QTRY_VERIFY_WITH_TIMEOUT(hint->opacity()<.01,4500);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setFocusReadingMode",Q_ARG(QVariant,false)));
        QVERIFY(enter());QVERIFY(settleReaderViewport(window));QTRY_COMPARE(hint->opacity(),1.0);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"focusReadingView"));
        QTest::keyClick(window,Qt::Key_Tab);QTRY_COMPARE(window->activeFocusItem(),exit);QTRY_COMPARE(exit->opacity(),1.0);
        QCOMPARE(exit->property("text").toString(),QString("Turn off Focus Mode"));
        QTest::keyClick(window,Qt::Key_Space);QTRY_VERIFY(!readerSurfaceForTest(window)->property("focusReadingMode").toBool());
        QVERIFY(enter());QVERIFY(settleReaderViewport(window));
    }
    // A live editor retains its text and owns Escape, including edits made in this mode.
    QQmlComponent component(&view.engine);component.setData("import QtQuick; import QtQuick.Controls; TextArea { width:200; height:60; text: \"Local draft\" }",QUrl());
    QScopedPointer<QObject> editing(component.create());QVERIFY2(editing,qPrintable(component.errorString()));
    auto *editor=qobject_cast<QQuickItem *>(editing.data());QVERIFY(editor);editor->setParentItem(window->contentItem());editor->setPosition(QPointF(80,80));editor->forceActiveFocus();
    QTRY_VERIFY(editor->hasActiveFocus());QTest::keyClick(window,Qt::Key_Escape);QVERIFY(readerSurfaceForTest(window)->property("focusReadingMode").toBool());
    QCOMPARE(editor->property("text").toString(),QString("Local draft"));
    QQmlComponent popup(&view.engine);popup.setData("import QtQuick; import QtQuick.Controls; Dialog { modal:true; standardButtons:Dialog.Cancel }",QUrl());
    QScopedPointer<QObject> dialog(popup.create());QVERIFY2(dialog,qPrintable(popup.errorString()));
    dialog->setProperty("parent",QVariant::fromValue(window->contentItem()));QVERIFY(QMetaObject::invokeMethod(dialog.data(),"open"));
    QSignalSpy dialogClosed(dialog.data(),SIGNAL(closed()));QVERIFY(dialogClosed.isValid());
    QTRY_VERIFY(dialog->property("visible").toBool());QTest::keyClick(window,Qt::Key_Escape);
    QTRY_VERIFY(!dialog->property("visible").toBool());QTRY_COMPARE(dialogClosed.count(),1);QVERIFY(readerSurfaceForTest(window)->property("focusReadingMode").toBool());
    // This temporary Dialog has no application focus-restoration owner. Qt 6.8
    // can leave focus on its closed content; establish the live-editor precondition
    // independently before testing that the real exit button preserves it.
    editor->forceActiveFocus();QTRY_VERIFY(editor->hasActiveFocus());
    const auto exitPoint=exit->mapToScene(QPointF(exit->width()/2,exit->height()/2)).toPoint();
    QTest::mouseMove(window,exitPoint);QTRY_COMPARE(exit->opacity(),1.0);
    QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,exitPoint);
    QTRY_VERIFY(!readerSurfaceForTest(window)->property("focusReadingMode").toBool());QVERIFY(editor->hasActiveFocus());
    QVERIFY(settleReaderViewport(window));QVERIFY(tab->isVisible() && tools->isVisible() && secondary->isVisible());
    QCOMPARE(visualItem(window->contentItem(),"readerSidebar"),sidebar);QCOMPARE(visualItem(window->contentItem(),"aiDock"),dock);
    QCOMPARE(readerSurfaceForTest(window)->property("zoom"),zoom);QCOMPARE(reader->fitPresentation(),fit);QCOMPARE(editor->property("text").toString(),QString("Local draft"));
    const auto restoredAnchor=anchor();
    QCOMPARE(restoredAnchor.value("page"),before.value("page"));
    QVERIFY2(std::abs(restoredAnchor.value("y").toDouble()-before.value("y").toDouble())<.5,
             qPrintable(QString("restored %1 from %2").arg(restoredAnchor.value("y").toDouble()).arg(before.value("y").toDouble())));
    editing.reset();QVERIFY(enter());QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"focusReadingView"));
    QTest::keyClick(window,Qt::Key_Escape);QTRY_VERIFY(!readerSurfaceForTest(window)->property("focusReadingMode").toBool());
    // Qt can retain a header field as activeFocusItem after its chrome is hidden.
    // That invisible editor must not swallow the mode's Escape or page keys.
    auto *search=visualItem(window->contentItem(),"searchField");QVERIFY(search);
    if(search->isVisible()) {
        search->forceActiveFocus();QTRY_VERIFY(search->hasActiveFocus());
        QVERIFY(enter());QTRY_VERIFY(!search->isVisible());
        QTRY_VERIFY(!search->hasActiveFocus());
        QVERIFY(!readerSurfaceForTest(window)->property("readingTextInputActive").toBool());
        QTest::keyClick(window,Qt::Key_Escape);QTRY_VERIFY(!readerSurfaceForTest(window)->property("focusReadingMode").toBool());
    }
    // A retained hidden Interleaf scope has its own Escape handler. It must yield
    // focus on entry instead of swallowing the mode's key before Shortcut dispatch.
    auto *hiddenCard=visualItem(window->contentItem(),"aiRegionCard");QVERIFY(hiddenCard);QVERIFY(!hiddenCard->isVisible());
    hiddenCard->forceActiveFocus();QTRY_VERIFY(hiddenCard->hasActiveFocus());
    QVERIFY(enter());QTRY_VERIFY(!hiddenCard->hasActiveFocus());
    QTest::keyClick(window,Qt::Key_Escape);QTRY_VERIFY(!readerSurfaceForTest(window)->property("focusReadingMode").toBool());
    // A real resize still feeds the existing fit policy after the mode transition.
    if(fitted) {
        const auto old=readerSurfaceForTest(window)->property("zoomPercent").toDouble();const auto oldHeight=window->height();
        window->resize(window->width(),oldHeight+200);QVERIFY(settleReaderViewport(window));
        if(window->height()>oldHeight)QTRY_VERIFY(readerSurfaceForTest(window)->property("zoomPercent").toDouble()>old);
        else qInfo()<<"Compositor retained the tiled height; native resize fitting is not measured by this case.";
    }
    QVERIFY(enter());view.workspace.newTab();QTRY_VERIFY(!readerSurfaceForTest(window)->property("focusReadingMode").toBool());
    view.workspace.selectTab(0);QTRY_COMPARE(reader,view.workspace.activeReader());QVERIFY(settleReaderViewport(window));
    QVERIFY(enter());view.workspace.selectTab(1);QTRY_VERIFY(view.workspace.activeReader()!=reader);QVERIFY(settleReaderViewport(window));QVERIFY(readerSurfaceForTest(window)->property("focusReadingMode").toBool());
    view.workspace.selectTab(0);QTRY_COMPARE(view.workspace.activeReader(),reader);QVERIFY(readerSurfaceForTest(window)->property("focusReadingMode").toBool());
    QVERIFY(settleReaderViewport(window));
    auto *cancelKey=window->findChild<QObject *>("readingCancelShortcut");QVERIFY(cancelKey);
    if(readerSurfaceForTest(window)->property("documentKeysEnabled").toBool())QTest::keyClick(window,Qt::Key_Escape);
    else {
        QVERIFY(!cancelKey->property("enabled").toBool());
        qInfo()<<"Native shortcut focus unavailable after tab activation; exercise the cancellation command. Native keyboard acceptance is separate.";
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"cancelReadingInteraction"));
    }
    QTRY_VERIFY(!readerSurfaceForTest(window)->property("focusReadingMode").toBool());
    // Commands that reveal chrome leave the mode instead of focusing hidden controls.
    QVERIFY(enter());QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"focusSearch"));QTRY_VERIFY(!readerSurfaceForTest(window)->property("focusReadingMode").toBool());QVERIFY(readerSurfaceForTest(window)->property("searchVisible").toBool());
    const bool sidebarWasVisible=readerSurfaceForTest(window)->property("sidebarVisible").toBool();
    QVERIFY(enter());QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"toggleSidebar"));QVERIFY(!readerSurfaceForTest(window)->property("focusReadingMode").toBool());QCOMPARE(readerSurfaceForTest(window)->property("sidebarVisible").toBool(),!sidebarWasVisible);
    QVERIFY(enter());QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showAiPanel",Q_ARG(QVariant,true)));QVERIFY(!readerSurfaceForTest(window)->property("focusReadingMode").toBool());QVERIFY(readerSurfaceForTest(window)->property("aiPanelVisible").toBool());
    QVERIFY(enter());QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"focusPageNumber"));QTRY_VERIFY(!readerSurfaceForTest(window)->property("focusReadingMode").toBool());
    auto *number=visualItem(window->contentItem(),"pageNumber");QVERIFY(number);QTRY_VERIFY(number->hasActiveFocus());
}

void ReaderChecks::nativePageCacheBudgetValidatesPersistsAndProtectsConcurrentDrafts() {
    QSettings settings;const QString key="reader/preferences/pageCacheBudgetMiB";
    const bool existed=settings.contains(key);const auto original=settings.value(key);const int previousBudget=RasterCache::budgetMiB();
    const auto cleanup=qScopeGuard([&]{if(existed)settings.setValue(key,original);else settings.remove(key);settings.sync();RasterCache::setBudgetMiB(previousBudget);});
    settings.remove(key);settings.sync();WorkspaceController first,peer;
    QCOMPARE(first.pageCacheBudgetMiB().toInt(),96);QVERIFY(first.pageCacheBudgetSupported());QCOMPARE(RasterCache::budgetMiB(),96);
    QVERIFY(!first.applyPageCacheBudget(17,96).isEmpty());QVERIFY(!settings.contains(key));
    QVERIFY(first.applyPageCacheBudget(32,96).isEmpty());QCOMPARE(RasterCache::budgetMiB(),32);QCOMPARE(peer.pageCacheBudgetMiB().toInt(),32);
    QVERIFY(!peer.applyPageCacheBudget(64,96).isEmpty());QCOMPARE(RasterCache::budgetMiB(),32);QCOMPARE(first.pageCacheBudgetMiB().toInt(),32);
    const auto prefix=QUuid::createUuid().toString()+"/cache-budget/";const auto removeImages=qScopeGuard([&]{RasterCache::clearPrefix(prefix);});
    QImage image(1280,1024,QImage::Format_ARGB32);image.fill(Qt::white);
    for(int i=0;i<4;++i)RasterCache::put(prefix+QString::number(i),image);
    for(int i=0;i<4;++i)QVERIFY(RasterCache::contains(prefix+QString::number(i)));
    const auto visibleCopy=RasterCache::get(prefix+"0");
    QVERIFY(first.applyPageCacheBudget(16,32).isEmpty());QVERIFY(RasterCache::costKiB()<=16*1024);
    QVERIFY(!RasterCache::contains(prefix+"1"));QVERIFY(RasterCache::contains(prefix+"0"));QCOMPARE(visibleCopy.size(),QSize(1280,1024));QCOMPARE(visibleCopy.pixelColor(0,0),QColor(Qt::white));
    for(const auto &foreign:QVariantList{17,QString("future-cache-policy"),QVariantMap{{"future",QVariantList{1,2,3}}}}) {
        settings.setValue(key,foreign);settings.sync();QTest::ignoreMessage(QtWarningMsg,"lyra-reader-preferences: unknown page-cache budget retained; using the default");WorkspaceController unknown;
        QVERIFY(!unknown.pageCacheBudgetSupported());QCOMPARE(unknown.pageCacheBudgetMiB(),foreign);QCOMPARE(RasterCache::budgetMiB(),96);QCOMPARE(settings.value(key),foreign);
        QVERIFY(unknown.applyPageCacheBudget(64,foreign).isEmpty());QCOMPARE(RasterCache::budgetMiB(),64);
    }
    const auto folder=QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);QVERIFY(QDir().mkpath(folder));
    QLockFile busy(QDir(folder).filePath("page-cache-preference.lock"));busy.setStaleLockTime(0);QVERIFY(busy.tryLock(0));
    QVERIFY(!first.applyPageCacheBudget(32,64).isEmpty());QCOMPARE(RasterCache::budgetMiB(),64);busy.unlock();
    QSignalSpy changed(&peer,&WorkspaceController::pageCacheBudgetChanged);
    const auto replace=connect(&peer,&WorkspaceController::pageCacheBudgetChanged,&peer,[&]{if(peer.pageCacheBudgetMiB().toInt()==32)QVERIFY(peer.applyPageCacheBudget(64,32).isEmpty());});
    QVERIFY(first.applyPageCacheBudget(32,64).isEmpty());QCOMPARE(first.pageCacheBudgetMiB().toInt(),64);QCOMPARE(peer.pageCacheBudgetMiB().toInt(),64);QCOMPARE(RasterCache::budgetMiB(),64);QVERIFY(!changed.isEmpty());disconnect(replace);
    settings.setValue(key,QString("128"));settings.sync();WorkspaceController reopened;QVERIFY(reopened.pageCacheBudgetSupported());QCOMPARE(reopened.pageCacheBudgetMiB().toInt(),128);QCOMPARE(RasterCache::budgetMiB(),128);
}

void ReaderChecks::settingsPagesKeepDraftsAndUseNativeCacheAndRegionControls_data() {
    QTest::addColumn<bool>("dark");QTest::newRow("light")<<false;QTest::newRow("dark")<<true;
}
void ReaderChecks::settingsPagesKeepDraftsAndUseNativeCacheAndRegionControls() {
    QFETCH(bool,dark);
    QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign|is not a function).*"));
    ReadingPreferenceGuard preferences;ChatGptPreferenceGuard profiles;
    QSettings saved;const QString cacheKey="reader/preferences/pageCacheBudgetMiB";
    const bool hadCache=saved.contains(cacheKey);const auto oldCache=saved.value(cacheKey);const int oldBudget=RasterCache::budgetMiB();
    const auto restore=qScopeGuard([&]{if(hadCache)saved.setValue(cacheKey,oldCache);else saved.remove(cacheKey);saved.sync();RasterCache::setBudgetMiB(oldBudget);});
    saved.setValue(cacheKey,96);saved.setValue("chatGptPlan/connectionMode","apiKey");saved.remove("chatGptPlan/accounts");saved.sync();
    NativeCorpus::Viewer view;QVERIFY(view.window);auto *surface=readerSurfaceForTest(view.window);
    surface->setProperty("appearance",dark?"dark":"light");
    QVERIFY(QMetaObject::invokeMethod(surface,"showSettings"));auto *settings=view.window->findChild<QQuickWindow *>("settingsWindow");QVERIFY(settings);
    QTRY_VERIFY(settings->isVisible());settings->resize(816,650);settings->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),settings);
    const auto item=[&](const char *name){return visualItem(settings->contentItem(),name);};
    const auto route=[&](const char *name){return QMetaObject::invokeMethod(settings,"selectPage",Q_ARG(QVariant,name));};
    const QStringList pages{"reading","performance","ai","workflow","requests"};
    QCOMPARE(settings->property("selectedPage").toString(),QString("reading"));
    auto *first=item("settingsNavreading");QVERIFY(first);
    auto *rail=item("settingsNavigation"),*group=item("settingsGroupai"),*title=item("settingsPageTitle"),*close=item("settingsClose");
    QVERIFY(rail && group && title && close);
    QTRY_COMPARE(rail->width(),210);
    QCOMPARE(rail->height(),settings->height());
    QCOMPARE(first->height(),44);
    QCOMPARE(first->mapToScene(QPointF()).x(),12);
    QCOMPARE(close->width(),30);
    QCOMPARE(title->mapToScene(QPointF()).x(),241);
    QVERIFY(group->isVisible());
    QVERIFY(group->mapToScene(QPointF(0,group->height())).y()<item("settingsNavai")->mapToScene(QPointF()).y());
    if(qEnvironmentVariableIsSet("LYRA_READER_QT_UI_CAPTURE")) {
        QTest::qWait(100);
        QVERIFY(settings->grabWindow().save(qEnvironmentVariable("LYRA_READER_QT_UI_CAPTURE")+(dark?"/settings-dark.png":"/settings-light.png")));
    }
    settings->resize(360,280);
    QTRY_COMPARE(rail->width(),52);
    QTRY_VERIFY(!group->isVisible());
    auto *last=item("settingsNavrequests");QVERIFY(last);
    QVERIFY(last->mapToScene(QPointF(0,last->height())).y()<=settings->height());
    settings->resize(816,650);
    QTRY_COMPARE(rail->width(),210);
    first->forceActiveFocus(Qt::TabFocusReason);
    for(int i=1;i<pages.size();++i){QTest::keyClick(settings,Qt::Key_Down);QCOMPARE(settings->property("selectedPage").toString(),pages[i]);auto *button=item(qPrintable("settingsNav"+pages[i]));QVERIFY(button && button->hasActiveFocus());}
    for(int i=pages.size()-2;i>=0;--i){QTest::keyClick(settings,Qt::Key_Up);QCOMPARE(settings->property("selectedPage").toString(),pages[i]);}
    auto *preview=item("settingsRegionWindowPreview"),*parchment=item("settingsRegionParchmentPreview"),*border=item("settingsFocusBorderPickerSegment1");QVERIFY(preview && parchment && border);
    QTRY_VERIFY(preview->isVisible() && parchment->isVisible() && border->isVisible());
    const auto oldStyle=surface->property("regionConversationStyle").toString();
    auto *choice=oldStyle=="window" ? parchment : preview;
    QVERIFY(QMetaObject::invokeMethod(settings,"revealSetting",Q_ARG(QVariant,QVariant::fromValue<QObject *>(choice))));
    choice->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(settings,Qt::Key_Space);QVERIFY(choice->property("selected").toBool());
    border->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(settings,Qt::Key_Space);QVERIFY(!item("settingsFocusModeBorder")->property("checked").toBool());
    QVERIFY(route("performance"));auto *budget=item("settingsPageCacheBudget");QVERIFY(budget && budget->isVisible());QCOMPARE(budget->property("value").toInt(),96);
    budget->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(settings,Qt::Key_Up);QCOMPARE(budget->property("value").toInt(),112);
    QVERIFY(settings->property("cacheBudgetEdited").toBool());QCOMPARE(view.workspace.pageCacheBudgetMiB().toInt(),96);
    QVERIFY(route("workflow"));QVERIFY(item("settingsOutputLanguage")->isVisible());QVERIFY(!budget->isVisible());
    QVERIFY(route("reading"));QVERIFY(choice->property("selected").toBool());QCOMPARE(surface->property("regionConversationStyle").toString(),oldStyle);
    QTest::keyClick(settings,Qt::Key_Escape);QTRY_VERIFY(!settings->isVisible());QCOMPARE(view.workspace.pageCacheBudgetMiB().toInt(),96);QCOMPARE(surface->property("regionConversationStyle").toString(),oldStyle);
    QVERIFY(QMetaObject::invokeMethod(surface,"showSettings"));QTRY_VERIFY(settings->isVisible());QVERIFY(route("performance"));QCOMPARE(budget->property("value").toInt(),96);
    budget->setProperty("value",32);QVERIFY(QMetaObject::invokeMethod(budget,"valueModified"));
    WorkspaceController peer;QVERIFY(peer.applyPageCacheBudget(64,96).isEmpty());
    QVERIFY(QMetaObject::invokeMethod(settings,"save"));QVERIFY(settings->isVisible());QVERIFY(settings->property("connectionError").toString().contains("another window"));QCOMPARE(view.workspace.pageCacheBudgetMiB().toInt(),64);
    QVERIFY(settings->close());QVERIFY(QMetaObject::invokeMethod(surface,"showSettings"));QTRY_VERIFY(settings->isVisible());QCOMPARE(budget->property("value").toInt(),64);
    auto *reset=item("settingsCacheDefault");QVERIFY(reset);QVERIFY(QMetaObject::invokeMethod(reset,"clicked"));
    QVERIFY(QMetaObject::invokeMethod(settings,"save"));QTRY_VERIFY(!settings->isVisible());QCOMPARE(view.workspace.pageCacheBudgetMiB().toInt(),96);QCOMPARE(RasterCache::budgetMiB(),96);
    QVERIFY(QMetaObject::invokeMethod(surface,"showSettings"));QTRY_VERIFY(settings->isVisible());QVERIFY(route("requests"));
    auto *history=item("settingsRequestHistory");QVERIFY(history && history->isVisible());
    auto *audit=settings->findChild<QObject *>("auditDialog");QVERIFY(audit);QVERIFY(!audit->property("visible").toBool());
    auto *clear=settings->findChild<QObject *>("inlineClearAuditConfirmation");QVERIFY(clear);
    settings->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),settings);
    QVERIFY(QMetaObject::invokeMethod(settings,"confirmAuditClear"));QTRY_VERIFY(clear->property("opened").toBool());
    QTest::keyClick(settings,Qt::Key_Escape);QTRY_VERIFY(!clear->property("visible").toBool());QVERIFY(settings->isVisible());
    settings->resize(360,580);QVERIFY(route("ai"));auto *mode=item("settingsAiConnectionModeSegment0");QVERIFY(mode && mode->isVisible());
    auto *label=mode->property("contentItem").value<QQuickItem *>();QVERIFY(label);const QFontMetricsF metrics(mode->property("font").value<QFont>());
    QTRY_VERIFY2(metrics.horizontalAdvance(mode->property("text").toString())<=label->width()+1,"Connection choices must fit the compact sidebar layout");
    QTest::keyClick(settings,Qt::Key_Escape);QTRY_VERIFY(!settings->isVisible());

    view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/multipage.pdf"));
    auto *document=view.workspace.activeReader();
    QTRY_COMPARE(document->pageCount(),3);
    QVERIFY(settleReaderViewport(view.window));
    QVERIFY(QMetaObject::invokeMethod(surface,"showSettings"));
    QTRY_VERIFY(settings->isVisible());
    QVERIFY(route("reading"));
    auto *facing=item("settingsPageLayoutSegment1");QVERIFY(facing && facing->isEnabled());
    facing->forceActiveFocus(Qt::TabFocusReason);
    QTest::keyClick(settings,Qt::Key_Space);
    QCOMPARE(settings->property("draftLayout").toString(),QString("Facing"));
    QCOMPARE(surface->property("layoutMode").toString(),QString("Continuous"));
    QVERIFY(QMetaObject::invokeMethod(settings,"save"));
    QTRY_VERIFY(!settings->isVisible());
    QCOMPARE(surface->property("layoutMode").toString(),QString("Facing"));
    QVERIFY(settleReaderViewport(view.window));
    QVERIFY(QMetaObject::invokeMethod(surface,"showSettings"));
    QTRY_VERIFY(settings->isVisible());
    settings->setProperty("draftLayout","Continuous");
    view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));
    QTRY_COMPARE(view.workspace.activeReader()->pageCount(),1);
    QVERIFY(settleReaderViewport(view.window));
    QVERIFY(QMetaObject::invokeMethod(settings,"save"));
    QVERIFY(settings->isVisible());
    QVERIFY(settings->property("connectionError").toString().contains("layout changed"));
    QVERIFY(settings->close());
}
