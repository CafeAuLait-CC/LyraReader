#include "ReaderChecks.h"
#include "ReaderChecksSupport.h"

void ReaderChecks::savedFreeTextIsAdoptedForInlineEditingAndKeepsItsIdentityOnSave() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/saved-free-text.pdf";
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        reader->submit("mark_create",{{"entry",QVariantMap{{"kind","textBox"},{"page",0},{"version",1},{"rect",QVariantMap{{"x",80},{"y",250},{"width",180},{"height",60}}},{"color","#2B2B2EFF"},{"note","PDF-owned text"},{"fontSize",14},{"textAlignment","right"}}}});
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        const auto identity=reader->data().value("marks").toMap().value("annotations").toList().first().toMap().value("id");
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"saveDocument",Q_ARG(QVariant,false)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));
        const auto all=readerSurfaceForTest(view.window)->property("annotations").value<QJSValue>().toVariant().toList();QCOMPARE(all.size(),1);const auto loaded=all.first().toMap();QVERIFY(loaded.value("foreign").toBool());QCOMPARE(loaded.value("kind").toString(),QString("textBox"));
        auto *propertiesDialog=view.window->findChild<QObject *>("annotationEditor");QVERIFY(propertiesDialog);QVERIFY(QMetaObject::invokeMethod(propertiesDialog,"close"));QTRY_VERIFY(!propertiesDialog->property("visible").toBool());
        auto *page=visualItem(view.window->contentItem(),"pdfPage0");QVERIFY(page);const double zoom=readerSurfaceForTest(view.window)->property("zoom").toDouble();const auto point=page->mapToScene(QPointF(150*zoom,280*zoom)).toPoint();
        QTest::mouseClick(view.window,Qt::LeftButton,Qt::NoModifier,point);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY2(!view.window->findChild<QObject *>("annotationEditor")->property("visible").toBool(),"The first click must not open a property dialog that consumes the second click");
        QTest::mouseDClick(view.window,Qt::LeftButton,Qt::NoModifier,point);
        QTest::mouseRelease(view.window,Qt::LeftButton,Qt::NoModifier,point);
        auto *editing=view.window->findChild<QObject *>("placedTextEditing");QVERIFY(editing);
        QTRY_VERIFY2(editing->property("active").toBool(),qPrintable(reader->error()+" / "+readerSurfaceForTest(view.window)->property("operationStatus").toString()));
        QTRY_VERIFY2(!editing->property("token").toString().isEmpty(),qPrintable(editing->property("error").toString()));
        QPointer<QQuickItem> input;QTRY_VERIFY((input=visualItem(view.window->contentItem(),"placedTextInput0")) && input->isVisible() && input->hasActiveFocus());
        QVERIFY(!editing->property("created").toBool());QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));
        const auto entry=editing->property("entry");const auto entryMap=entry.metaType()==QMetaType::fromType<QJSValue>() ? entry.value<QJSValue>().toVariant().toMap() : entry.toMap();
        QCOMPARE(entryMap.value("fileIdentity").toString(),"nm:"+identity.toString());
        QCOMPARE(input->property("horizontalAlignment").toInt(),int(Qt::AlignRight));
        QVERIFY(!view.window->findChild<QObject *>("annotationEditor")->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(input,"selectAll"));for(char key:QByteArray("Saved after adoption"))QTest::keyClick(view.window,key);
        QTest::keyClick(view.window,Qt::Key_Return,Qt::ControlModifier);QTRY_VERIFY(!editing->property("active").toBool());QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"saveDocument",Q_ARG(QVariant,false)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));
        ReaderController reopened;reopened.openFile(QUrl::fromLocalFile(path));QTRY_COMPARE_WITH_TIMEOUT(reopened.pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reopened.pendingCommands(),0,10000);
        const auto saved=reopened.data().value("annotations").toList();QCOMPARE(saved.size(),1);const auto annotation=saved.first().toMap();QCOMPARE(annotation.value("contents").toString(),QString("Saved after adoption"));QCOMPARE(annotation.value("id").toString(),"nm:"+identity.toString());
    }

void ReaderChecks::nativeUndoAfterCancellingAnAdoptedTextEditLeavesAnIdleTransactionClean() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/idle-transaction.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/flatten.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        reader->submit("page_stage",{{"operation",QVariantMap{{"Rotate",QVariantMap{{"pages",QVariantList{0}},{"quarter_turns",1}}}}},{"current_page",0},{"selected_pages",QVariantList{0}}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);
        reader->submit("page_undo");QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));QVERIFY(!reader->hasUnsavedChanges());
        QVariantMap annotation;const auto all=readerSurfaceForTest(view.window)->property("annotations").value<QJSValue>().toVariant().toList();for(const auto &value:all)if(value.toMap().value("kind")=="textBox"){annotation=value.toMap();break;}QVERIFY(!annotation.isEmpty());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"selectAnnotation",Q_ARG(QVariant,annotation),Q_ARG(QVariant,true)));
        auto *editing=view.window->findChild<QObject *>("placedTextEditing");QVERIFY(editing);QPointer<QQuickItem> input;QTRY_VERIFY((input=visualItem(view.window->contentItem(),"placedTextInput0")) && input->isVisible() && input->hasActiveFocus());
        QVERIFY(QMetaObject::invokeMethod(input,"selectAll"));for(char key:QByteArray("Cancelled draft"))QTest::keyClick(view.window,key);QTest::qWait(650);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));
        const auto editRect=editing->property("rect").value<QJSValue>().toVariant().toMap();
        QVERIFY(editRect.value("height").toDouble()>=reader->data().value("annotation_rules").toMap().value("min_text_box_height_pt").toDouble());
        QTest::keyClick(view.window,Qt::Key_Escape);QTRY_VERIFY(!editing->property("active").toBool());QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QTest::keyClick(view.window,Qt::Key_Z,Qt::ControlModifier);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY2(!reader->hasUnsavedChanges(),qPrintable(QString("Focus after cancellation: %1; marks: %2").arg(view.window->activeFocusItem() ? view.window->activeFocusItem()->objectName() : QString("none"),QString::fromUtf8(QJsonDocument::fromVariant(reader->data().value("marks")).toJson(QJsonDocument::Compact)))));
        QVERIFY(reader->data().value("marks").toMap().value("annotations").toList().isEmpty());
    }

void ReaderChecks::unrotatedDateStartsAnInlineEditorAndSelectsTheWholeDate() {
        QTemporaryDir scratch;
        QVERIFY(scratch.isValid());
        const auto path=scratch.path()+"/inline-date.pdf";
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        NativeCorpus::Viewer view;
        QVERIFY(view.window);
        view.workspace.openFile(QUrl::fromLocalFile(path));
        auto *reader=view.workspace.activeReader();
        QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),1,10000);
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"setFillTool",Q_ARG(QVariant,"date")));
        readerSurfaceForTest(view.window)->setProperty("selection",QVariantMap{{"page",0},{"start",0},{"end",3}});
        QVERIFY(!readerSurfaceForTest(view.window)->property("selection").isNull());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"pageClicked",Q_ARG(QVariant,0),Q_ARG(QVariant,200.0),Q_ARG(QVariant,300.0),Q_ARG(QVariant,400.0),Q_ARG(QVariant,400.0)));
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QPointer<QQuickItem> input=visualItem(view.window->contentItem(),"placedTextInput0");
        QVERIFY2(input,"A zero-degree date must open the editor over its own page box");
        QTRY_VERIFY(input->isVisible());
        QTRY_VERIFY(input->isVisible() && input->hasActiveFocus());
        QVERIFY2(readerSurfaceForTest(view.window)->property("selection").isNull(),"Editing a placed date must clear the underlying PDF text selection");
        const auto today=reader->formattedDate("medium").value("text").toString();
        QCOMPARE(input->property("selectedText").toString(),today);
        const auto snapshot=qEnvironmentVariable("LYRA_READER_INLINE_DATE_SNAPSHOT");
        if(!snapshot.isEmpty()){QTest::qWait(40);QVERIFY(view.window->grabWindow().save(snapshot));}
        readerSurfaceForTest(view.window)->setProperty("fitting",false);
        readerSurfaceForTest(view.window)->setProperty("zoom",1.54);
        for (char key : QByteArray("Typed through native Qt")) QTest::keyClick(view.window,key);
        QTest::qWait(80);
        QTRY_VERIFY2(input->property("contentHeight").toDouble()+input->property("topPadding").toDouble()+input->property("bottomPadding").toDouble()<=input->height()+1,
            "Every typed line must fit inside the automatically sized editor");
        QTest::keyClick(view.window,Qt::Key_Return,Qt::ControlModifier);
        QVERIFY2(!input || !input->isVisible() || input->property("readOnly").toBool(),"Finishing freezes the acknowledged text before the asynchronous end command");
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QTRY_VERIFY(!input || !input->isVisible());
        QVERIFY2(!input || !input->hasActiveFocus(),"A closed text editor must release keyboard focus");
        QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));
        auto entries=reader->data().value("marks").toMap().value("annotations").toList();
        QCOMPARE(entries.size(),1);
        QCOMPARE(entries.first().toMap().value("note").toString(),QString("Typed through native Qt"));
        // All keystrokes in the editing session are one edit, separate from creation.
        reader->submit("marks_undo");
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QCOMPARE(reader->data().value("marks").toMap().value("annotations").toList().first().toMap().value("note").toString(),today);
        reader->submit("marks_redo");
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"saveDocument",Q_ARG(QVariant,false)));
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);
        QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));
        QVERIFY(!reader->hasUnsavedChanges());
        ReaderController reopened;
        reopened.openFile(QUrl::fromLocalFile(path));
        QTRY_COMPARE_WITH_TIMEOUT(reopened.pageCount(),1,10000);
        QTRY_COMPARE_WITH_TIMEOUT(reopened.pendingCommands(),0,10000);
        const auto embedded=reopened.data().value("annotations").toList();
        QCOMPARE(embedded.size(),1);
        QCOMPARE(embedded.first().toMap().value("contents").toString(),QString("Typed through native Qt"));
    }

void ReaderChecks::inlineDateEscapeCancelsAllDurableFlushesAndTabSwitchCommitsTheLastText() {
        QTemporaryDir scratch;
        QVERIFY(scratch.isValid());
        const auto path=scratch.path()+"/inline-date.pdf";
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        NativeCorpus::Viewer view;
        QVERIFY(view.window);
        view.workspace.openFile(QUrl::fromLocalFile(path));
        auto *reader=view.workspace.activeReader();
        QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),1,10000);
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"setFillTool",Q_ARG(QVariant,"date")));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"pageClicked",Q_ARG(QVariant,0),Q_ARG(QVariant,200.0),Q_ARG(QVariant,300.0),Q_ARG(QVariant,400.0),Q_ARG(QVariant,400.0)));
        QPointer<QQuickItem> input;

        QTRY_VERIFY((input=visualItem(view.window->contentItem(),"placedTextInput0")) && input->isVisible() && input->hasActiveFocus());
        for(const auto &text:{QByteArray("first"),QByteArray("second")}) {
            QTest::keyClick(view.window,Qt::Key_A,Qt::ControlModifier);
            for(char key:text)QTest::keyClick(view.window,key);
            QTRY_COMPARE_WITH_TIMEOUT(reader->data().value("marks").toMap().value("annotations").toList().first().toMap().value("note").toString(),QString::fromLatin1(text),10000);
            QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        }
        QTest::keyClick(view.window,Qt::Key_Escape);
        QTRY_VERIFY(!input || !input->isVisible());
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(!reader->hasUnsavedChanges());
        QVERIFY(reader->noteDrafts().isEmpty());
        QVERIFY(reader->data().value("marks").toMap().value("annotations").toList().isEmpty());
        QVERIFY(!reader->data().value("marks").toMap().value("can_undo").toBool());
        // Escape also cancels a placement whose creation acknowledgement is still queued.
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"setFillTool",Q_ARG(QVariant,"date")));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"pageClicked",Q_ARG(QVariant,0),Q_ARG(QVariant,200.0),Q_ARG(QVariant,300.0),Q_ARG(QVariant,400.0),Q_ARG(QVariant,400.0)));
        QTest::keyClick(view.window,Qt::Key_Escape);
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(reader->data().value("marks").toMap().value("annotations").toList().isEmpty());
        QVERIFY(!reader->hasUnsavedChanges());
        // Merely opening and finishing the editor must not add a geometry-only undo step.
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"setFillTool",Q_ARG(QVariant,"date")));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"pageClicked",Q_ARG(QVariant,0),Q_ARG(QVariant,200.0),Q_ARG(QVariant,300.0),Q_ARG(QVariant,400.0),Q_ARG(QVariant,400.0)));
        QTRY_VERIFY((input=visualItem(view.window->contentItem(),"placedTextInput0")) && input->isVisible() && input->hasActiveFocus());
        QTest::keyClick(view.window,Qt::Key_Return,Qt::ControlModifier);
        QTRY_VERIFY(!input || !input->isVisible());
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        reader->submit("marks_undo");
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(reader->data().value("marks").toMap().value("annotations").toList().isEmpty());
        QVERIFY(!reader->hasUnsavedChanges());
        // Returning the desktop to another tab is deferred until the last text is durable.
        view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/multipage.pdf"));
        auto *other=view.workspace.activeReader();
        QTRY_COMPARE_WITH_TIMEOUT(other->pageCount(),3,10000);
        QTRY_COMPARE_WITH_TIMEOUT(other->pendingCommands(),0,10000);
        view.workspace.selectTab(0);
        QTRY_COMPARE(view.workspace.activeReader(),reader);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"setFillTool",Q_ARG(QVariant,"date")));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"pageClicked",Q_ARG(QVariant,0),Q_ARG(QVariant,200.0),Q_ARG(QVariant,300.0),Q_ARG(QVariant,400.0),Q_ARG(QVariant,400.0)));
        input=visualItem(view.window->contentItem(),"placedTextInput0");
        QTRY_VERIFY((input=visualItem(view.window->contentItem(),"placedTextInput0")) && input->isVisible() && input->hasActiveFocus());
        for(char key:QByteArray("Last text before switching tabs"))QTest::keyClick(view.window,key);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"selectReaderTab",Q_ARG(QVariant,1),Q_ARG(QVariant,false)));
        QTRY_COMPARE_WITH_TIMEOUT(view.workspace.activeReader(),other,10000);
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QCOMPARE(reader->data().value("marks").toMap().value("annotations").toList().first().toMap().value("note").toString(),QString("Last text before switching tabs"));
        QVERIFY(reader->noteDrafts().isEmpty());
        QVERIFY(!other->hasUnsavedChanges());
    }

