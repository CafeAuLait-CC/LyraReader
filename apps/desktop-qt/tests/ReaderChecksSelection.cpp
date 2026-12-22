#include <QClipboard>
#include <QMimeData>
#include "ReaderChecks.h"
#include "ReaderChecksSupport.h"
#include "SelectionGrabber.h"

namespace {
QVariantMap selectionObject(const QVariant &value) {
    return value.metaType().id()==qMetaTypeId<QJSValue>() ? value.value<QJSValue>().toVariant().toMap() : value.toMap();
}
}

void ReaderChecks::wordSelectionAndCursorRespectMargins() {
    ReadingPreferenceGuard preferences;
    QTemporaryDir scratch;
    const auto path=scratch.filePath("words.pdf");
    QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
    NativeCorpus::Viewer view;
    auto *window=view.window;
    QVERIFY(window);
    window->resize(1080,880);
    window->requestActivate();
    view.workspace.openFile(QUrl::fromLocalFile(path));
    auto *reader=view.workspace.activeReader();
    QTRY_VERIFY(reader->pageCount() && !reader->loading() && !reader->pendingCommands());
    QVERIFY(settleReaderViewport(window));
    auto *pane=readerSurfaceForTest(window);
    auto *sheet=visualItem(window->contentItem(),"pdfPage0");
    QVERIFY(sheet);
    auto *pointer=visualItem(sheet->parentItem(),"pdfPointer");
    QVERIFY(pointer);
    QTRY_VERIFY(reader->textPages().contains("0"));
    const auto page=reader->textPages().value("0").toMap();
    QVERIFY(!page.value("cursor_runs").toList().isEmpty());
    const auto chars=page.value("chars").toList();
    const auto first=std::find_if(chars.cbegin(),chars.cend(),[](const QVariant &v){return v.toMap().value("unicode").toInt()=='q';});
    QVERIFY(first!=chars.cend());
    const auto c=first->toMap();
    const auto z=pane->property("zoom").toDouble();
    const auto x=c.value("x_pt").toDouble()+c.value("width_pt").toDouble()/2;
    const auto y=c.value("y_pt").toDouble()+c.value("height_pt").toDouble()/2;
    const auto word=pointer->mapToScene({x*z,y*z}).toPoint();
    const auto margin=pointer->mapToScene({5*z,y*z}).toPoint();
    QTest::mouseMove(window,word);
    QTRY_COMPARE(pointer->property("cursorShape").toInt(),int(Qt::IBeamCursor));
    QTest::mouseDClick(window,Qt::LeftButton,Qt::NoModifier,word);
    const auto selection=[&]{return selectionObject(pane->property("selection"));};
    QTRY_COMPARE(selection().value("start").toInt(),int(first-chars.cbegin()));
    QCOMPARE(selection().value("end").toInt(),int(first-chars.cbegin())+4);
    // Exercise the page grab directly, before any popup can own the pointer.
    const auto expected=selection();
    QTest::mouseMove(window,margin);
    QTRY_COMPARE(pointer->property("cursorShape").toInt(),int(Qt::ArrowCursor));
    QTest::mouseDClick(window,Qt::LeftButton,Qt::NoModifier,margin);
    QTRY_VERIFY(selection().isEmpty());
    QTest::mouseDClick(window,Qt::LeftButton,Qt::NoModifier,word);
    QTRY_COMPARE(selection(),expected);
    auto *menu=window->findChild<QObject *>("selectionContextMenu");
    auto *copy=window->findChild<QQuickItem *>("copySelectionAction");
    auto *bookmark=window->findChild<QQuickItem *>("bookmarkHereAction");
    QVERIFY(menu && copy && bookmark);
    QTest::mouseClick(window,Qt::RightButton,Qt::NoModifier,word);
    QTRY_VERIFY(menu->property("visible").toBool());
    QTRY_VERIFY(copy->isVisible());
    QVERIFY(!bookmark->isVisible());
    // Filtering out page commands must not leave their ListView spacing
    // above the first selection action.
    auto *list = menu->property("contentItem").value<QQuickItem *>();
    QVERIFY(list);
    QTRY_VERIFY_WITH_TIMEOUT(menu->property("opened").toBool() && list->height() > 0
                             && qAbs(copy->mapToItem(list, QPointF()).y()) < 2, 1500);
    QVERIFY(QMetaObject::invokeMethod(menu,"close"));
    QTRY_VERIFY(!menu->property("visible").toBool());
    QTest::mouseClick(window,Qt::RightButton,Qt::NoModifier,margin);
    QTRY_VERIFY(menu->property("visible").toBool());
    QTRY_VERIFY(bookmark->isVisible());
    QVERIFY(!copy->isVisible());
    auto *rotate = window->findChild<QQuickItem *>("rotatePageHereClockwise");
    auto *extract = window->findChild<QQuickItem *>("extractPageHereAction");
    QVERIFY(rotate && extract);
    QTRY_VERIFY(rotate->isVisible() && extract->isVisible() && rotate->y() < extract->y());
    if (qEnvironmentVariableIsSet("LYRA_READER_QT_UI_CAPTURE")) {
        QTest::qWait(80);
        QVERIFY(window->grabWindow().save(qEnvironmentVariable("LYRA_READER_QT_UI_CAPTURE")+"/paper-menu.png"));
    }
    QTest::keyClick(window, Qt::Key_Escape);
    QTRY_VERIFY(!menu->property("visible").toBool());
    QTRY_VERIFY(pointer->hasActiveFocus());
    QTest::keyClick(window, Qt::Key_F10, Qt::ShiftModifier);
    QTRY_VERIFY(menu->property("visible").toBool());
    QTRY_VERIFY(copy->isVisible());
    QVERIFY(!rotate->isVisible());
    QVERIFY(QMetaObject::invokeMethod(menu,"close"));
    QTRY_VERIFY(!menu->property("visible").toBool());
    auto *canvas=visualItem(window->contentItem(),"documentCanvas");
    QVERIFY(canvas);
    const auto gutter=canvas->mapToScene(QPointF(2,canvas->height()/2)).toPoint();
    QVERIFY(gutter.x()<sheet->mapToScene(QPointF()).x());
    QTest::mouseClick(window,Qt::RightButton,Qt::NoModifier,gutter);
    QTRY_VERIFY(menu->property("visible").toBool());
    QVERIFY(!bookmark->isVisible() && !rotate->isVisible() && !extract->isVisible());
    QTRY_COMPARE(menu->property("currentIndex").toInt() >= 0, true);
    QTest::keyClick(window,Qt::Key_Escape);
    QTRY_VERIFY(!menu->property("visible").toBool());
    QCOMPARE(selection(),expected);
    const auto range=selection();
    QTest::mouseClick(window,Qt::RightButton,Qt::NoModifier,word);
    auto *add=window->findChild<QQuickItem *>("addSelectionNoteAction");
    QVERIFY(add);
    QTRY_VERIFY(add->isVisible() && add->isEnabled());
    QVERIFY(QMetaObject::invokeMethod(add,"click"));
    auto *paper=window->findChild<QObject *>("annotationNotePaperController");
    QVERIFY(paper);
    QTRY_VERIFY(paper->property("editing").toBool());
    const auto id=paper->property("sourceId").toString();
    QVERIFY(!id.isEmpty());
    QVERIFY(QMetaObject::invokeMethod(paper,"finishEditing",Q_ARG(QVariant,false)));
    QTRY_VERIFY(!paper->property("editing").toBool() && !reader->pendingCommands());
    QVERIFY(pane->setProperty("selection",range));
    QVERIFY(QMetaObject::invokeMethod(pane,"addSelectionNote"));
    QTRY_VERIFY(paper->property("editing").toBool());
    QCOMPARE(paper->property("sourceId").toString(),id);
    QCOMPARE(reader->data().value("marks").toMap().value("annotations").toList().size(),1);
}

