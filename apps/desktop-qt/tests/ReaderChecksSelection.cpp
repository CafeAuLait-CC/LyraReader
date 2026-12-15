#include "ReaderChecks.h"
#include "ReaderChecksSupport.h"
#include "SelectionGrabber.h"

namespace {
QVariantMap selectionObject(const QVariant &value) {
    return value.metaType().id()==qMetaTypeId<QJSValue>() ? value.value<QJSValue>().toVariant().toMap() : value.toMap();
}
}

void ReaderChecks::documentSelectionsKeepSharedCopyGeometryAndCancelLatestWork() {
    ReadingPreferenceGuard preferences;QTemporaryDir scratch;QVERIFY(scratch.isValid());
    const auto path=scratch.filePath("multi-selection.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",path));
    NativeCorpus::Viewer view;QVERIFY(view.window);view.window->setProperty("reduceMotion",true);
    view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
    QTRY_VERIFY(reader->pageCount()==3 && !reader->loading() && !reader->pendingCommands());
    reader->requestText(2);QTRY_VERIFY(reader->textPages().contains("2"));
    const int end=reader->textPages().value("2").toMap().value("chars").toList().size()-1;QVERIFY(end>=0);
    const QVariantMap range{{"page",0},{"start",0},{"end",end},{"anchorPage",0},{"anchorIndex",0},{"endPage",2},{"endIndex",end}};
    QVERIFY(view.window->setProperty("selection",range));
    QTRY_VERIFY(!reader->documentSelection().value("pending").toBool());
    const auto state=reader->documentSelection();QVERIFY2(state.value("error").toString().isEmpty(),qPrintable(state.value("error").toString()));
    const auto selection=state.value("selection").toMap();QVERIFY(selection.value("text_complete").toBool());
    QCOMPARE(selection.value("fragments").toList().size(),3);QCOMPARE(state.value("geometry").toList().size(),3);
    const auto text=selection.value("text").toString();QVERIFY(!text.isEmpty());
    QVERIFY(QMetaObject::invokeMethod(view.window,"copySelection"));QCOMPARE(QGuiApplication::clipboard()->text(),text);
    const QVariantMap reversed{{"page",2},{"start",end},{"end",0},{"anchorPage",2},{"anchorIndex",end},{"endPage",0},{"endIndex",0}};
    QVERIFY(view.window->setProperty("selection",reversed));
    QTRY_VERIFY(!reader->documentSelection().value("pending").toBool());
    QCOMPARE(reader->documentSelection().value("selection").toMap().value("text").toString(),text);
    QCOMPARE(reader->documentSelection().value("geometry"),state.value("geometry"));
    reader->requestDocumentSelection(0,0,2,12);reader->requestDocumentSelection(1,0,2,8);reader->clearDocumentSelection();
    QTest::qWait(80);QVERIFY(reader->documentSelection().isEmpty());
    reader->requestDocumentSelection(0,0,2,10);reader->openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));
    QTRY_VERIFY(reader->pageCount()==1 && !reader->loading());QTest::qWait(80);QVERIFY(reader->documentSelection().isEmpty());
}

void ReaderChecks::documentSelectionPointerKeepsItsGrabAcrossPagesAndVirtualRows() {
    QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign|Cannot assign).*"));
    ReadingPreferenceGuard preferences;QTemporaryDir scratch;QVERIFY(scratch.isValid());
    const auto path=scratch.filePath("pointer-selection.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",path));
    NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);window->resize(1000,900);
    window->setProperty("reduceMotion",true);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
    QTRY_VERIFY(reader->pageCount()==3 && !reader->loading() && !reader->pendingCommands());
    QTRY_VERIFY(!window->property("positionRestoring").toBool());
    window->setProperty("fitting",false);window->setProperty("zoom",.35);
    QVERIFY(QMetaObject::invokeMethod(window,"navigate",Q_ARG(QVariant,0),Q_ARG(QVariant,0)));
    reader->requestText(0);reader->requestText(1);QTRY_VERIFY(reader->textPages().contains("0") && reader->textPages().contains("1"));
    auto point=[&](int page) {
        auto *sheet=visualItem(window->contentItem(),"pdfPage"+QString::number(page));
        if(!sheet)return QPoint(-1,-1);
        const auto chars=reader->textPages().value(QString::number(page)).toMap().value("chars").toList();
        for(const auto &value:chars) {
            const auto c=value.toMap();const auto width=c.value("width_pt").toDouble(),height=c.value("height_pt").toDouble();
            if(width>1 && height>1)return sheet->mapToScene(QPointF((c.value("x_pt").toDouble()+width/2)*window->property("zoom").toDouble(),
                (c.value("y_pt").toDouble()+height/2)*window->property("zoom").toDouble())).toPoint();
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
    QTRY_COMPARE(selectionObject(window->property("selection")).value("endPage").toInt(),1);
    QTRY_VERIFY(!reader->documentSelection().value("pending").toBool());QVERIFY(!grab->pressed());
    const auto forward=reader->documentSelection().value("selection").toMap().value("text").toString();QVERIFY(!forward.isEmpty());
    QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,second);QTRY_VERIFY(grab->pressed());
    QTest::mouseMove(window,first,20);QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,first);
    QTRY_COMPARE(selectionObject(window->property("selection")).value("endPage").toInt(),0);
    QTRY_VERIFY(!reader->documentSelection().value("pending").toBool());
    QCOMPARE(reader->documentSelection().value("selection").toMap().value("text").toString(),forward);
    QTest::keyClick(window,Qt::Key_Escape);QVERIFY(reader->documentSelection().isEmpty());
    const auto longPath=scratch.filePath("long-selection.pdf");
    QVERIFY(QFile::copy(QCoreApplication::applicationDirPath()+"/fixtures/qt-nine-pages.pdf",longPath));
    reader->openFile(QUrl::fromLocalFile(longPath));QTRY_VERIFY(reader->pageCount()==9 && !reader->loading() && !reader->pendingCommands());
    QTRY_VERIFY(!window->property("positionRestoring").toBool());
    window->setProperty("fitting",false);window->setProperty("zoom",.8);
    QVERIFY(QMetaObject::invokeMethod(window,"navigate",Q_ARG(QVariant,1),Q_ARG(QVariant,0)));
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
    QTRY_VERIFY(!grab->pressed());QTRY_VERIFY(selectionObject(window->property("selection")).value("endPage").toInt()>1);
    QTRY_VERIFY(!reader->documentSelection().value("pending").toBool());
    QVERIFY2(reader->documentSelection().value("error").toString().isEmpty(),qPrintable(reader->documentSelection().value("error").toString()));
    const auto columns=scratch.filePath("column-selection.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/two-column-line-numbers.pdf",columns));
    reader->openFile(QUrl::fromLocalFile(columns));QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());
    QTRY_VERIFY(!window->property("positionRestoring").toBool());window->setProperty("fitting",false);window->setProperty("zoom",.75);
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
        const auto range=selectionObject(window->property("selection"));QCOMPARE(range.value("page").toInt(),0);
        QCOMPARE(range.value("start").toInt(),reverse?right:left);QCOMPARE(range.value("end").toInt(),reverse?left:right);
        QVERIFY(QMetaObject::invokeMethod(window,"copySelection"));const auto value=QGuiApplication::clipboard()->text();
        QVERIFY(value.contains("Column 1 body 1") && value.contains("Column 2 body 10"));
        QVERIFY(value.contains("42") && value.contains("[12]") && !value.contains("001") && !value.contains("020"));
        if(reverse)QCOMPARE(value,copied);else copied=value;
    }

}