void ReaderChecks::inlineDatePreservesTheDraftWhenItsCacheChangedOutsideTheApp() {
        QTemporaryDir scratch;
        QVERIFY(scratch.isValid());
        const auto path=scratch.path()+"/date-conflict.pdf";
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        QFile original(path);QVERIFY(original.open(QIODevice::ReadOnly));const auto pdfBefore=original.readAll();original.close();
        NativeCorpus::Viewer view;
        QVERIFY(view.window);
        view.workspace.openFile(QUrl::fromLocalFile(path));
        auto *reader=view.workspace.activeReader();
        QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),1,10000);
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"setFillTool",Q_ARG(QVariant,"date")));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"pageClicked",Q_ARG(QVariant,0),Q_ARG(QVariant,200.0),Q_ARG(QVariant,300.0),Q_ARG(QVariant,400.0),Q_ARG(QVariant,400.0)));
        QPointer<QQuickItem> input;
        QTRY_VERIFY((input=visualItem(view.window->contentItem(),"placedTextInput0")) && input->isVisible() && input->hasActiveFocus());
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QFile cache(reader->data().value("marks").toMap().value("path").toString());
        QVERIFY(cache.open(QIODevice::ReadOnly));const auto cacheBefore=cache.readAll();cache.close();
        QVERIFY(cache.open(QIODevice::WriteOnly));QCOMPARE(cache.write(cacheBefore+" "),cacheBefore.size()+1);cache.close();
        for(char key:QByteArray("Preserve this draft"))QTest::keyClick(view.window,key);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"saveDocument",Q_ARG(QVariant,false)));
        QTRY_VERIFY_WITH_TIMEOUT(!reader->error().isEmpty(),10000);
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(input->isVisible());
        QCOMPARE(input->property("text").toString(),QString("Preserve this draft"));
        QVERIFY(!reader->noteDrafts().isEmpty());
        QVERIFY(original.open(QIODevice::ReadOnly));QCOMPARE(original.readAll(),pdfBefore);original.close();
        QVERIFY(cache.open(QIODevice::ReadOnly));QCOMPARE(cache.readAll(),cacheBefore+" ");cache.close();
        QTest::keyClick(view.window,Qt::Key_Escape);
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(input->isVisible());
        // Restore the controlled fixture's bytes, then retry cancellation. Production never
        // performs this repair automatically or overwrites another process's cache changes.
        QVERIFY(cache.open(QIODevice::WriteOnly));QCOMPARE(cache.write(cacheBefore),cacheBefore.size());cache.close();
        QTest::keyClick(view.window,Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!input || !input->isVisible(),10000);
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(!reader->hasUnsavedChanges());
    }

void ReaderChecks::inlineDateSaveAndCloseDrainsThePendingTextSession() {
        QTemporaryDir scratch;
        QVERIFY(scratch.isValid());
        const auto path=scratch.path()+"/date-close.pdf";
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        NativeCorpus::Viewer view;
        QVERIFY(view.window);
        view.workspace.openFile(QUrl::fromLocalFile(path));
        QPointer<ReaderController> reader=view.workspace.activeReader();
        QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),1,10000);
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"setFillTool",Q_ARG(QVariant,"date")));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"pageClicked",Q_ARG(QVariant,0),Q_ARG(QVariant,200.0),Q_ARG(QVariant,300.0),Q_ARG(QVariant,400.0),Q_ARG(QVariant,400.0)));
        QPointer<QQuickItem> input;
        QTRY_VERIFY((input=visualItem(view.window->contentItem(),"placedTextInput0")) && input->isVisible() && input->hasActiveFocus());
        for(char key:QByteArray("Closed without losing the last text"))QTest::keyClick(view.window,key);
        view.workspace.closeTab(0);
        auto *confirmation=view.window->findChild<QObject *>("closeChangesConfirmation");
        QVERIFY(confirmation);QTRY_VERIFY_WITH_TIMEOUT(confirmation->property("opened").toBool(),10000);
        QVERIFY(clickDialogButton(view.window,confirmation,"Save"));
        QTRY_VERIFY_WITH_TIMEOUT(reader.isNull(),15000);
        ReaderController reopened;
        reopened.openFile(QUrl::fromLocalFile(path));
        QTRY_COMPARE_WITH_TIMEOUT(reopened.pageCount(),1,10000);
        QTRY_COMPARE_WITH_TIMEOUT(reopened.pendingCommands(),0,10000);
        QVERIFY2(reopened.error().isEmpty(),qPrintable(reopened.error()));
        const auto embedded=reopened.data().value("annotations").toList();
        QCOMPARE(embedded.size(),1);
        QCOMPARE(embedded.first().toMap().value("contents").toString(),QString("Closed without losing the last text"));
        QVERIFY(!reopened.hasUnsavedChanges());
    }

void ReaderChecks::lateDatePlacementDoesNotOpenAnEditorAfterChangingToolRowsOrReaders() {
        QTemporaryDir scratch;
        QVERIFY(scratch.isValid());
        const auto path=scratch.path()+"/date-owner.pdf";
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        NativeCorpus::Viewer view;
        QVERIFY(view.window);
        view.workspace.openFile(QUrl::fromLocalFile(path));
        auto *first=view.workspace.activeReader();
        QTRY_COMPARE_WITH_TIMEOUT(first->pageCount(),1,10000);
        QTRY_COMPARE_WITH_TIMEOUT(first->pendingCommands(),0,10000);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"setFillTool",Q_ARG(QVariant,"date")));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"pageClicked",Q_ARG(QVariant,0),Q_ARG(QVariant,200.0),Q_ARG(QVariant,300.0),Q_ARG(QVariant,400.0),Q_ARG(QVariant,400.0)));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"setSecondaryRow",Q_ARG(QVariant,"edit"),Q_ARG(QVariant,true)));
        QTRY_COMPARE_WITH_TIMEOUT(first->pendingCommands(),0,10000);
        auto *editor=view.window->findChild<QObject *>("placedTextEditing");
        auto *dialog=view.window->findChild<QObject *>("annotationEditor");
        QVERIFY(editor && dialog);
        QVERIFY(!editor->property("active").toBool());
        QVERIFY(!dialog->property("visible").toBool());
        QCOMPARE(readerSurfaceForTest(view.window)->property("secondaryRow").toString(),QString("edit"));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"setFillTool",Q_ARG(QVariant,"date")));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"pageClicked",Q_ARG(QVariant,0),Q_ARG(QVariant,200.0),Q_ARG(QVariant,300.0),Q_ARG(QVariant,400.0),Q_ARG(QVariant,400.0)));
        view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/multipage.pdf"));
        auto *other=view.workspace.activeReader();
        QVERIFY(other!=first);
        QTRY_COMPARE_WITH_TIMEOUT(other->pageCount(),3,10000);
        QTRY_COMPARE_WITH_TIMEOUT(other->pendingCommands(),0,10000);
        QTRY_COMPARE_WITH_TIMEOUT(first->pendingCommands(),0,10000);
        QVERIFY(!editor->property("active").toBool());
        QVERIFY(!editor->property("waitingForCreation").toBool());
        QVERIFY(!dialog->property("visible").toBool());
        QVERIFY(!other->hasUnsavedChanges());
    }

void ReaderChecks::inlineDateKeepsFocusAndSelectionWhenPageRowsAreRebuilt() {
        QTemporaryDir scratch;
        QVERIFY(scratch.isValid());
        const auto path=scratch.path()+"/date-reflow.pdf";
        QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",path));
        NativeCorpus::Viewer view;
        QVERIFY(view.window);
        view.workspace.openFile(QUrl::fromLocalFile(path));
        auto *reader=view.workspace.activeReader();
        QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),3,10000);
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"setFillTool",Q_ARG(QVariant,"date")));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"pageClicked",Q_ARG(QVariant,0),Q_ARG(QVariant,200.0),Q_ARG(QVariant,300.0),Q_ARG(QVariant,400.0),Q_ARG(QVariant,400.0)));
        QPointer<QQuickItem> input;
        QTRY_VERIFY((input=visualItem(view.window->contentItem(),"placedTextInput0")) && input->isVisible() && input->hasActiveFocus());
        const auto selected=input->property("selectedText").toString();
        QVERIFY(!selected.isEmpty());
        reader->setLayout("Facing",12);
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QTRY_VERIFY((input=visualItem(view.window->contentItem(),"placedTextInput0")) && input->isVisible() && input->hasActiveFocus());
        QCOMPARE(input->property("selectedText").toString(),selected);
        QTest::keyClick(view.window,Qt::Key_Escape);
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(!reader->hasUnsavedChanges());
    }

void ReaderChecks::dateFormatInspectorPlacesEditableTextAndRejectsAReopenedDocument() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/date.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"setFillTool",Q_ARG(QVariant,"date")));
        auto *format=visualItem(view.window->contentItem(),"fillDateFormat"),*preview=visualItem(view.window->contentItem(),"fillDatePreview");QVERIFY(format && preview);QVERIFY(format->isVisible());
        QVERIFY(QMetaObject::invokeMethod(format,"activated",Q_ARG(int,3)));QCOMPARE(readerSurfaceForTest(view.window)->property("fillDateFormat").toString(),QString("iso"));
        const auto today=reader->formattedDate("iso").value("text").toString();QCOMPARE(preview->property("text").toString(),today);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"pageClicked",Q_ARG(QVariant,0),Q_ARG(QVariant,200.0),Q_ARG(QVariant,300.0),Q_ARG(QVariant,400.0),Q_ARG(QVariant,400.0)));
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));
        const auto entries=reader->data().value("marks").toMap().value("annotations").toList();QCOMPARE(entries.size(),1);const auto date=entries.first().toMap();QCOMPARE(date.value("kind").toString(),QString("textBox"));QCOMPARE(date.value("note").toString(),today);QCOMPARE(date.value("fontSize").toInt(),14);
        reader->submit("marks_undo");QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(!reader->hasUnsavedChanges());reader->submit("marks_redo");QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"saveDocument",Q_ARG(QVariant,false)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));QVERIFY(!reader->hasUnsavedChanges());
        ReaderController reopened;reopened.openFile(QUrl::fromLocalFile(path));QTRY_COMPARE_WITH_TIMEOUT(reopened.pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reopened.pendingCommands(),0,10000);const auto saved=reopened.data().value("annotations").toList();QCOMPARE(saved.size(),1);QCOMPARE(saved.first().toMap().value("kind").toString(),QString("freeText"));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"setFillTool",Q_ARG(QVariant,"date")));const auto generation=reader->documentGeneration();reader->openFile(QUrl::fromLocalFile(path));QTRY_VERIFY_WITH_TIMEOUT(!reader->loading() && reader->pendingCommands()==0 && reader->pageCount()==1,10000);QVERIFY(reader->documentGeneration()!=generation);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"pageClicked",Q_ARG(QVariant,0),Q_ARG(QVariant,200.0),Q_ARG(QVariant,300.0),Q_ARG(QVariant,400.0),Q_ARG(QVariant,400.0)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(!reader->hasUnsavedChanges());QVERIFY(reader->data().value("marks").toMap().value("annotations").toList().isEmpty());QCOMPARE(reader->data().value("annotations").toList().size(),1);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"setFillTool",Q_ARG(QVariant,"date")));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"clearFillTool"));QVERIFY(!reader->hasUnsavedChanges());
    }