void ReaderChecks::pageContextActionsUseCommandIcons() {
    NativeCorpus::Viewer view;
    QVERIFY(view.window);
    auto *menu = view.window->findChild<QObject *>("selectionContextMenu");
    QVERIFY(menu);
    QSet<QString> symbols;
    for (int i = 0; i < menu->property("count").toInt(); ++i) {
        QQmlExpression row(QQmlEngine::contextForObject(menu), menu, QString("itemAt(%1)").arg(i));
        auto *action = row.evaluate().value<QObject *>();
        QVERIFY(action);
        if (!action->property("text").isValid()) continue;
        const auto icon = QQmlProperty(action, "icon.source").read().toUrl();
        QVERIFY2(icon.scheme() == "qrc" && icon.fileName() != "document.svg",
                 qPrintable(action->property("text").toString()));
        QVERIFY2(QFile::exists(":" + icon.path()), qPrintable(icon.path()));
        QCOMPARE(QQmlProperty(action, "icon.width").read().toInt(), 14);
        symbols.insert(icon.fileName());
    }
    for (const auto *name : {"copy", "paste", "search", "underline", "link", "rotate", "rotate-right"})
        QVERIFY2(symbols.contains(QString(name) + ".svg"), name);
}

void ReaderChecks::annotationClipboardPastesIndependentObjects() {
    ReadingPreferenceGuard preferences;
    QTemporaryDir scratch;
    const auto path=scratch.filePath("objects.pdf");
    QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",path));
    NativeCorpus::Viewer view;
    auto *window=view.window;
    QVERIFY(window);
    view.workspace.openFile(QUrl::fromLocalFile(path));
    auto *reader=view.workspace.activeReader();
    QTRY_VERIFY(reader->pageCount()==3 && !reader->pendingCommands());
    QVERIFY(settleReaderViewport(window));
    auto *pane=readerSurfaceForTest(window);
    // The context target wins over an unrelated thumbnail selection.
    QVERIFY(pane->setProperty("selectedPages",QVariantList{0,2}));
    auto *pointer=visualItem(window->contentItem(),"pdfPointer");
    QVERIFY(pointer);
    QTest::mouseClick(window,Qt::RightButton,Qt::NoModifier,pointer->mapToScene({10,60}).toPoint());
    auto *extract=window->findChild<QQuickItem *>("extractPageHereAction");
    auto *save=window->findChild<QObject *>("documentSaveDialog");
    QVERIFY(extract && save);
    QTRY_VERIFY(extract->isVisible() && extract->isEnabled());
    QVERIFY(QMetaObject::invokeMethod(extract,"click"));
    QTRY_VERIFY(save->property("visible").toBool());
    QCOMPARE(pane->property("exportKind").toString(),QString("extract"));
    const auto output=scratch.filePath("extracted.pdf");
    QVERIFY(QMetaObject::invokeMethod(pane,"exportTo",Q_ARG(QVariant,QUrl::fromLocalFile(output))));
    QVERIFY(QMetaObject::invokeMethod(save,"close"));
    QTRY_VERIFY(!reader->pendingCommands() && QFileInfo::exists(output));
    ReaderController check;
    check.openFile(QUrl::fromLocalFile(output));
    QTRY_COMPARE(check.pageCount(),1);
    QCOMPARE(pane->property("selectedPages").toList().size(),2);
    const QVariantMap bounds{{"x",42},{"y",30},{"width",100},{"height",40}};
    reader->submit("mark_create",{{"entry",QVariantMap{{"kind","square"},{"version",1},{"page",0},{"rect",bounds},{"strokeWidth",2},{"note","Original"},{"color","#000000ff"}}}});
    auto entries=[&]{return reader->data().value("marks").toMap().value("annotations").toList();};
    QTRY_COMPARE(entries().size(),1);
    const auto source=entries().first().toMap();
    QVERIFY(QMetaObject::invokeMethod(pane,"copyObject",Q_ARG(QVariant,source)));
    QTRY_VERIFY(!view.workspace.annotationObject().isEmpty());
    QVERIFY(!view.workspace.annotationObject().contains("id"));
    QVERIFY(!view.workspace.annotationObject().contains("fileIdentity"));
    QVERIFY(!QGuiApplication::clipboard()->mimeData()->hasText());
    const QVariantMap point{{"page",1},{"x",160},{"y",120}};
    QVERIFY(QMetaObject::invokeMethod(pane,"pasteObject",Q_ARG(QVariant,point),Q_ARG(QVariant,false)));
    QTRY_COMPARE(entries().size(),2);
    const auto copy=entries().last().toMap();
    QCOMPARE(copy.value("page").toInt(),1);
    QVERIFY(copy.value("id")!=source.value("id"));
    QCOMPARE(copy.value("rect").toMap().value("x").toInt(),110);
    QCOMPARE(copy.value("note").toString(),"Original");
    QVERIFY(QMetaObject::invokeMethod(pane,"pasteObject",Q_ARG(QVariant,point),Q_ARG(QVariant,true)));
    QTRY_COMPARE(entries().size(),3);
    QCOMPARE(entries().last().toMap().value("rect").toMap().value("x").toInt(),122);
    reader->submit("marks_undo");
    QTRY_COMPARE(entries().size(),2);
    QCOMPARE(entries().first().toMap(),source);
    view.workspace.copyText("other clipboard owner");
    QVERIFY(view.workspace.annotationObject().isEmpty());
}