void ReaderChecks::fillAndSignUsesSevenToolsAndVectorCheckmarks() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/fill.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        WorkspaceController workspace;QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
        workspace.openFile(QUrl::fromLocalFile(path));auto *reader=workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setSecondaryRow",Q_ARG(QVariant,"fill"),Q_ARG(QVariant,false)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        for(const auto &name:{"fillTooltext","signatureToolButton","fillTooldate","fillToolcheck","fillToolcross","stampToolButton","fillToolimage"}){auto *button=visualItem(window->contentItem(),name);QVERIFY2(button,name);QVERIFY(button->isVisible());}
        QVERIFY(!readerSurfaceForTest(window)->property("fillInspectorVisible").toBool());QTRY_VERIFY(!readerSurfaceForTest(window)->property("positionRestoring").toBool());readerSurfaceForTest(window)->setProperty("fitting",false);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"changeZoom",Q_ARG(QVariant,0.75),Q_ARG(QVariant,300),Q_ARG(QVariant,300)));
        int expected=0;for(const auto &kind:{"check","cross","date","text"}) {
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setFillTool",Q_ARG(QVariant,kind)));QTRY_VERIFY(readerSurfaceForTest(window)->property("fillInspectorVisible").toBool());QTRY_VERIFY_WITH_TIMEOUT(visualItem(window->contentItem(),"pdfPage0") && visualItem(window->contentItem(),"pdfPage0")->property("texturesReady").toBool(),10000);
            auto *page=visualItem(window->contentItem(),"pdfPage0");const double zoom=readerSurfaceForTest(window)->property("zoom").toDouble();const QPoint point=page->mapToScene(QPointF(200*zoom,(300+expected*40)*zoom)).toPoint();QVERIFY2(QRect(0,0,window->width(),window->height()).contains(point),qPrintable(QString("Placement point %1,%2 outside %3x%4 at zoom %5").arg(point.x()).arg(point.y()).arg(window->width()).arg(window->height()).arg(zoom)));QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,point);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);const auto entries=reader->data().value("marks").toMap().value("annotations").toList();QCOMPARE(entries.size(),++expected);QCOMPARE(entries.last().toMap().value("kind").toString(),QString(expected<=2 ? "ink" : "textBox"));QVERIFY(readerSurfaceForTest(window)->property("fillTool").toString().isEmpty());
        }
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"saveDocument",Q_ARG(QVariant,false)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));QVERIFY(!reader->hasUnsavedChanges());
    }

void ReaderChecks::xfaWriteControlsStayReadOnlyAndLocalBookmarksRemainUsable() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/xfa.pdf",output=scratch.path()+"/blocked.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/xfa-refusal.pdf",path));QFile source(path);QVERIFY(source.open(QIODevice::ReadOnly));const auto original=source.readAll();source.close();
        WorkspaceController workspace;QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
        workspace.openFile(QUrl::fromLocalFile(path));auto *reader=workspace.activeReader();QTRY_VERIFY_WITH_TIMEOUT(reader->pageCount()>0,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(readerSurfaceForTest(window)->property("xfaReadOnly").toBool());QVERIFY(!readerSurfaceForTest(window)->property("canModifyPdf").toBool());
        for(const auto &name:{"annotateButton","fillSignButton","saveDocumentAction","saveDocumentAsAction"}){auto *control=window->findChild<QObject *>(name);QVERIFY2(control,name);QVERIFY(!control->property("enabled").toBool());}
        const auto idle=reader->pendingCommands();QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setAnnotationTool",Q_ARG(QVariant,"ink")));QCOMPARE(readerSurfaceForTest(window)->property("annotationTool").toString(),QString("select"));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"toggleForms"));QVERIFY(!readerSurfaceForTest(window)->property("formToolActive").toBool());
        const QVariant pageEdit=QVariantMap{{"InsertBlank",QVariantMap{{"index",0}}}};QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"pageOperation",Q_ARG(QVariant,pageEdit)));QCOMPARE(reader->pendingCommands(),idle);QVERIFY(!readerSurfaceForTest(window)->property("pageEditBusy").toBool());
        auto *save=window->findChild<QObject *>("documentSaveDialog");QVERIFY(save);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"chooseExport",Q_ARG(QVariant,"annotations")));QVERIFY(!save->property("visible").toBool());
        reader->submit("mark_create",{{"entry",QVariantMap{{"kind","stickyNote"},{"page",0}}}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);const auto reason=reader->data().value("xfa_status").toMap().value("read_only_reason").toString();QCOMPARE(reader->error(),reason);
        reader->submit("save_current_annotations",{{"destination",output}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QCOMPARE(reader->error(),reason);QVERIFY(!QFile::exists(output));reader->dismissError();
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"addBookmark"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));QCOMPARE(reader->data().value("marks").toMap().value("bookmarks").toList().size(),1);QVERIFY(!reader->hasUnsavedChanges());
        reader->submit("marks_undo");QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(reader->data().value("marks").toMap().value("bookmarks").toList().isEmpty());reader->submit("marks_redo");QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QCOMPARE(reader->data().value("marks").toMap().value("bookmarks").toList().size(),1);
        reader->submit("text",{{"page",0}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(reader->error().isEmpty());QPointer<ReaderController> closing=reader;workspace.closeTab(0);QTRY_VERIFY_WITH_TIMEOUT(closing.isNull(),10000);auto *confirmation=window->findChild<QObject *>("closeChangesConfirmation");QVERIFY(confirmation);QVERIFY(!confirmation->property("visible").toBool());
        ReaderController reopened;reopened.openFile(QUrl::fromLocalFile(path));QTRY_VERIFY_WITH_TIMEOUT(reopened.pageCount()>0,10000);QTRY_COMPARE_WITH_TIMEOUT(reopened.pendingCommands(),0,10000);QCOMPARE(reopened.data().value("marks").toMap().value("bookmarks").toList().size(),1);QVERIFY(!reopened.hasUnsavedChanges());QVERIFY(source.open(QIODevice::ReadOnly));QCOMPARE(source.readAll(),original);
    }

void ReaderChecks::cachedDraftCloseSavesOnlyTheChosenBackgroundTab() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto firstPath=scratch.path()+"/first.pdf",secondPath=scratch.path()+"/second.pdf";
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",firstPath));QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",secondPath));QFile source(firstPath);QVERIFY(source.open(QIODevice::ReadOnly));const auto original=source.readAll();source.close();
        WorkspaceController workspace;QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
        workspace.openFile(QUrl::fromLocalFile(firstPath));auto *first=workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(first->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(first->pendingCommands(),0,10000);
        first->submit("bookmark_create",{{"page",0},{"title","Saved from background tab"},{"yPt",20}});QTRY_COMPARE_WITH_TIMEOUT(first->pendingCommands(),0,10000);QVERIFY(first->hasUnsavedChanges());
        first->submit("marks_undo");QTRY_COMPARE_WITH_TIMEOUT(first->pendingCommands(),0,10000);QVERIFY(!first->hasUnsavedChanges());first->submit("marks_redo");QTRY_COMPARE_WITH_TIMEOUT(first->pendingCommands(),0,10000);QVERIFY(first->hasUnsavedChanges());
        workspace.openFile(QUrl::fromLocalFile(secondPath));auto *second=workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(second->pageCount(),3,10000);QTRY_COMPARE_WITH_TIMEOUT(second->pendingCommands(),0,10000);QVERIFY(!second->hasUnsavedChanges());
        QPointer<ReaderController> closing=first;workspace.closeTab(0);auto *dialog=window->findChild<QObject *>("closeChangesConfirmation");QVERIFY(dialog);QTRY_VERIFY(dialog->property("opened").toBool());
        QVERIFY(clickDialogButton(window,dialog,"Save"));QTRY_VERIFY_WITH_TIMEOUT(closing.isNull(),15000);QCOMPARE(workspace.activeReader(),second);QCOMPARE(workspace.tabs().size(),1);
        ReaderController reopened;reopened.openFile(QUrl::fromLocalFile(firstPath));QTRY_COMPARE_WITH_TIMEOUT(reopened.pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reopened.pendingCommands(),0,10000);QVERIFY(!reopened.hasUnsavedChanges());QCOMPARE(reopened.data().value("marks").toMap().value("bookmarks").toList().first().toMap().value("title").toString(),QString("Saved from background tab"));
        QVERIFY(source.open(QIODevice::ReadOnly));QVERIFY(source.readAll()!=original);
    }