void ReaderChecks::documentSelectionsKeepSharedCopyGeometryAndCancelLatestWork() {
    ReadingPreferenceGuard preferences;QTemporaryDir scratch;QVERIFY(scratch.isValid());
    const auto path=scratch.filePath("multi-selection.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",path));
    NativeCorpus::Viewer view;QVERIFY(view.window);readerSurfaceForTest(view.window)->setProperty("reduceMotion",true);
    view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
    QTRY_VERIFY(reader->pageCount()==3 && !reader->loading() && !reader->pendingCommands());
    reader->requestText(2);QTRY_VERIFY(reader->textPages().contains("2"));
    const int end=reader->textPages().value("2").toMap().value("chars").toList().size()-1;QVERIFY(end>=0);
    const QVariantMap range{{"page",0},{"start",0},{"end",end},{"anchorPage",0},{"anchorIndex",0},{"endPage",2},{"endIndex",end}};
    QVERIFY(readerSurfaceForTest(view.window)->setProperty("selection",range));
    QTRY_VERIFY(!reader->documentSelection().value("pending").toBool());
    const auto state=reader->documentSelection();QVERIFY2(state.value("error").toString().isEmpty(),qPrintable(state.value("error").toString()));
    const auto selection=state.value("selection").toMap();QVERIFY(selection.value("text_complete").toBool());
    QCOMPARE(selection.value("fragments").toList().size(),3);QCOMPARE(state.value("geometry").toList().size(),3);
    const auto text=selection.value("text").toString();QVERIFY(!text.isEmpty());
    QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"copySelection"));QCOMPARE(QGuiApplication::clipboard()->text(),text);
    const QVariantMap reversed{{"page",2},{"start",end},{"end",0},{"anchorPage",2},{"anchorIndex",end},{"endPage",0},{"endIndex",0}};
    QVERIFY(readerSurfaceForTest(view.window)->setProperty("selection",reversed));
    QTRY_VERIFY(!reader->documentSelection().value("pending").toBool());
    QCOMPARE(reader->documentSelection().value("selection").toMap().value("text").toString(),text);
    QCOMPARE(reader->documentSelection().value("geometry"),state.value("geometry"));
    QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"addSelectionNote"));
    auto *paper=view.window->findChild<QObject *>("annotationNotePaperController");
    QVERIFY(paper);
    QTRY_VERIFY(paper->property("editing").toBool());
    QCOMPARE(selectionObject(paper->property("entry")).value("page").toInt(),2);
    QVERIFY(QMetaObject::invokeMethod(paper,"finishEditing",Q_ARG(QVariant,false)));
    QTRY_VERIFY(!paper->property("editing").toBool() && !reader->pendingCommands());
    reader->requestDocumentSelection(0,0,2,12);reader->requestDocumentSelection(1,0,2,8);reader->clearDocumentSelection();
    QTest::qWait(80);QVERIFY(reader->documentSelection().isEmpty());
    reader->requestDocumentSelection(0,0,2,10);reader->openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));
    QTRY_VERIFY(reader->pageCount()==1 && !reader->loading());QTest::qWait(80);QVERIFY(reader->documentSelection().isEmpty());
}

void ReaderChecks::documentSelectionPointerKeepsItsGrabAcrossPagesAndVirtualRows() {
    QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign|Cannot assign).*"));
    for(bool focusCase:{false,true}) {
    qInfo()<<"Document selection focus/retained-overview case:"<<focusCase;
    ReadingPreferenceGuard preferences;QTemporaryDir scratch;QVERIFY(scratch.isValid());
    const auto path=scratch.filePath("pointer-selection.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",path));
    NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);window->resize(1000,900);
    readerSurfaceForTest(window)->setProperty("reduceMotion",true);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
    QTRY_VERIFY(reader->pageCount()==3 && !reader->loading() && !reader->pendingCommands());
    QTRY_VERIFY(!readerSurfaceForTest(window)->property("positionRestoring").toBool());
    if(focusCase) {
        readerSurfaceForTest(window)->setProperty("overviewVisible",true);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setFocusReadingMode",Q_ARG(QVariant,true)));
        QTRY_VERIFY(readerSurfaceForTest(window)->property("focusReadingMode").toBool());
        QVERIFY(readerSurfaceForTest(window)->property("overviewVisible").toBool());
        QVERIFY(!readerSurfaceForTest(window)->property("effectiveOverviewVisible").toBool());
    }
    QVERIFY(settleReaderViewport(window));
    readerSurfaceForTest(window)->setProperty("fitting",false);readerSurfaceForTest(window)->setProperty("zoom",.35);
    QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,0),Q_ARG(QVariant,0)));
    reader->requestText(0);reader->requestText(1);QTRY_VERIFY(reader->textPages().contains("0") && reader->textPages().contains("1"));
    auto point=[&](int page) {
        auto *sheet=visualItem(window->contentItem(),"pdfPage"+QString::number(page));
        if(!sheet)return QPoint(-1,-1);
        const auto chars=reader->textPages().value(QString::number(page)).toMap().value("chars").toList();
        for(const auto &value:chars) {
            const auto c=value.toMap();const auto width=c.value("width_pt").toDouble(),height=c.value("height_pt").toDouble();
            if(width>1 && height>1)return sheet->mapToScene(QPointF((c.value("x_pt").toDouble()+width/2)*readerSurfaceForTest(window)->property("zoom").toDouble(),
                (c.value("y_pt").toDouble()+height/2)*readerSurfaceForTest(window)->property("zoom").toDouble())).toPoint();
        }
        return QPoint(-1,-1);
    };
    QTRY_VERIFY(point(0).x()>0 && point(1).y()>point(0).y());
    auto *grab=window->findChild<SelectionGrabber *>("documentSelectionPointer");QVERIFY(grab);
    const auto first=point(0),second=point(1);
    QSignalSpy movedEvents(grab,SIGNAL(pointerMoved(QPointF))),releasedEvents(grab,SIGNAL(pointerReleased(QPointF)));
    QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,first);QTRY_VERIFY(grab->pressed());
    QTest::mouseMove(window,second,20);QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,second);
    QVERIFY(!movedEvents.isEmpty());QCOMPARE(releasedEvents.size(),1);
    QTRY_COMPARE(selectionObject(readerSurfaceForTest(window)->property("selection")).value("endPage").toInt(),1);
    QTRY_VERIFY(!reader->documentSelection().value("pending").toBool());QVERIFY(!grab->pressed());
    const auto forward=reader->documentSelection().value("selection").toMap().value("text").toString();QVERIFY(!forward.isEmpty());
    QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,second);QTRY_VERIFY(grab->pressed());
    QTest::mouseMove(window,first,20);QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,first);
    QTRY_COMPARE(selectionObject(readerSurfaceForTest(window)->property("selection")).value("endPage").toInt(),0);
    QTRY_VERIFY(!reader->documentSelection().value("pending").toBool());
    QCOMPARE(reader->documentSelection().value("selection").toMap().value("text").toString(),forward);
    QTest::keyClick(window,Qt::Key_Escape);
    if(focusCase) {
        QVERIFY(!readerSurfaceForTest(window)->property("focusReadingMode").toBool());
        QVERIFY(!reader->documentSelection().isEmpty());
        QVERIFY(!readerSurfaceForTest(window)->property("readingTextInputActive").toBool());
        // The retained Overview is the next visible layer; closing it keeps
        // the selection. Only a following canvas cancellation clears the drag.
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"cancelReadingInteraction"));
        QVERIFY(!readerSurfaceForTest(window)->property("overviewVisible").toBool());
        QVERIFY(!reader->documentSelection().isEmpty());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"cancelReadingInteraction"));
    }
    QVERIFY(reader->documentSelection().isEmpty());
    const auto longPath=scratch.filePath("long-selection.pdf");
    QVERIFY(QFile::copy(QCoreApplication::applicationDirPath()+"/fixtures/qt-nine-pages.pdf",longPath));
    reader->openFile(QUrl::fromLocalFile(longPath));QTRY_VERIFY(reader->pageCount()==9 && !reader->loading() && !reader->pendingCommands());
    QTRY_VERIFY(!readerSurfaceForTest(window)->property("positionRestoring").toBool());
    readerSurfaceForTest(window)->setProperty("fitting",false);readerSurfaceForTest(window)->setProperty("zoom",.8);
    QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,1),Q_ARG(QVariant,0)));
    reader->requestText(1);QTRY_VERIFY(reader->textPages().contains("1"));
    auto *canvas=window->findChild<QQuickItem *>("documentCanvas");auto *list=window->findChild<QQuickItem *>("pageList");QVERIFY(canvas && list);
    QTRY_VERIFY(point(1).x()>0 && point(1).y()>0);
    // Qt retains its current row zero even outside the cache band. Start on row one
    // to prove that a real anchor delegate can retire without changing view policy.
    const auto beforeScroll=list->property("contentY").toDouble();
    const auto edge=canvas->mapToScene(QPointF(canvas->width()/2,canvas->height()-3)).toPoint();
    QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,point(1));QTRY_VERIFY(grab->pressed());
    QTest::mouseMove(window,edge,20);
    QTRY_VERIFY_WITH_TIMEOUT(list->property("contentY").toDouble()>beforeScroll+1100,5000);
    QTRY_VERIFY_WITH_TIMEOUT(!visualItem(window->contentItem(),"pdfPage1"),5000);
    QVERIFY(grab->pressed());QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,edge);
    QTRY_VERIFY(!grab->pressed());QTRY_VERIFY(selectionObject(readerSurfaceForTest(window)->property("selection")).value("endPage").toInt()>1);
    QTRY_VERIFY(!reader->documentSelection().value("pending").toBool());
    QVERIFY2(reader->documentSelection().value("error").toString().isEmpty(),qPrintable(reader->documentSelection().value("error").toString()));
    const auto columns=scratch.filePath("column-selection.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/two-column-line-numbers.pdf",columns));
    reader->openFile(QUrl::fromLocalFile(columns));QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());
    QTRY_VERIFY(!readerSurfaceForTest(window)->property("positionRestoring").toBool());readerSurfaceForTest(window)->setProperty("fitting",false);readerSurfaceForTest(window)->setProperty("zoom",.75);
    reader->requestText(0);QTRY_VERIFY(reader->textPages().contains("0"));
    const auto chars=reader->textPages().value("0").toMap().value("chars").toList();int left=-1,right=-1;
    for(int n=0;n<chars.size();++n) {
        const auto c=chars[n].toMap();const auto x=c.value("x_pt").toDouble();
        if(c.value("width_pt").toDouble()<=1 || c.value("height_pt").toDouble()<=1)continue;
        if(left<0 && x>=60 && x<300)left=n;
        if(x>=320 && x<550)right=n;
    }
    QVERIFY(left>=0 && right>left);QTRY_VERIFY(visualItem(window->contentItem(),"pdfPage0"));
    const auto columnPoint=[&](int index) {
        const auto c=chars[index].toMap();auto *page=visualItem(window->contentItem(),"pdfPage0");
        return page->mapToScene(QPointF(c.value("x_pt").toDouble()+c.value("width_pt").toDouble()/2,
            c.value("y_pt").toDouble()+c.value("height_pt").toDouble()/2)*.75).toPoint();
    };
    QString copied;
    for(bool reverse:{false,true}) {
        const auto a=columnPoint(reverse?right:left),b=columnPoint(reverse?left:right);
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,a);QTRY_VERIFY(grab->pressed());
        QTest::mouseMove(window,b,20);QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,b);
        const auto range=selectionObject(readerSurfaceForTest(window)->property("selection"));QCOMPARE(range.value("page").toInt(),0);
        QCOMPARE(range.value("start").toInt(),reverse?right:left);QCOMPARE(range.value("end").toInt(),reverse?left:right);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"copySelection"));const auto value=QGuiApplication::clipboard()->text();
        QVERIFY(value.contains("Column 1 body 1") && value.contains("Column 2 body 10"));
        QVERIFY(value.contains("42") && value.contains("[12]") && !value.contains("001") && !value.contains("020"));
        if(reverse)QCOMPARE(value,copied);else copied=value;
    }

    }
}