void ReaderChecks::discardCloseKeepsOpaqueRecordsAndPreservesDraftsOnMetadataFailure() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/discard.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        QString recordsPath;{ReaderController probe;probe.openFile(QUrl::fromLocalFile(path));QTRY_COMPARE_WITH_TIMEOUT(probe.pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(probe.pendingCommands(),0,10000);recordsPath=probe.data().value("marks").toMap().value("path").toString();}
        const QByteArray foreign=R"({ "kind":"future", "id":"9CD73B7D-7A3A-4FB0-814A-AF0211B7DDEF", "page":0, "raw":1.0000000000000001 })";
        QFile records(recordsPath);QVERIFY(records.open(QIODevice::WriteOnly));records.write("["+foreign+"]\n");records.close();
        WorkspaceController workspace;QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
        workspace.openFile(QUrl::fromLocalFile(path));auto *reader=workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);reader->submit("bookmark_create",{{"page",0},{"title","Keep on failure"},{"yPt",20}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QFile pending(QFileInfo(recordsPath).dir().filePath("changes.json"));QVERIFY(pending.open(QIODevice::ReadOnly));const auto baseline=pending.readAll();pending.close();QVERIFY(pending.open(QIODevice::WriteOnly));const auto external=baseline+" \n";pending.write(external);pending.close();
        reader->setNoteDraft("pending-note","Keep this note");reader->setEditDraft("forms",QVariantMap{{"pending",true}});
        workspace.closeTab(0);auto *dialog=window->findChild<QObject *>("closeChangesConfirmation");QVERIFY(dialog);QTRY_VERIFY(dialog->property("opened").toBool());QVERIFY(clickDialogButton(window,dialog,"Discard"));
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QTRY_VERIFY(!reader->error().isEmpty());QCOMPARE(workspace.activeReader(),reader);QVERIFY(reader->hasUnsavedChanges());QVERIFY(!reader->noteDrafts().isEmpty());QVERIFY(reader->hasEditDrafts());
        QVERIFY(pending.open(QIODevice::ReadOnly));QCOMPARE(pending.readAll(),external);pending.close();QVERIFY(pending.open(QIODevice::WriteOnly));pending.write(baseline);pending.close();
        QPointer<ReaderController> closing=reader;workspace.closeTab(0);QTRY_VERIFY(dialog->property("opened").toBool());QVERIFY(clickDialogButton(window,dialog,"Discard"));QTRY_VERIFY_WITH_TIMEOUT(closing.isNull(),10000);
        QVERIFY(records.open(QIODevice::ReadOnly));QVERIFY(records.readAll().contains(foreign));records.close();ReaderController reopened;reopened.openFile(QUrl::fromLocalFile(path));QTRY_COMPARE_WITH_TIMEOUT(reopened.pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reopened.pendingCommands(),0,10000);QVERIFY(!reopened.hasUnsavedChanges());QCOMPARE(reopened.data().value("marks").toMap().value("preserved").toInt(),1);QVERIFY(reopened.data().value("marks").toMap().value("bookmarks").toList().isEmpty());
    }

void ReaderChecks::closeReviewAndFailedOrStaleSavesKeepTheDocumentOpen() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/review.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/form-fields.pdf",path));QFile source(path);QVERIFY(source.open(QIODevice::ReadOnly));const auto original=source.readAll();source.close();
        WorkspaceController workspace;QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
        workspace.openFile(QUrl::fromLocalFile(path));auto *reader=workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),2,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);reader->setEditDraft("forms",QVariantMap{{"review",true}});
        workspace.closeTab(0);auto *dialog=window->findChild<QObject *>("closeChangesConfirmation");QVERIFY(dialog);QTRY_VERIFY(dialog->property("opened").toBool());QVERIFY(clickDialogButton(window,dialog,"Review"));QTRY_VERIFY(readerSurfaceForTest(window)->property("formToolActive").toBool());QVERIFY(reader->hasEditDrafts());QCOMPARE(workspace.activeReader(),reader);
        reader->setEditDraft("forms",{});reader->submit("bookmark_create",{{"page",0},{"title","Close save"},{"yPt",20}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(source.open(QIODevice::Append));source.write("\n% external change\n");source.close();QVERIFY(source.open(QIODevice::ReadOnly));const auto external=source.readAll();source.close();
        workspace.closeTab(0);QTRY_VERIFY(dialog->property("opened").toBool());QVERIFY(clickDialogButton(window,dialog,"Save"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QTRY_VERIFY(!reader->error().isEmpty());QCOMPARE(workspace.activeReader(),reader);QVERIFY(reader->hasUnsavedChanges());QVERIFY(source.open(QIODevice::ReadOnly));QCOMPARE(source.readAll(),external);source.close();
        QVERIFY(source.open(QIODevice::WriteOnly));source.write(original);source.close();workspace.closeTab(0);QTRY_VERIFY(dialog->property("opened").toBool());QVERIFY(clickDialogButton(window,dialog,"Save"));reader->setNoteDraft("late-note","Typed after Save was requested");
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);QTRY_VERIFY(readerSurfaceForTest(window)->property("operationStatus").toString().contains("New changes"));QCOMPARE(workspace.activeReader(),reader);QVERIFY(reader->noteDrafts().contains("late-note"));
    }

void ReaderChecks::signedCloseCopyCancellationAndSuccessProtectTheOriginal() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/signed.pdf",copy=scratch.path()+"/unsigned.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/signed-signature.pdf",path));QFile source(path);QVERIFY(source.open(QIODevice::ReadOnly));const auto original=source.readAll();source.close();
        WorkspaceController workspace;QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
        workspace.openFile(QUrl::fromLocalFile(path));auto *reader=workspace.activeReader();QTRY_VERIFY_WITH_TIMEOUT(reader->pageCount()>0,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);reader->submit("bookmark_create",{{"page",0},{"title","Unsigned copy bookmark"},{"yPt",20}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        auto *dialog=window->findChild<QObject *>("closeChangesConfirmation"),*save=window->findChild<QObject *>("documentSaveDialog");QVERIFY(dialog && save);workspace.closeTab(0);QTRY_VERIFY(dialog->property("opened").toBool());QVERIFY(clickDialogButton(window,dialog,"Save"));QTRY_VERIFY(save->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(save,"rejected"));QVERIFY(QMetaObject::invokeMethod(save,"close"));QCOMPARE(workspace.activeReader(),reader);QVERIFY(reader->hasUnsavedChanges());
        QPointer<ReaderController> closing=reader;workspace.closeTab(0);QTRY_VERIFY(dialog->property("opened").toBool());QVERIFY(clickDialogButton(window,dialog,"Save"));QTRY_VERIFY(save->property("visible").toBool());QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"exportTo",Q_ARG(QVariant,QUrl::fromLocalFile(copy))));QTRY_VERIFY_WITH_TIMEOUT(closing.isNull(),15000);QMetaObject::invokeMethod(save,"close");
        QVERIFY(source.open(QIODevice::ReadOnly));QCOMPARE(source.readAll(),original);ReaderController reopened;reopened.openFile(QUrl::fromLocalFile(copy));QTRY_VERIFY_WITH_TIMEOUT(reopened.pageCount()>0,10000);QTRY_COMPARE_WITH_TIMEOUT(reopened.pendingCommands(),0,10000);QVERIFY(!reopened.data().value("signature_status").toMap().value("signed").toBool());QVERIFY(!reopened.hasUnsavedChanges());QCOMPARE(reopened.data().value("marks").toMap().value("bookmarks").toList().first().toMap().value("title").toString(),QString("Unsigned copy bookmark"));
    }

void ReaderChecks::quitCollectsIndependentDocumentSurfacesInTheSameWindow() {
    QTemporaryDir scratch;QVERIFY(scratch.isValid());
    const auto firstPath=scratch.filePath("primary.pdf"),secondPath=scratch.filePath("secondary.pdf");
    QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",firstPath));
    QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",secondPath));
    NativeCorpus::Viewer view;QVERIFY(view.window);
    WorkspaceController secondary;
    QQmlComponent component(&view.engine);
    component.setData(R"QML(import QtQuick
        Item {
            required property var session
            property bool closeApproved: false
            property int preparations: 0
            property int saves: 0
            function prepareForQuit() { ++preparations; return true; }
            function prepareQuitSave(operation) { ++saves; return {current_page: 2}; }
            function prepareDiscardForQuit() {}
        }
    )QML",QUrl("qrc:/test/SecondaryDocumentSurface.qml"));
    QScopedPointer<QObject> surface(component.createWithInitialProperties({{"session",QVariant::fromValue(&secondary)}}));
    QVERIFY2(surface,qPrintable(component.errorString()));
    auto *item=qobject_cast<QQuickItem *>(surface.data());QVERIFY(item);
    item->setParentItem(view.window->contentItem());
    QVERIFY(secondary.attachReaderSurface(item,view.window));
    QCOMPARE(secondary.readerWindow(),view.window);
    QCOMPARE(secondary.readerSurface(),item);
    QCOMPARE(view.workspace.readerSurface(),readerSurfaceForTest(view.window));
    QVERIFY(!view.workspace.attachReaderSurface(item,view.window));
    QQuickWindow unrelated;
    QVERIFY(!secondary.attachReaderSurface(item,&unrelated));
    view.workspace.openFile(QUrl::fromLocalFile(firstPath));
    secondary.openFile(QUrl::fromLocalFile(secondPath));
    auto *first=view.workspace.activeReader(),*second=secondary.activeReader();
    QTRY_COMPARE_WITH_TIMEOUT(first->pageCount(),1,10000);
    QTRY_COMPARE_WITH_TIMEOUT(second->pageCount(),3,10000);
    QTRY_COMPARE_WITH_TIMEOUT(first->pendingCommands()+second->pendingCommands(),0,10000);
    first->submit("bookmark_create",{{"page",0},{"title","Primary pane mark"},{"yPt",10}});
    second->submit("bookmark_create",{{"page",2},{"title","Secondary pane mark"},{"yPt",20}});
    QTRY_COMPARE_WITH_TIMEOUT(first->pendingCommands()+second->pendingCommands(),0,10000);
    auto *quit=view.workspace.quitCoordinator();QSignalSpy accepted(quit,&QuitCoordinator::accepted);
    const auto cleanup=qScopeGuard([&]{quit->cancel();});
    secondary.requestQuit();
    QTRY_COMPARE_WITH_TIMEOUT(quit->phase(),QString("prompt"),10000);
    QCOMPARE(quit->documents().size(),2);
    QVERIFY(view.window->contentItem()->isEnabled());
    QCOMPARE(surface->property("preparations").toInt(),1);
    quit->cancel();QVERIFY(!quit->busy());
    QVERIFY(view.window->isVisible());
    QVERIFY(first->hasUnsavedChanges() && second->hasUnsavedChanges());
    secondary.requestQuit();QTRY_COMPARE_WITH_TIMEOUT(quit->phase(),QString("prompt"),10000);
    quit->decide("save");
    QTRY_COMPARE_WITH_TIMEOUT(accepted.count(),1,15000);
    QVERIFY(!view.window->isVisible());
    QCOMPARE(surface->property("saves").toInt(),1);
    QVERIFY(readerSurfaceForTest(surface)->property("closeApproved").toBool());
    QVERIFY(!first->hasUnsavedChanges() && !second->hasUnsavedChanges());
    ReaderController reopened;
    reopened.openFile(QUrl::fromLocalFile(secondPath));
    QTRY_COMPARE_WITH_TIMEOUT(reopened.pageCount(),3,10000);
    QTRY_COMPARE_WITH_TIMEOUT(reopened.pendingCommands(),0,10000);
    QCOMPARE(reopened.data().value("marks").toMap().value("bookmarks").toList().first().toMap().value("title").toString(),QString("Secondary pane mark"));
    item->setParentItem(nullptr);surface.reset();
    QVERIFY(!secondary.readerWindow());
    QVERIFY(!secondary.readerSurface());
}

void ReaderChecks::quitCollectsEveryWindowBeforeCancelOrDiscard() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());
        const auto firstPath=scratch.path()+"/quit-first.pdf",secondPath=scratch.path()+"/quit-second.pdf";
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",firstPath));QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",secondPath));
        auto bytes=[](const QString &path){QFile file(path);return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};};
        const auto firstBytes=bytes(firstPath),secondBytes=bytes(secondPath);QVERIFY(!firstBytes.isEmpty() && !secondBytes.isEmpty());
        std::weak_ptr<LyraReaderDesktopDocument> documentA,documentB;
        {
        NativeCorpus::Viewer first,second,clean;QVERIFY(first.window && second.window && clean.window);
        if(qEnvironmentVariableIsSet("LYRA_READER_QUIT_DARK_NARROW")){readerSurfaceForTest(first.window)->setProperty("appearance","dark");first.window->resize(640,480);}
        first.workspace.openFile(QUrl::fromLocalFile(firstPath));second.workspace.openFile(QUrl::fromLocalFile(secondPath));
        auto *a=first.workspace.activeReader(),*b=second.workspace.activeReader();
        QTRY_COMPARE_WITH_TIMEOUT(a->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(b->pageCount(),3,10000);QTRY_COMPARE_WITH_TIMEOUT(a->pendingCommands()+b->pendingCommands(),0,10000);
        documentA=a->documentHandle();documentB=b->documentHandle();
        a->submit("bookmark_create",{{"page",0},{"title","Discarded bookmark"},{"yPt",20}});
        b->submit("page_stage",{{"operation",QVariantMap{{"Rotate",QVariantMap{{"pages",QVariantList{1}},{"quarter_turns",1}}}}}});
        auto *quit=first.workspace.quitCoordinator();QSignalSpy accepted(quit,&QuitCoordinator::accepted);
        const auto cleanup=qScopeGuard([&]{quit->cancel();});
        first.workspace.requestQuit();QTRY_COMPARE_WITH_TIMEOUT(quit->phase(),QString("prompt"),15000);QCOMPARE(quit->documents().size(),2);
        auto *dialog=first.window->findChild<QObject *>("quitChangesConfirmation");QVERIFY(dialog);QTRY_VERIFY(dialog->property("opened").toBool());
        QCOMPARE(quit->documents()[0].toMap().value("title").toString(),a->title());QVERIFY(quit->documents()[1].toMap().value("summary").toString().contains("page edits"));
        const auto screenshot=qEnvironmentVariable("LYRA_READER_QUIT_SNAPSHOT");if(!screenshot.isEmpty())QVERIFY(first.window->grabWindow().save(screenshot));
        QVERIFY(!second.window->contentItem()->isEnabled());QVERIFY(clean.window->isVisible());
        QVERIFY(clickDialogButton(first.window,dialog,"Cancel"));QTRY_VERIFY(!quit->busy());QCOMPARE(accepted.count(),0);
        QVERIFY(first.window->isVisible() && second.window->isVisible() && clean.window->isVisible());QVERIFY(second.window->contentItem()->isEnabled());
        QVERIFY(a->hasUnsavedChanges() && b->hasUnsavedChanges());QCOMPARE(bytes(firstPath),firstBytes);QCOMPARE(bytes(secondPath),secondBytes);
        first.workspace.requestQuit();QTRY_COMPARE(quit->phase(),QString("prompt"));QTRY_VERIFY(dialog->property("opened").toBool());QVERIFY(clickDialogButton(first.window,dialog,"Discard All Changes"));
        QTRY_COMPARE_WITH_TIMEOUT(accepted.count(),1,15000);QVERIFY(!first.window->isVisible() && !second.window->isVisible() && !clean.window->isVisible());
        QCOMPARE(bytes(firstPath),firstBytes);QCOMPARE(bytes(secondPath),secondBytes);QVERIFY(a->hasUnsavedChanges() && b->hasUnsavedChanges());
        }
        // Simulate the next launch after the closed editor objects and their
        // outstanding workers have released the editable document handles.
        QTRY_VERIFY(documentA.expired() && documentB.expired());
        ReaderController reopenedA,reopenedB;reopenedA.openFile(QUrl::fromLocalFile(firstPath));reopenedB.openFile(QUrl::fromLocalFile(secondPath));
        QTRY_COMPARE_WITH_TIMEOUT(reopenedA.pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reopenedB.pageCount(),3,10000);QTRY_COMPARE_WITH_TIMEOUT(reopenedA.pendingCommands()+reopenedB.pendingCommands(),0,10000);
        QVERIFY(reopenedA.data().value("marks").toMap().value("error").isNull());QVERIFY(reopenedB.data().value("marks").toMap().value("error").isNull());
        QVERIFY(!reopenedA.hasUnsavedChanges() && !reopenedB.hasUnsavedChanges());QVERIFY(reopenedA.data().value("marks").toMap().value("bookmarks").toList().isEmpty());QVERIFY(!reopenedB.data().value("marks").toMap().value("page_session_active").toBool());
    }

void ReaderChecks::quitSavesInactiveTabsAndCollectsAllCopyDestinationsBeforeWriting() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/quit-normal.pdf",signedPath=scratch.path()+"/quit-signed.pdf",copyPath=scratch.path()+"/quit-copy.pdf";
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));QVERIFY(QFile::copy(root+"/tests/fixtures/signed-signature.pdf",signedPath));
        auto bytes=[](const QString &path){QFile file(path);return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};};const auto original=bytes(path),signedBytes=bytes(signedPath);
        NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *normal=view.workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(normal->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(normal->pendingCommands(),0,10000);normal->submit("bookmark_create",{{"page",0},{"title","Inactive tab saved"},{"yPt",20}});QTRY_COMPARE_WITH_TIMEOUT(normal->pendingCommands(),0,10000);
        view.workspace.openFile(QUrl::fromLocalFile(signedPath));auto *signedReader=view.workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(signedReader->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(signedReader->pendingCommands(),0,10000);signedReader->submit("bookmark_create",{{"page",0},{"title","Copy saved"},{"yPt",20}});QTRY_COMPARE_WITH_TIMEOUT(signedReader->pendingCommands(),0,10000);
        auto *quit=view.workspace.quitCoordinator();const auto cleanup=qScopeGuard([&]{quit->cancel();});QSignalSpy accepted(quit,&QuitCoordinator::accepted);
        auto *dialog=view.window->findChild<QObject *>("quitChangesConfirmation"),*picker=view.window->findChild<QObject *>("quitSaveCopyDialog");QVERIFY(dialog && picker);
        view.workspace.requestQuit();QTRY_COMPARE(quit->phase(),QString("prompt"));QTRY_VERIFY(dialog->property("opened").toBool());QVERIFY(clickDialogButton(view.window,dialog,"Save All"));QTRY_COMPARE(quit->phase(),QString("copy"));QTRY_VERIFY(picker->property("visible").toBool());
        QCOMPARE(bytes(path),original);QCOMPARE(bytes(signedPath),signedBytes);QVERIFY(QMetaObject::invokeMethod(picker,"rejected"));QTRY_VERIFY(!quit->busy());QVERIFY(view.window->isVisible());QVERIFY(normal->hasUnsavedChanges() && signedReader->hasUnsavedChanges());QCOMPARE(view.workspace.activeReader(),signedReader);
        view.workspace.requestQuit();QTRY_COMPARE(quit->phase(),QString("prompt"));quit->decide("save");QTRY_COMPARE(quit->phase(),QString("copy"));quit->chooseCopy(QUrl::fromLocalFile(path));QTRY_VERIFY(!quit->busy());QVERIFY(quit->message().contains("open original"));QCOMPARE(bytes(path),original);QVERIFY(!QFile::exists(copyPath));
        view.workspace.requestQuit();QTRY_COMPARE(quit->phase(),QString("prompt"));quit->decide("save");QTRY_COMPARE(quit->phase(),QString("copy"));quit->chooseCopy(QUrl::fromLocalFile(copyPath));
        QTRY_COMPARE_WITH_TIMEOUT(accepted.count(),1,20000);QVERIFY(!view.window->isVisible());QCOMPARE(bytes(signedPath),signedBytes);QVERIFY(bytes(path)!=original);QVERIFY(QFile::exists(copyPath));
        ReaderController reopened,copy;reopened.openFile(QUrl::fromLocalFile(signedPath));copy.openFile(QUrl::fromLocalFile(copyPath));QTRY_COMPARE_WITH_TIMEOUT(reopened.pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(copy.pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reopened.pendingCommands()+copy.pendingCommands(),0,10000);QVERIFY(!reopened.hasUnsavedChanges());QVERIFY(reopened.data().value("marks").toMap().value("bookmarks").toList().isEmpty());QVERIFY(!copy.data().value("signature_status").toMap().value("signed").toBool());QCOMPARE(copy.data().value("marks").toMap().value("bookmarks").toList().first().toMap().value("title").toString(),QString("Copy saved"));
    }

void ReaderChecks::quitDiscardFailureKeepsEveryDocumentDraftAndRecoveryBytes() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto one=scratch.filePath("quit-discard-one.pdf"),two=scratch.filePath("quit-discard-two.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",one));QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",two));
        NativeCorpus::Viewer first,second;QVERIFY(first.window && second.window);first.workspace.openFile(QUrl::fromLocalFile(one));second.workspace.openFile(QUrl::fromLocalFile(two));auto *a=first.workspace.activeReader(),*b=second.workspace.activeReader();QTRY_COMPARE(a->pageCount()+b->pageCount(),2);QTRY_COMPARE(a->pendingCommands()+b->pendingCommands(),0);
        for(auto *reader:{a,b})reader->submit("bookmark_create",{{"page",0},{"title","Keep the entire quit batch"},{"yPt",20}});QTRY_COMPARE(a->pendingCommands()+b->pendingCommands(),0);QVERIFY(a->hasUnsavedChanges() && b->hasUnsavedChanges());
        const auto read=[](const QString &path){QFile f(path);return f.open(QIODevice::ReadOnly)?f.readAll():QByteArray();};
        const auto aPath=a->data().value("marks").toMap().value("path").toString(),bPath=b->data().value("marks").toMap().value("path").toString();const auto aPending=QFileInfo(aPath).dir().filePath("changes.json"),bPending=QFileInfo(bPath).dir().filePath("changes.json");
        const auto aRecords=read(aPath),aState=read(aPending),bRecords=read(bPath),bState=read(bPending);QVERIFY(!aRecords.isEmpty() && !aState.isEmpty() && !bState.isEmpty());const auto pdfOne=read(one),pdfTwo=read(two);
        const auto external=bState+" \n";QFile changed(bPending);QVERIFY(changed.open(QIODevice::WriteOnly));QCOMPARE(changed.write(external),external.size());changed.close();
        auto *quit=first.workspace.quitCoordinator();const auto cleanup=qScopeGuard([&]{quit->cancel();});QSignalSpy accepted(quit,&QuitCoordinator::accepted);first.workspace.requestQuit();QTRY_COMPARE(quit->phase(),QString("prompt"));quit->decide("discard");QTRY_VERIFY_WITH_TIMEOUT(!quit->busy(),15000);
        QCOMPARE(accepted.count(),0);QVERIFY(first.window->isVisible() && second.window->isVisible());QVERIFY2(a->hasUnsavedChanges(),"A later discard failure must not retire an earlier document draft");QVERIFY(b->hasUnsavedChanges());QCOMPARE(read(aPath),aRecords);QCOMPARE(read(aPending),aState);QCOMPARE(read(bPath),bRecords);QCOMPARE(read(bPending),external);QCOMPARE(read(one),pdfOne);QCOMPARE(read(two),pdfTwo);
    }

void ReaderChecks::quitLateDraftCancelsTheExactCommittedBatchAndPreservesRecovery() {
        QTemporaryDir scratch;const auto path=scratch.filePath("quit-late-receipt.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_COMPARE(reader->pageCount(),1);QTRY_COMPARE(reader->pendingCommands(),0);
        reader->submit("bookmark_create",{{"page",0},{"title","Recover after cancelled decision"},{"yPt",20}});QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(reader->hasUnsavedChanges());
        auto *quit=view.workspace.quitCoordinator();bool injected=false;const auto late=connect(quit,&QuitCoordinator::changed,&view.workspace,[&]{if(quit->phase()=="recording" && !injected){injected=true;reader->setNoteDraft("late","Keep this later draft");}});
        const auto cleanup=qScopeGuard([&]{disconnect(late);quit->cancel();});QSignalSpy accepted(quit,&QuitCoordinator::accepted);view.workspace.requestQuit();QTRY_COMPARE(quit->phase(),QString("prompt"));quit->decide("discard");QTRY_VERIFY_WITH_TIMEOUT(!quit->busy(),15000);QVERIFY(injected);QCOMPARE(accepted.count(),0);QVERIFY(view.window->isVisible());QVERIFY(quit->message().contains("New changes"));QCOMPARE(reader->noteDrafts().value("late").toString(),QString("Keep this later draft"));
        ReaderController recovered;recovered.openFile(QUrl::fromLocalFile(path));QTRY_COMPARE(recovered.pageCount(),1);QTRY_COMPARE(recovered.pendingCommands(),0);QVERIFY(recovered.hasUnsavedChanges());QCOMPARE(recovered.data().value("marks").toMap().value("bookmarks").toList().size(),1);
    }

void ReaderChecks::quitNewWorkspaceDuringRecordingCancelsWithoutClosingReaders() {
        QTemporaryDir scratch;const auto path=scratch.filePath("quit-new-workspace.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_COMPARE(reader->pageCount(),1);QTRY_COMPARE(reader->pendingCommands(),0);reader->submit("bookmark_create",{{"page",0},{"title","Retain while another reader is created"},{"yPt",20}});QTRY_COMPARE(reader->pendingCommands(),0);
        auto *quit=view.workspace.quitCoordinator();std::unique_ptr<WorkspaceController> lateWorkspace;
        const auto late=connect(quit,&QuitCoordinator::changed,&view.workspace,[&]{if(quit->phase()=="recording" && !lateWorkspace)lateWorkspace=std::make_unique<WorkspaceController>();});
        const auto cleanup=qScopeGuard([&]{disconnect(late);quit->cancel();});QSignalSpy accepted(quit,&QuitCoordinator::accepted);view.workspace.requestQuit();QTRY_COMPARE(quit->phase(),QString("prompt"));quit->decide("discard");QTRY_VERIFY_WITH_TIMEOUT(!quit->busy(),15000);QVERIFY(lateWorkspace);QCOMPARE(accepted.count(),0);QVERIFY(view.window->isVisible());QVERIFY(reader->hasUnsavedChanges());
        ReaderController recovered;recovered.openFile(QUrl::fromLocalFile(path));QTRY_COMPARE(recovered.pageCount(),1);QTRY_COMPARE(recovered.pendingCommands(),0);QVERIFY(recovered.hasUnsavedChanges());
    }

void ReaderChecks::quitPreflightsDraftsAndReportsPartialSuccessWithoutClosingWindows() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto one=scratch.path()+"/quit-one.pdf",two=scratch.path()+"/quit-two.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",one));QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",two));
        NativeCorpus::Viewer first,second;QVERIFY(first.window && second.window);first.workspace.openFile(QUrl::fromLocalFile(one));second.workspace.openFile(QUrl::fromLocalFile(two));auto *a=first.workspace.activeReader(),*b=second.workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(a->pageCount()+b->pageCount(),4,10000);QTRY_COMPARE_WITH_TIMEOUT(a->pendingCommands()+b->pendingCommands(),0,10000);
        for(auto *reader:{a,b})reader->submit("bookmark_create",{{"page",0},{"title","Keep unresolved"},{"yPt",20}});QTRY_COMPARE_WITH_TIMEOUT(a->pendingCommands()+b->pendingCommands(),0,10000);
        a->submit("page_stage",{{"operation",QVariantMap{{"Rotate",QVariantMap{{"pages",QVariantList{0}},{"quarter_turns",1}}}}},{"current_page",0}});QTRY_COMPARE_WITH_TIMEOUT(a->pendingCommands(),0,10000);QTRY_VERIFY(!readerSurfaceForTest(first.window)->property("positionRestoring").toBool());QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(first.window),"navigate",Q_ARG(QVariant,2),Q_ARG(QVariant,40)));QTRY_COMPARE(readerSurfaceForTest(first.window)->property("currentPage").toInt(),2);QTRY_COMPARE_WITH_TIMEOUT(a->pendingCommands(),0,10000);
        QVERIFY(visualItem(first.window->contentItem(),"pdfPage2"));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(first.window),"saveReadingPosition"));const auto anchor=first.workspace.viewState(a).value("viewportAnchor").toMap();QCOMPARE(anchor.value("page").toInt(),2);QVERIFY(anchor.contains("y"));
        auto *quit=first.workspace.quitCoordinator();const auto cleanup=qScopeGuard([&]{quit->cancel();});QSignalSpy accepted(quit,&QuitCoordinator::accepted);
        b->setEditDraft("content",QVariantMap{{"text","Unfinished text"}});first.workspace.requestQuit();QTRY_COMPARE(quit->phase(),QString("prompt"));quit->decide("save");QTRY_VERIFY(!quit->busy());QVERIFY(quit->message().contains("Review"));QVERIFY(a->hasUnsavedChanges() && b->hasUnsavedChanges());
        b->setEditDraft("content",{});first.workspace.requestQuit();QTRY_COMPARE(quit->phase(),QString("prompt"));b->setNoteDraft("late-note","Do not lose this");quit->decide("discard");QTRY_VERIFY(!quit->busy());QVERIFY(quit->message().contains("changed"));QVERIFY(!b->noteDrafts().isEmpty());b->clearNoteDraft("late-note");
        const auto recordPath=b->data().value("marks").toMap().value("path").toString();QFile pending(QFileInfo(recordPath).dir().filePath("changes.json"));QVERIFY(pending.open(QIODevice::ReadOnly));const auto baseline=pending.readAll();pending.close();QVERIFY(pending.open(QIODevice::WriteOnly));const auto external=baseline+" \n";pending.write(external);pending.close();
        first.workspace.requestQuit();QTRY_COMPARE(quit->phase(),QString("prompt"));quit->decide("save");QTRY_VERIFY_WITH_TIMEOUT(!quit->busy(),15000);QCOMPARE(accepted.count(),0);QVERIFY(first.window->isVisible() && second.window->isVisible());QVERIFY(!a->hasUnsavedChanges());QVERIFY(b->hasUnsavedChanges());QVERIFY(quit->message().contains("Earlier successful"));QVERIFY(second.window->contentItem()->isEnabled());QVERIFY(pending.open(QIODevice::ReadOnly));QCOMPARE(pending.readAll(),external);pending.close();QTRY_VERIFY(!readerSurfaceForTest(first.window)->property("positionRestoring").toBool());QCOMPARE(readerSurfaceForTest(first.window)->property("currentPage").toInt(),2);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(first.window),"saveReadingPosition"));const auto after=first.workspace.viewState(a).value("viewportAnchor").toMap();QCOMPARE(after.value("page"),anchor.value("page"));QVERIFY2(qAbs(after.value("y").toDouble()-anchor.value("y").toDouble())<2,qPrintable(QString("before=%1 after=%2").arg(QString::fromUtf8(QJsonDocument::fromVariant(anchor).toJson(QJsonDocument::Compact)),QString::fromUtf8(QJsonDocument::fromVariant(after).toJson(QJsonDocument::Compact)))));
        QVERIFY(pending.open(QIODevice::WriteOnly));pending.write(baseline);pending.close();first.workspace.requestQuit();QTRY_COMPARE(quit->phase(),QString("prompt"));quit->decide("discard");QTRY_COMPARE_WITH_TIMEOUT(accepted.count(),1,15000);
    }