void ReaderChecks::documentSelectionMarkupAndReadingRequestsKeepEveryPage() {
    QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign).*"));
    ReadingPreferenceGuard preferences;ChatGptPreferenceGuard profiles;
    QSettings settings;settings.setValue("chatGptPlan/connectionMode","apiKey");settings.remove("chatGptPlan/accounts");settings.sync();
    MockChatServer server;QVERIFY(server.listen());
    server.responses.append({{MockChatServer::delta({{"content","Synthetic translated passage [p.1] [p.3]."}}),MockChatServer::usage(),QByteArray("data: [DONE]\n\n")},10,200});
    QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("reviewed-pages.pdf");
    QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",path));
    NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);
    view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
    QTRY_VERIFY(reader->pageCount()==3 && !reader->loading() && !reader->pendingCommands());
    QVERIFY(settleReaderViewport(window));
    const QVariantMap range{{"page",0},{"start",0},{"end",10},{"anchorPage",0},{"anchorIndex",0},{"endPage",2},{"endIndex",10}};
    readerSurfaceForTest(window)->setProperty("selection",range);QTRY_VERIFY(!reader->documentSelection().value("pending").toBool());
    QVERIFY(reader->documentSelection().value("error").toString().isEmpty());
    QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"markSelection",Q_ARG(QVariant,"highlight")));
    QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
    QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));
    const auto marks=reader->data().value("marks").toMap().value("annotations").toList();
    QSet<int> pages;for(const auto &mark:marks)pages.insert(mark.toMap().value("page").toInt());
    QCOMPARE(pages,QSet<int>({0,1,2}));
    reader->submit("marks_undo");QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
    QVERIFY(reader->data().value("marks").toMap().value("annotations").toList().isEmpty());
    readerSurfaceForTest(window)->setProperty("selection",range);QTRY_VERIFY(!reader->documentSelection().value("pending").toBool());
    readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic-multi"}});
    QVERIFY(view.workspace.chatGptAccounts()->refreshConnection());
    auto *panel=window->findChild<QObject *>("aiPanel");QVERIFY(panel);
    reader->setAiInput("view","summary");reader->setAiInput("action",5);
    QTRY_COMPARE(panel->property("action").toInt(),5);
    QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));
    QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
    QTRY_VERIFY2_WITH_TIMEOUT(!reader->aiState().value("plan").toMap().isEmpty(),qPrintable(reader->aiState().value("status").toString()+readerSurfaceForTest(window)->property("operationStatus").toString()),10000);
    auto plan=reader->aiState().value("plan").toMap();
    QCOMPARE(plan.value("action").toString(),QString("SummarizeSelection"));
    QCOMPARE(plan.value("source_pages").toList(),QVariantList({1,2,3}));
    QCOMPARE(plan.value("reading_scope").toMap().value("selection_fragments").toList().size(),3);
    QCOMPARE(server.requests.size(),0);
    reader->setAiInput("view","translation");reader->setAiInput("translationScope","selection");reader->setAiInput("inplace",false);
    QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));
    QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
    QTRY_VERIFY2_WITH_TIMEOUT(!reader->aiState().value("plan").toMap().isEmpty(),qPrintable(reader->aiState().value("status").toString()+readerSurfaceForTest(window)->property("operationStatus").toString()),10000);
    plan=reader->aiState().value("plan").toMap();
    QCOMPARE(plan.value("action").toString(),QString("TranslateSelection"));
    QCOMPARE(plan.value("source_pages").toList(),QVariantList({1,2,3}));
    QCOMPARE(plan.value("reading_scope").toMap().value("selection_fragments").toList().size(),3);
    QCOMPARE(server.requests.size(),0);
    const auto body=plan.value("parts").toList().first().toMap().value("wire_body").toString().toUtf8();QVERIFY(!body.isEmpty());
    QVERIFY(reader->startAi("local",plan));QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("running").toBool(),10000);
    QCOMPARE(server.requests.size(),1);const auto sent=server.requests.first();
    QCOMPARE(sent.mid(sent.indexOf("\r\n\r\n")+4),body);
}