void ReaderChecks::quitResolutionAndCrashRecoverySurviveARealProcessBoundary() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto previous=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",previous);});
        for(const QString mode:{"crash","discard","discard-event","save"}) {
            const auto path=scratch.path()+"/"+mode+".pdf",cache=scratch.path()+"/"+mode+"-cache";QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",path));QFile file(path);QVERIFY(file.open(QIODevice::ReadOnly));const auto before=file.readAll();file.close();
            QProcess child;auto env=QProcessEnvironment::systemEnvironment();env.insert("QT_QPA_PLATFORM","offscreen");env.insert("QT_QUICK_BACKEND","software");env.remove("LYRA_READER_REQUIRE_NATIVE_QT");child.setProcessEnvironment(env);child.start(QCoreApplication::applicationFilePath(),{"--quit-recovery-child",mode,path,cache});QVERIFY(child.waitForStarted(5000));QVERIFY(child.waitForFinished(45000));QVERIFY2(child.exitCode()==9,child.readAllStandardError().constData());
            qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",cache.toUtf8());ReaderController reopened;reopened.openFile(QUrl::fromLocalFile(path));QTRY_COMPARE_WITH_TIMEOUT(reopened.pageCount(),3,10000);QTRY_COMPARE_WITH_TIMEOUT(reopened.pendingCommands(),0,10000);QVERIFY2(reopened.error().isEmpty(),qPrintable(reopened.error()));const auto marks=reopened.data().value("marks").toMap();
            QCOMPARE(reopened.hasUnsavedChanges(),mode=="crash");QCOMPARE(marks.value("page_session_active").toBool(),mode=="crash");
            if(mode.startsWith("discard"))QVERIFY(marks.value("bookmarks").toList().isEmpty());else QCOMPARE(marks.value("bookmarks").toList().first().toMap().value("title").toString(),QString("Process-boundary bookmark"));
            QVERIFY(file.open(QIODevice::ReadOnly));QCOMPARE(file.readAll()==before,mode!="save");file.close();
        }
    }

void ReaderChecks::quitRejectsAmbiguousDuplicateSourcesAndReopenedReaderHandles() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/duplicates.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));NativeCorpus::Viewer first,second;QVERIFY(first.window && second.window);
        first.workspace.openFile(QUrl::fromLocalFile(path));auto *a=first.workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(a->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(a->pendingCommands(),0,10000);a->submit("bookmark_create",{{"page",0},{"title","Two windows"},{"yPt",20}});QTRY_COMPARE_WITH_TIMEOUT(a->pendingCommands(),0,10000);
        second.workspace.openFile(QUrl::fromLocalFile(path));auto *b=second.workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(b->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(b->pendingCommands(),0,10000);QVERIFY(a->hasUnsavedChanges() && b->hasUnsavedChanges());
        auto *quit=first.workspace.quitCoordinator();const auto cleanup=qScopeGuard([&]{quit->cancel();});first.workspace.requestQuit();QTRY_COMPARE(quit->phase(),QString("prompt"));quit->decide("save");QTRY_VERIFY(!quit->busy());QVERIFY(quit->message().contains("more than one"));QVERIFY(a->hasUnsavedChanges() && b->hasUnsavedChanges());
        first.workspace.requestQuit();QTRY_COMPARE(quit->phase(),QString("prompt"));const auto old=b->documentHandle();b->openFile(QUrl::fromLocalFile(path));QTRY_VERIFY_WITH_TIMEOUT(!b->loading() && b->pendingCommands()==0 && b->hasUnsavedChanges(),10000);QVERIFY(old!=b->documentHandle());quit->decide("discard");QTRY_VERIFY(!quit->busy());QVERIFY(quit->message().contains("changed"));QVERIFY(a->hasUnsavedChanges() && b->hasUnsavedChanges());
    }

void ReaderChecks::quitKeepsLateNotesWhenACopyCompletes() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/late-signed.pdf",copy=scratch.path()+"/late-copy.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/signed-signature.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);reader->submit("bookmark_create",{{"page",0},{"title","Saved copy"},{"yPt",20}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        const auto late=connect(reader,&ReaderController::commandFinished,&view.workspace,[&](quint64,const QString &operation,const QVariant &,const QString &error){if(operation=="save_document_copy" && error.isEmpty())reader->setNoteDraft("late","New work after the copy started");});
        auto *quit=view.workspace.quitCoordinator();const auto cleanup=qScopeGuard([&]{disconnect(late);quit->cancel();});QSignalSpy accepted(quit,&QuitCoordinator::accepted);
        view.workspace.requestQuit();QTRY_COMPARE(quit->phase(),QString("prompt"));quit->decide("save");QTRY_COMPARE(quit->phase(),QString("copy"));quit->chooseCopy(QUrl::fromLocalFile(copy));QTRY_VERIFY_WITH_TIMEOUT(!quit->busy(),15000);QCOMPARE(accepted.count(),0);QVERIFY(view.window->isVisible());QVERIFY(QFile::exists(copy));QCOMPARE(reader->noteDrafts().value("late").toString(),QString("New work after the copy started"));QVERIFY(reader->hasUnsavedChanges());QVERIFY(quit->message().contains("New changes"));QVERIFY(quit->message().contains("Earlier successful"));
    }

void ReaderChecks::quitApplicationEventsUseTheFocusedReadersOwner() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/focused-owner.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));NativeCorpus::Viewer first,focused;QVERIFY(first.window && focused.window);first.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=first.workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);reader->submit("bookmark_create",{{"page",0},{"title","Global quit"},{"yPt",20}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        auto *quit=first.workspace.quitCoordinator();qApp->installEventFilter(quit);const auto cleanup=qScopeGuard([&]{quit->cancel();qApp->removeEventFilter(quit);});focused.window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),focused.window);
        QEvent event(QEvent::Quit);QCoreApplication::sendEvent(qApp,&event);QTRY_COMPARE(quit->phase(),QString("prompt"));QCOMPARE(quit->owner(),&focused.workspace);QCOMPARE(quit->documents().size(),1);auto *dialog=focused.window->findChild<QObject *>("quitChangesConfirmation");QVERIFY(dialog);QTRY_VERIFY(dialog->property("opened").toBool());QVERIFY(clickDialogButton(focused.window,dialog,"Cancel"));QTRY_VERIFY(!quit->busy());QVERIFY(first.window->isVisible() && focused.window->isVisible());QVERIFY(reader->hasUnsavedChanges());
    }

void ReaderChecks::quitWaitsForTheLastCopyPanelBeforeWritingAnyPdf() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());NativeCorpus::Viewer view;QVERIFY(view.window);QList<ReaderController *> readers;
        for(int i=0;i<2;++i){const auto path=scratch.path()+QString("/signed-%1.pdf").arg(i);QVERIFY(QFile::copy(root+"/tests/fixtures/signed-signature.pdf",path));view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);reader->submit("bookmark_create",{{"page",0},{"title",QString("Copy %1").arg(i)},{"yPt",20}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);readers.append(reader);}
        auto *quit=view.workspace.quitCoordinator();const auto cleanup=qScopeGuard([&]{quit->cancel();});QSignalSpy copies(quit,&QuitCoordinator::copyRequested);view.workspace.requestQuit();QTRY_COMPARE(quit->phase(),QString("prompt"));quit->decide("save");QTRY_COMPARE(copies.count(),1);auto *picker=view.window->findChild<QObject *>("quitSaveCopyDialog");QVERIFY(picker);QTRY_VERIFY(picker->property("visible").toBool());
        const auto firstCopy=scratch.path()+"/copy-0.pdf";QVERIFY(picker->setProperty("currentFile",QUrl::fromLocalFile(firstCopy)));QVERIFY(QMetaObject::invokeMethod(picker,"accept"));QTRY_COMPARE(copies.count(),2);QTRY_VERIFY(picker->property("visible").toBool());QVERIFY(!QFile::exists(firstCopy));QVERIFY(QMetaObject::invokeMethod(picker,"reject"));QTRY_VERIFY(!quit->busy());QVERIFY(!QFile::exists(firstCopy));QVERIFY(view.window->isVisible());for(auto *reader:readers)QVERIFY(reader->hasUnsavedChanges());
    }

void ReaderChecks::windowCloseReviewsEachDirtyTabAndCancelKeepsTheRemainder() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto firstPath=scratch.path()+"/first.pdf",secondPath=scratch.path()+"/second.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",firstPath));QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",secondPath));
        WorkspaceController workspace;QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
        workspace.openFile(QUrl::fromLocalFile(firstPath));auto *first=workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(first->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(first->pendingCommands(),0,10000);first->submit("bookmark_create",{{"page",0},{"title","Discard first"},{"yPt",20}});QTRY_COMPARE_WITH_TIMEOUT(first->pendingCommands(),0,10000);
        workspace.openFile(QUrl::fromLocalFile(secondPath));auto *second=workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(second->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(second->pendingCommands(),0,10000);second->submit("bookmark_create",{{"page",0},{"title","Save second"},{"yPt",20}});QTRY_COMPARE_WITH_TIMEOUT(second->pendingCommands(),0,10000);
        auto *dialog=window->findChild<QObject *>("closeChangesConfirmation");QVERIFY(dialog);QPointer<ReaderController> firstClosing=first;QVERIFY(QMetaObject::invokeMethod(window,"close"));QTRY_VERIFY(dialog->property("opened").toBool());QVERIFY(clickDialogButton(window,dialog,"Discard"));QTRY_VERIFY_WITH_TIMEOUT(firstClosing.isNull(),10000);QTRY_COMPARE(workspace.tabs().size(),1);QTRY_VERIFY(dialog->property("opened").toBool());QVERIFY(QMetaObject::invokeMethod(dialog,"reject"));QVERIFY(window->isVisible());QCOMPARE(workspace.activeReader(),second);QVERIFY(second->hasUnsavedChanges());
        QPointer<ReaderController> secondClosing=second;QVERIFY(QMetaObject::invokeMethod(window,"close"));QTRY_VERIFY(dialog->property("opened").toBool());QVERIFY(clickDialogButton(window,dialog,"Save"));QTRY_VERIFY_WITH_TIMEOUT(secondClosing.isNull(),15000);QTRY_VERIFY(!window->isVisible());
        ReaderController untouched;untouched.openFile(QUrl::fromLocalFile(firstPath));QTRY_COMPARE_WITH_TIMEOUT(untouched.pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(untouched.pendingCommands(),0,10000);QVERIFY(untouched.data().value("marks").toMap().value("bookmarks").toList().isEmpty());
        ReaderController saved;saved.openFile(QUrl::fromLocalFile(secondPath));QTRY_COMPARE_WITH_TIMEOUT(saved.pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(saved.pendingCommands(),0,10000);QVERIFY(!saved.hasUnsavedChanges());QCOMPARE(saved.data().value("marks").toMap().value("bookmarks").toList().first().toMap().value("title").toString(),QString("Save second"));
    }

void ReaderChecks::externalPdfCleanReloadAndObservationKeepTheReaderIdleAndPositioned() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("external.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());QVERIFY(settleReaderViewport(window));
        auto *flow=window->findChild<QQuickItem *>("externalDocumentReload");QVERIFY(flow);flow->setEnabled(false);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"changeZoom",Q_ARG(QVariant,1.25),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,0),Q_ARG(QVariant,60)));QVERIFY(settleReaderViewport(window));QTRY_VERIFY(!readerSurfaceForTest(window)->property("positionRestoring").toBool());QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"saveReadingPosition"));const auto position=view.workspace.viewState(reader);const auto oldId=reader->data().value("document_id");
        ReaderController snapshot;QVERIFY(snapshot.openSnapshot(reader->renderSource(),QUrl::fromLocalFile(path),"Frozen original"));QTRY_VERIFY(snapshot.pageCount()==1 && !snapshot.pendingCommands());
        QSignalSpy observed(reader,&ReaderController::externalDocumentChecked),commands(reader,&ReaderController::commandsChanged);QVERIFY(reader->checkExternalDocument(true));QCOMPARE(reader->pendingCommands(),0);QTRY_COMPARE(observed.size(),1);QCOMPARE(commands.size(),0);QVERIFY(!observed.first()[0].toMap().value("changed").toBool());
        // A mutation invalidates the observation, but must release the UI's check ticket.
        QVERIFY(QMetaObject::invokeMethod(flow,"check",Q_ARG(QVariant,true)));QCOMPARE(flow->property("checkId").toDouble(),0.);
        reader->submit("bookmark_create",{{"page",0},{"title","Observation race"},{"yPt",20}});QTRY_COMPARE(reader->pendingCommands(),0);
        QTRY_COMPARE(flow->property("checkId").toDouble(),-1.);
        reader->submit("marks_undo");QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(!reader->hasUnsavedChanges());
        QFile replacement(root+"/tests/fixtures/multipage.pdf");QVERIFY(replacement.open(QIODevice::ReadOnly));const auto bytes=replacement.readAll();QSaveFile update(path);QVERIFY(update.open(QIODevice::WriteOnly));QCOMPARE(update.write(bytes),qint64(bytes.size()));QVERIFY(update.commit());flow->setEnabled(true);
        QTRY_VERIFY_WITH_TIMEOUT(reader->pageCount()==3 && reader->data().value("document_id")!=oldId && !reader->pendingCommands(),15000);QTRY_VERIFY(!flow->property("busy").toBool());QVERIFY(!reader->hasUnsavedChanges());QTRY_VERIFY(!readerSurfaceForTest(window)->property("positionRestoring").toBool());QCOMPARE(readerSurfaceForTest(window)->property("zoom").toDouble(),1.25);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"saveReadingPosition"));QVERIFY(qAbs(view.workspace.viewState(reader).value("offset").toDouble()-position.value("offset").toDouble())<2.0);
        QFile source(path);QVERIFY(source.open(QIODevice::ReadOnly));QCOMPARE(source.readAll(),bytes);
        snapshot.submit("text",{{"page",0}});QTRY_COMPARE(snapshot.pendingCommands(),0);QCOMPARE(snapshot.pageCount(),1);QVERIFY(snapshot.textPages().value("0").toMap().value("text").toString().contains("LyraReader fixture"));snapshot.closeSnapshot();
    }

void ReaderChecks::externalPdfDirtyReloadCancelsAndPreservesFailedParsingBeforeDiscard() {
        QTest::failOnWarning(QRegularExpression(QStringLiteral(".*(TypeError:|Binding loop|ReferenceError:).*")));
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("dirty.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==1 && !reader->pendingCommands());
        reader->submit("bookmark_create",{{"page",0},{"title","Opened version draft"},{"yPt",20}});QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(reader->hasUnsavedChanges());const auto id=reader->data().value("document_id");auto *flow=view.window->findChild<QObject *>("externalDocumentReload"),*dialog=view.window->findChild<QObject *>("externalDocumentChangeDialog");QVERIFY(flow && dialog);
        auto *tab = visualItem(view.window->contentItem(), "readerTab0");
        auto *menu = view.window->findChild<QObject *>("tabContextMenu");
        auto *review = view.window->findChild<QQuickItem *>("reviewExternalChange");
        QVERIFY(tab && menu && review);
        const auto openMenu = [&] {
            return QMetaObject::invokeMethod(tab, "openContext", Q_ARG(QVariant,tab->boundingRect().center()));
        };
        QVERIFY(openMenu());
        QTRY_VERIFY(menu->property("opened").toBool());
        QVERIFY(!review->isVisible());
        QTest::keyClick(view.window, Qt::Key_Escape);
        QTRY_VERIFY(!menu->property("visible").toBool());
        {QFile update(path);QVERIFY(update.open(QIODevice::WriteOnly|QIODevice::Truncate));QVERIFY(update.write("incomplete PDF")>0);}
        QTRY_VERIFY_WITH_TIMEOUT(dialog->property("opened").toBool(),10000);QVERIFY(QMetaObject::invokeMethod(dialog,"reject"));QTest::qWait(1100);QVERIFY(!dialog->property("opened").toBool());QCOMPARE(reader->data().value("document_id"),id);QVERIFY(reader->hasUnsavedChanges());
        QVERIFY(openMenu());
        QTRY_VERIFY(menu->property("opened").toBool() && review->isVisible() && review->isEnabled());
        // The command occupies no height until an external change is pending.
        // Lay out the expanded row before calculating its hit point.
        auto *list = menu->property("contentItem").value<QQuickItem *>();
        QVERIFY(list && QMetaObject::invokeMethod(list, "forceLayout"));
        QTRY_VERIFY(review->height() > 0 && review->y() > 0);
        QSignalSpy triggered(review, SIGNAL(triggered()));
        QVERIFY(triggered.isValid());
        if (qEnvironmentVariableIsSet("LYRA_READER_TOOLBAR_EVIDENCE"))
            QVERIFY(view.window->grabWindow().save(qEnvironmentVariable("LYRA_READER_TOOLBAR_EVIDENCE") + "-external-review.png"));
        QTest::mouseClick(view.window, Qt::LeftButton, Qt::NoModifier,
                          review->mapToScene(review->boundingRect().center()).toPoint());
        QCOMPARE(triggered.count(), 1);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QVERIFY(clickDialogButton(view.window,dialog,"Discard Changes and Reload"));QTRY_VERIFY_WITH_TIMEOUT(!flow->property("busy").toBool() && !reader->pendingCommands(),10000);QCOMPARE(reader->data().value("document_id"),id);QVERIFY(reader->hasUnsavedChanges());QVERIFY(readerSurfaceForTest(view.window)->property("operationStatus").toString().contains("kept"));
        QVERIFY(reader->externalChangePending());
        QFile replacement(root+"/tests/fixtures/multipage.pdf");QVERIFY(replacement.open(QIODevice::ReadOnly));const auto bytes=replacement.readAll();{QFile update(path);QVERIFY(update.open(QIODevice::WriteOnly|QIODevice::Truncate));QCOMPARE(update.write(bytes),qint64(bytes.size()));}
        QTRY_VERIFY_WITH_TIMEOUT(dialog->property("opened").toBool(),10000);QVERIFY(clickDialogButton(view.window,dialog,"Discard Changes and Reload"));QTRY_VERIFY_WITH_TIMEOUT(reader->pageCount()==3 && !reader->pendingCommands() && !flow->property("busy").toBool(),15000);QVERIFY(!reader->hasUnsavedChanges());QVERIFY(reader->data().value("marks").toMap().value("bookmarks").toList().isEmpty());
        QVERIFY(!reader->externalChangePending());
    }

void ReaderChecks::externalPdfSaveCurrentVersionCombinesFormsMarksAndPageRevisions_data() {QTest::addColumn<bool>("pages");QTest::newRow("forms-and-marks")<<false;QTest::newRow("pages-forms-and-marks")<<true;}

void ReaderChecks::externalPdfSaveCurrentVersionCombinesFormsMarksAndPageRevisions() {
        QFETCH(bool,pages);QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("filled.pdf"),copy=scratch.filePath("opened-copy.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/form-fields.pdf",path));NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==2 && !reader->pendingCommands());
        if(pages){reader->submit("page_stage",{{"operation",QVariantMap{{"InsertBlank",QVariantMap{{"index",0}}}}}});QTRY_VERIFY(reader->pageCount()==3 && !reader->pendingCommands());}
        reader->submit("bookmark_create",{{"page",pages?1:0},{"title","Opened form draft"},{"yPt",20}});reader->submit("forms");QTRY_COMPARE(reader->pendingCommands(),0);QVariantMap field;for(const auto &v:reader->data().value("forms").toMap().value("fields").toList())if(v.toMap().value("kind")=="text"){field=v.toMap();break;}QVERIFY(!field.isEmpty());QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"updateFormValue",Q_ARG(QVariant,field.value("id")),Q_ARG(QVariant,(QVariantMap{{"text","Kept opened form"}}))));
        const auto openedId=reader->data().value("document_id");QFile replacement(root+"/tests/fixtures/text-page.pdf");QVERIFY(replacement.open(QIODevice::ReadOnly));const auto bytes=replacement.readAll();{QFile update(path);QVERIFY(update.open(QIODevice::WriteOnly|QIODevice::Truncate));QCOMPARE(update.write(bytes),qint64(bytes.size()));}
        auto *dialog=view.window->findChild<QObject *>("externalDocumentChangeDialog"),*save=view.window->findChild<QObject *>("documentSaveDialog");QVERIFY(dialog && save);QTRY_VERIFY_WITH_TIMEOUT(dialog->property("opened").toBool(),10000);QVERIFY(clickDialogButton(view.window,dialog,"Save Current Version As…"));QTRY_VERIFY_WITH_TIMEOUT(save->property("visible").toBool(),10000);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"exportTo",Q_ARG(QVariant,QUrl::fromLocalFile(copy))));QVERIFY(QMetaObject::invokeMethod(save,"reject"));QTRY_VERIFY_WITH_TIMEOUT(reader->pageCount()==1 && reader->data().value("document_id")!=openedId && !reader->pendingCommands(),15000);QVERIFY(!reader->hasUnsavedChanges());
        ReaderController copied;copied.openFile(QUrl::fromLocalFile(copy));QTRY_VERIFY(copied.pageCount()==(pages?3:2) && !copied.pendingCommands());copied.submit("forms");QTRY_COMPARE(copied.pendingCommands(),0);bool found=false;for(const auto &v:copied.data().value("forms").toMap().value("fields").toList())found|=v.toMap().value("value")=="Kept opened form";QVERIFY(found);QCOMPARE(copied.data().value("marks").toMap().value("bookmarks").toList().first().toMap().value("title").toString(),QString("Opened form draft"));QFile source(path);QVERIFY(source.open(QIODevice::ReadOnly));QCOMPARE(source.readAll(),bytes);
    }

void ReaderChecks::externalPdfSaveDialogCancellationAndLateFormInputKeepTheOpenedVersion() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("late.pdf"),copy=scratch.filePath("old-copy.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/form-fields.pdf",path));NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==2 && !reader->pendingCommands());reader->submit("forms");QTRY_COMPARE(reader->pendingCommands(),0);
        QVariantMap field;for(const auto &v:reader->data().value("forms").toMap().value("fields").toList())if(v.toMap().value("kind")=="text"){field=v.toMap();break;}QVERIFY(!field.isEmpty());const auto setText=[&](const QString &text){return QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"updateFormValue",Q_ARG(QVariant,field.value("id")),Q_ARG(QVariant,(QVariantMap{{"text",text}})));};QVERIFY(setText("Reviewed value"));const auto oldId=reader->data().value("document_id");
        QFile replacement(root+"/tests/fixtures/text-page.pdf");QVERIFY(replacement.open(QIODevice::ReadOnly));const auto bytes=replacement.readAll();{QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly|QIODevice::Truncate));QCOMPARE(file.write(bytes),qint64(bytes.size()));}
        auto *flow=view.window->findChild<QObject *>("externalDocumentReload"),*dialog=view.window->findChild<QObject *>("externalDocumentChangeDialog"),*save=view.window->findChild<QObject *>("documentSaveDialog");QVERIFY(flow && dialog && save);
        QTRY_VERIFY(dialog->property("opened").toBool());QVERIFY(clickDialogButton(view.window,dialog,"Save Current Version As…"));QTRY_VERIFY(save->property("visible").toBool());QVERIFY(QMetaObject::invokeMethod(save,"reject"));QCOMPARE(reader->data().value("document_id"),oldId);QVERIFY(reader->hasEditDrafts());QVERIFY(!QFileInfo::exists(copy));
        QVERIFY(QMetaObject::invokeMethod(flow,"check",Q_ARG(QVariant,true)));QTRY_VERIFY(dialog->property("opened").toBool());QVERIFY(clickDialogButton(view.window,dialog,"Save Current Version As…"));QTRY_VERIFY(save->property("visible").toBool());
        bool changed=false;const auto connection=connect(reader,&ReaderController::commandsChanged,view.window,[&]{if(!changed && reader->pendingCommands() && flow->property("phase")=="copy"){changed=true;QVERIFY(setText("Newer unreviewed value"));}});
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"exportTo",Q_ARG(QVariant,QUrl::fromLocalFile(copy))));QVERIFY(QMetaObject::invokeMethod(save,"reject"));QTRY_VERIFY(changed && !reader->pendingCommands() && flow->property("phase").toString().isEmpty());disconnect(connection);QCOMPARE(reader->pageCount(),2);QCOMPARE(reader->data().value("document_id"),oldId);QVERIFY(reader->hasEditDrafts());QVERIFY(readerSurfaceForTest(view.window)->property("operationStatus").toString().contains("newer edits"));
        ReaderController copied;copied.openFile(QUrl::fromLocalFile(copy));QTRY_VERIFY(copied.pageCount()==2 && !copied.pendingCommands());copied.submit("forms");QTRY_COMPARE(copied.pendingCommands(),0);bool reviewed=false;for(const auto &v:copied.data().value("forms").toMap().value("fields").toList())reviewed|=v.toMap().value("value")=="Reviewed value";QVERIFY(reviewed);
        view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/multipage.pdf"));QTRY_VERIFY(view.workspace.activeReader()!=reader && !view.workspace.activeReader()->pendingCommands());QVERIFY(QMetaObject::invokeMethod(flow,"check",Q_ARG(QVariant,true)));QTRY_VERIFY(!view.workspace.activeReader()->pendingCommands());QCOMPARE(reader->data().value("document_id"),oldId);QVERIFY(reader->hasEditDrafts());
    }

void ReaderChecks::unifiedSaveCombinesTheActiveRevisionAndDraftsAndReopensRenderedContent() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/save.pdf",copy=scratch.path()+"/copy.pdf";
        QVERIFY(QFile::copy(root+"/tests/fixtures/form-fields.pdf",path));QFile source(path);QVERIFY(source.open(QIODevice::ReadOnly));const auto original=source.readAll();source.close();
        WorkspaceController workspace;auto *reader=workspace.activeReader();QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);
        engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",reader);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
        reader->openFile(QUrl::fromLocalFile(path));QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),2,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        reader->submit("page_stage",{{"operation",QVariantMap{{"InsertBlank",QVariantMap{{"index",0}}}}}});QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),3,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        reader->submit("mark_create",{{"entry",QVariantMap{{"kind","square"},{"version",1},{"page",1},{"rect",QVariantMap{{"x",20},{"y",50},{"width",80},{"height",40}}},{"strokeWidth",2},{"color","#E8BC5580"},{"note","Unified shape"}}}});
        reader->submit("bookmark_create",{{"page",1},{"title","Unified bookmark"},{"yPt",20}});reader->submit("forms");QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));
        QVariantMap field;for(const auto &entry:reader->data().value("forms").toMap().value("fields").toList())if(entry.toMap().value("kind")==QString("text")){field=entry.toMap();break;}QVERIFY(!field.isEmpty());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"updateFormValue",Q_ARG(QVariant,field.value("id")),Q_ARG(QVariant,(QVariantMap{{"text","Unified Qt form"}}))));
        const auto drafts=reader->editDrafts().value("forms").toMap();QVariantList forms;for(const auto &entry:drafts)forms.append(entry);
        readerSurfaceForTest(window)->setProperty("exportContext",QVariantMap{{"reader",QVariant::fromValue(reader)},{"revision",reader->data().value("document_revision")},{"kind","document"},{"forms",forms}});
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"exportTo",Q_ARG(QVariant,QUrl::fromLocalFile(copy))));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));QVERIFY(reader->hasEditDrafts());
        ReaderController copied;copied.openFile(QUrl::fromLocalFile(copy));QTRY_COMPARE_WITH_TIMEOUT(copied.pageCount(),3,10000);QTRY_COMPARE_WITH_TIMEOUT(copied.pendingCommands(),0,10000);QCOMPARE(copied.data().value("annotations").toList().size(),1);
        QVERIFY(source.open(QIODevice::ReadOnly));QCOMPARE(source.readAll(),original);source.close();
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,1),Q_ARG(QVariant,120)));QTRY_COMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),1);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QTRY_VERIFY(!readerSurfaceForTest(window)->property("positionRestoring").toBool());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"saveReadingPosition"));const auto beforeSave=workspace.viewState(reader);
        auto *action=window->findChild<QObject *>("saveDocumentAction");QVERIFY(action);QTRY_VERIFY(action->property("enabled").toBool());QVERIFY(QMetaObject::invokeMethod(action,"trigger"));
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);QTRY_VERIFY(reader->editDrafts().isEmpty());QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));
        QVERIFY(!reader->data().value("marks").toMap().value("page_session_active").toBool());QCOMPARE(reader->pageCount(),3);QTRY_COMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),1);
        QTRY_VERIFY(!readerSurfaceForTest(window)->property("positionRestoring").toBool());QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"saveReadingPosition"));
        QVERIFY(qAbs(workspace.viewState(reader).value("offset").toDouble()-beforeSave.value("offset").toDouble())<2.0);
        reader->submit("annotations");reader->submit("forms");QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QCOMPARE(reader->data().value("annotations").toList().size(),1);
        bool filled=false;for(const auto &entry:reader->data().value("forms").toMap().value("fields").toList())filled|=entry.toMap().value("value")==QString("Unified Qt form");QVERIFY(filled);
        const auto result=reader->data().value("marks").toMap();QVERIFY(result.value("annotations").toList().isEmpty());QCOMPARE(result.value("bookmarks").toList().first().toMap().value("page").toInt(),1);
        reader->openFile(QUrl::fromLocalFile(root+"/tests/fixtures/xfa-refusal.pdf"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QTRY_VERIFY(reader->pageCount()>0);
        QVERIFY(reader->data().value("xfa_status").toMap().value("is_xfa").toBool());QVERIFY(!action->property("enabled").toBool());
        auto *saveAs=window->findChild<QObject *>("saveDocumentAsAction");QVERIFY(saveAs);QVERIFY(!saveAs->property("enabled").toBool());
    }

void ReaderChecks::recoveredPageSessionsRestoreLocationAndDiscardBeforeTabClosure() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/recovery.pdf";
        QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",path));
        QFile original(path);QVERIFY(original.open(QIODevice::ReadOnly));const auto bytes=original.readAll();original.close();
        {
            ReaderController interrupted;interrupted.openFile(QUrl::fromLocalFile(path));QTRY_COMPARE_WITH_TIMEOUT(interrupted.pageCount(),3,10000);QTRY_COMPARE_WITH_TIMEOUT(interrupted.pendingCommands(),0,10000);
            interrupted.submit("page_stage",{{"operation",QVariantMap{{"Move",QVariantMap{{"pages",QVariantList{2}},{"destination",0}}}}},{"current_page",2},{"selected_pages",QVariantList{0,2}}});
            QTRY_COMPARE_WITH_TIMEOUT(interrupted.pendingCommands(),0,10000);QVERIFY2(interrupted.error().isEmpty(),qPrintable(interrupted.error()));
            interrupted.submit("page_stage",{{"operation",QVariantMap{{"Delete",QVariantMap{{"pages",QVariantList{1}}}}}},{"current_page",1},{"selected_pages",QVariantList{1,2}}});
            QTRY_COMPARE_WITH_TIMEOUT(interrupted.pendingCommands(),0,10000);QCOMPARE(interrupted.pageCount(),2);
        }
        WorkspaceController workspace;QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);
        engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);workspace.openFile(QUrl::fromLocalFile(path));auto *reader=workspace.activeReader();
        QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),2,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));
        QTRY_VERIFY(!readerSurfaceForTest(window)->property("positionRestoring").toBool());QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),1);
        QVERIFY(reader->data().value("marks").toMap().value("can_page_undo").toBool());
        reader->submit("page_undo");QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QCOMPARE(reader->pageCount(),3);
        QTRY_COMPARE(readerSurfaceForTest(window)->property("selectedPages").toList(),QVariantList({1,2}));
        // Even a session whose undo reaches the original must be retired on explicit discard.
        reader->submit("page_undo");QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(!reader->data().value("marks").toMap().value("page_pending").toBool());
        QVERIFY(reader->data().value("marks").toMap().value("page_session_active").toBool());
        reader->setEditDraft("forms",QVariantMap{{"dummy",true}});
        QPointer<ReaderController> closing=reader;
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"discardAndClose",Q_ARG(QVariant,0)));
        QTRY_VERIFY_WITH_TIMEOUT(closing.isNull(),10000);
        workspace.openFile(QUrl::fromLocalFile(path));reader=workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),3,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(!reader->data().value("marks").toMap().value("page_session_active").toBool());
        QVERIFY(reader->data().value("recovery").toMap().isEmpty());
        QVERIFY(original.open(QIODevice::ReadOnly));QCOMPARE(original.readAll(),bytes);
    }

void ReaderChecks::tabsRetainDocumentsAndSharedSearchAndMarksWork() {
        QTemporaryDir scratch;
        QVERIFY(scratch.isValid());
        const auto firstPath=scratch.path()+"/first.pdf",secondPath=scratch.path()+"/second.pdf";
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",firstPath));
        QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",secondPath));
        WorkspaceController workspace;
        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("lyrapreview"),new NativeImageProvider);
        engine.rootContext()->setContextProperty("workspace",&workspace);
        engine.rootContext()->setContextProperty("reader",workspace.activeReader());
        engine.load(QUrl("qrc:/qml/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        workspace.openFile(QUrl::fromLocalFile(firstPath));
        auto *first=workspace.activeReader();
        QTRY_COMPARE_WITH_TIMEOUT(first->pageCount(),1,10000);
        QTRY_VERIFY_WITH_TIMEOUT(first->data().contains("marks"),10000);
        const auto textRequest=first->submit("text",{{"page",0}});
        Q_UNUSED(textRequest);
        QTRY_VERIFY_WITH_TIMEOUT(first->textPages().contains("0"),10000);
        QSignalSpy reopened(first,&ReaderController::openFinished);
        workspace.openFile(QUrl::fromLocalFile(secondPath));
        auto *second=workspace.activeReader();
        QVERIFY(second!=first);
        QTRY_VERIFY_WITH_TIMEOUT(second->pageCount()>1,10000);
        workspace.selectTab(0);
        QCOMPARE(workspace.activeReader(),first);
        QCOMPARE(reopened.count(),0);
        QVERIFY(readerSurfaceForTest(window)->setProperty("searchQuery",QString("LyraReader")));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"runSearch"));
        QTRY_VERIFY_WITH_TIMEOUT(!readerSurfaceForTest(window)->property("searchResults").toList().isEmpty(),10000);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"addBookmark"));
        QTRY_COMPARE_WITH_TIMEOUT(first->data().value("marks").toMap().value("bookmarks").toList().size(),1,10000);
        readerSurfaceForTest(window)->setProperty("selection",QVariantMap{{"page",0},{"start",0},{"end",3}});
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"markSelection",Q_ARG(QVariant,"highlight")));
        QTRY_COMPARE_WITH_TIMEOUT(first->data().value("marks").toMap().value("annotations").toList().size(),1,10000);
        const auto other=second->data().value("marks").toMap().value("annotations").toList();
        QVERIFY(other.isEmpty());
        first->submit("marks_undo");
        QTRY_COMPARE_WITH_TIMEOUT(first->data().value("marks").toMap().value("annotations").toList().size(),0,10000);
        first->submit("marks_redo");
        QTRY_COMPARE_WITH_TIMEOUT(first->data().value("marks").toMap().value("annotations").toList().size(),1,10000);
        const auto note=first->data().value("marks").toMap().value("annotations").toList().first();
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"selectAnnotation",Q_ARG(QVariant,note),Q_ARG(QVariant,true)));
        auto *editor=window->findChild<QObject *>("annotationEditor");
        auto *noteField=window->findChild<QObject *>("annotationNoteText");
        QVERIFY(editor);QVERIFY(noteField);
        QTRY_VERIFY(editor->property("opened").toBool());
        QVERIFY(noteField->setProperty("text",QString("Saved while switching tabs 中文")));
        QVERIFY(!first->noteDrafts().isEmpty());
        workspace.selectTab(1); // Flush before the debounce timer fires.
        QTRY_COMPARE_WITH_TIMEOUT(first->pendingCommands(),0,10000);
        QVERIFY(first->noteDrafts().isEmpty());
        QCOMPARE(first->data().value("marks").toMap().value("annotations").toList().first().toMap().value("note").toString(),QString("Saved while switching tabs 中文"));
        readerSurfaceForTest(window)->setProperty("overviewVisible",true);
        const QVariant operation=QVariantMap{{"Delete",QVariantMap{{"pages",QVariantList{1}}}}};
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"pageOperation",Q_ARG(QVariant,operation)));
        QTRY_COMPARE_WITH_TIMEOUT(second->pageCount(),2,10000);
        QVERIFY(second->data().value("marks").toMap().value("page_pending").toBool());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"undo"));
        QTRY_COMPARE_WITH_TIMEOUT(second->pageCount(),3,10000);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"redo"));
        QTRY_COMPARE_WITH_TIMEOUT(second->pageCount(),2,10000);
        QTRY_COMPARE_WITH_TIMEOUT(second->pendingCommands(),0,10000);
        workspace.closeTab(1);
        QCOMPARE(workspace.tabs().size(),2);
        auto *closeDialog=window->findChild<QObject *>("closeChangesConfirmation");
        QVERIFY(closeDialog);
        QTRY_VERIFY(closeDialog->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(closeDialog,"reject"));
        second->submit("page_discard");
        QTRY_COMPARE_WITH_TIMEOUT(second->pageCount(),3,10000);
        QTRY_COMPARE_WITH_TIMEOUT(second->pendingCommands(),0,10000);
        // Two edits can complete on the worker before the GUI receives the first result.
        second->submit("page_stage",{{"operation",operation}});
        second->submit("page_undo");
        QTRY_COMPARE_WITH_TIMEOUT(second->pendingCommands(),0,10000);
        QCOMPARE(second->pageCount(),3);
        QVERIFY(!second->data().value("marks").toMap().value("page_pending").toBool());
        workspace.closeTab(1);
        QCOMPARE(workspace.tabs().size(),1);
    }
