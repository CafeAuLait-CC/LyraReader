#include "ReaderChecks.h"
#include "ReaderChecksSupport.h"
#include "SelectionGrabber.h"
#include <QInputMethodEvent>
#include <QWheelEvent>

namespace {
void openSplitFixture(const QString &root,const QTemporaryDir &dir,WorkspaceController *session,const QString &name) {
    const auto path=dir.filePath(name+".pdf");
    QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",path));
    QFile fixture(path);
    QVERIFY(fixture.open(QIODevice::Append));
    QVERIFY(fixture.write("%"+name.toUtf8()+"\n")>0);
    fixture.close();
    session->openFile(QUrl::fromLocalFile(path));
    QTRY_VERIFY(session->activeReader()->pageCount()==3 && !session->activeReader()->pendingCommands());
}
QObject *secondarySurface(QQuickWindow *window) {
    return window->property("secondaryPane").value<QObject *>();
}
bool currentWindowSplit(QQuickWindow *window,const QString &mode=QStringLiteral("document"),bool alreadyRequested=false) {
    QVariant result;
    if(!alreadyRequested && !QMetaObject::invokeMethod(window,"openSplit",Q_RETURN_ARG(QVariant,result),Q_ARG(QVariant,mode)))return false;
    // Exercise the explicit user confirmation when native geometry cannot grow.
    QElapsedTimer deadline;deadline.start();
    const auto opened=[&]{return mode=="lyra"?window->property("splitMode").toString()==mode:secondarySurface(window)!=nullptr;};
    while(!opened() && deadline.elapsed()<4000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents,10);
        auto *dialog=window->findChild<QObject *>("splitCurrentWindowDialog");
        if(dialog && dialog->property("opened").toBool()) {
            auto *content=dialog->property("contentItem").value<QQuickItem *>();
            auto *header=dialog->property("header").value<QQuickItem *>();auto *footer=dialog->property("footer").value<QQuickItem *>();
            auto *message=window->findChild<QQuickItem *>("splitFitDescription");
            if(!content || !content->parentItem() || !header || !footer || !message)return false;
            const auto rect=[](QQuickItem *item){return item->mapRectToScene(item->boundingRect());};
            const auto frame=rect(content->parentItem()).adjusted(-1,-1,1,1),text=rect(message);
            if(!frame.contains(text) || !frame.contains(rect(header)) || !frame.contains(rect(footer))
                || rect(header).bottom()>text.top()+1 || text.bottom()>rect(footer).top()+1)return false;
            QMetaObject::invokeMethod(dialog,"accept");
        }
        QThread::msleep(1);
    }
    return opened();
}
WorkspaceController *paneSession(QObject *pane) {return pane ? pane->property("session").value<WorkspaceController *>():nullptr;}
double splitRasterInkError(QObject *pane,QQuickWindow *window) {
    auto *reader=paneSession(pane)->activeReader();const auto pageIndex=pane->property("currentPage").toInt();
    auto *surface=qobject_cast<QQuickItem *>(pane);auto *page=qobject_cast<PageItem *>(visualItem(surface,"pdfPage"+QString::number(pageIndex)));
    auto *area=visualItem(surface,"readingArea");if(!page || !area || !page->refined() || !page->texturesReady())return 1e9;
    const double dpr=window->effectiveDevicePixelRatio(),density=pane->property("zoom").toDouble()*dpr;
    const auto native=reader->cachedPage(pageIndex,density,false,true),scene=window->grabWindow();if(native.isNull() || scene.isNull())return 1e9;
    const auto origin=page->mapToScene(QPointF())*dpr;const auto logicalClip=area->mapRectToScene(area->boundingRect()).intersected(surface->mapRectToScene(surface->boundingRect()));
    const QRectF clip(logicalClip.topLeft()*dpr,logicalClip.size()*dpr);double best=1e9;
    for(int oy=-1;oy<=1;++oy)for(int ox=-1;ox<=1;++ox) {
        double sum=0;quint64 samples=0;const int dx=qRound(origin.x())+ox,dy=qRound(origin.y())+oy;
        for(int y=30;y<std::min(native.height()-20,scene.height()-dy-20);++y)for(int x=30;x<std::min(native.width()-20,scene.width()-dx-20);++x) {
            if(x+dx<0 || y+dy<0 || !clip.adjusted(3,3,-3,-3).contains(QPointF(x+dx,y+dy)))continue;
            const auto a=native.pixelColor(x,y),b=scene.pixelColor(x+dx,y+dy);
            if(a.red()>245 && a.green()>245 && a.blue()>245 && b.red()>245 && b.green()>245 && b.blue()>245)continue;
            sum+=qAbs(a.red()-b.red())+qAbs(a.green()-b.green())+qAbs(a.blue()-b.blue());samples+=3;
        }
        if(samples>100)best=std::min(best,sum/samples);
    }
    return best;
}
}

void ReaderChecks::documentSplitKeepsReadersNavigationAndCommandsIndependent() {
    QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign|Required property|No such signal|Detected function).*"));
    ReadingPreferenceGuard preferences;ReaderWindowFactory windows;QPointer<QQuickWindow> window(windows.createWindow());QVERIFY(window);
    window->resize(1201,821);auto *primary=readerSurfaceForTest(window);auto *first=paneSession(primary);QVERIFY(first);
    first->openFile(QUrl::fromLocalFile(root+"/tests/fixtures/multipage.pdf"));auto *a=first->activeReader();
    QTRY_VERIFY(a->pageCount()==3 && !a->loading() && !a->pendingCommands());QVERIFY(settleReaderViewport(window));
    const auto readerWindows=[] {int count=0;for(auto *w:QGuiApplication::topLevelWindows())if(w->isVisible() && w->objectName()==QStringLiteral("readerWindow"))++count;return count;};
    primary->setProperty("fitting",false);primary->setProperty("zoom",1.25);
    QVERIFY(QMetaObject::invokeMethod(primary,"navigate",Q_ARG(QVariant,1),Q_ARG(QVariant,100)));QVERIFY(settleReaderViewport(window));
    QVERIFY(QMetaObject::invokeMethod(primary,"saveReadingPosition"));const auto position=first->viewState(a);
    const auto windowCount=readerWindows();QVERIFY(currentWindowSplit(window));
    QVERIFY(QMetaObject::invokeMethod(primary,"saveReadingPosition"));
    QCOMPARE(primary->property("currentPage").toInt(),1);
    QTRY_VERIFY(primary->property("zoom").toDouble()<1.25 && primary->property("zoom").toDouble()>0);
    QVERIFY(settleReaderViewport(window));QVERIFY(QMetaObject::invokeMethod(primary,"saveReadingPosition"));
    // Temporary fitting changes the pixel offset; the PDF point at the top stays fixed.
    const auto beforeAnchor=position.value("viewportAnchor").toMap(),afterAnchor=first->viewState(a).value("viewportAnchor").toMap();
    QCOMPARE(afterAnchor.value("page"),beforeAnchor.value("page"));QVERIFY(qAbs(afterAnchor.value("y").toDouble()-beforeAnchor.value("y").toDouble())<2);
    auto *secondary=secondarySurface(window);auto *second=paneSession(secondary);QVERIFY(second && second!=first);
    QCOMPARE(second->readerWindow(),window.data());QCOMPARE(first->readerSurface(),primary);QCOMPARE(second->readerSurface(),secondary);
    QVERIFY(first->tabTransferTargets().isEmpty());QVERIFY(second->tabTransferTargets().isEmpty());
    QCOMPARE(readerWindows(),windowCount);QVERIFY(qobject_cast<QQuickItem *>(secondary));QVERIFY(!qobject_cast<QQuickWindow *>(secondary));
    // An untouched temporary fit restores the pre-split zoom and outline.
    QPointer<QObject> firstSecondary(secondary);
    QVERIFY(QMetaObject::invokeMethod(window,"closeSplit"));QTRY_VERIFY(!secondarySurface(window) && firstSecondary.isNull());
    QCOMPARE(primary->property("zoom").toDouble(),1.25);QVERIFY(primary->property("sidebarVisible").toBool());
    auto *normalTabs=visualItem(qobject_cast<QQuickItem *>(primary),"readerTabRow"),*normalTools=visualItem(qobject_cast<QQuickItem *>(primary),"primaryTools");
    QVERIFY(normalTabs && normalTools && normalTabs->isVisible() && normalTools->isVisible());
    QVERIFY2(normalTabs->mapRectToScene(normalTabs->boundingRect()).bottom()<=normalTools->mapRectToScene(normalTools->boundingRect()).top()+.5,"Returning from split must keep tabs above the main toolbar");
    QVERIFY(currentWindowSplit(window));secondary=secondarySurface(window);second=paneSession(secondary);QVERIFY(second);
    QTRY_VERIFY(primary->property("zoom").toDouble()<1.25);
    second->openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));auto *b=second->activeReader();
    QTRY_VERIFY(b->pageCount()==1 && !b->pendingCommands());QVERIFY(a!=b);QVERIFY(a->documentHandle()!=b->documentHandle());
    auto *sharedHeader=window->findChild<QQuickItem *>("sharedDocumentHeader");QVERIFY(sharedHeader && sharedHeader->isVisible());
    auto *divider=visualItem(window->contentItem(),"readerSplitDivider"),*resize=visualItem(window->contentItem(),"readerSplitResizeHandle");QVERIFY(divider && resize);
    QCOMPARE(divider->width(),1.0);QCOMPARE(resize->width(),11.0);
    const double initialWidth=window->property("primaryWidth").toDouble();
    const auto resizePoint=[&] {return resize->mapToScene(QPointF(resize->width()/2,140)).toPoint();};
    const auto press=resizePoint();QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,press);QTest::mouseMove(window,press+QPoint(80,0),30);QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,press+QPoint(80,0));
    QTRY_VERIFY(window->property("primaryWidth").toDouble()>initialWidth+60);
    QVERIFY(window->property("primaryWidth").toDouble()>=360);QVERIFY(window->property("secondaryWidth").toDouble()>=360);
    QTest::mouseDClick(window,Qt::LeftButton,Qt::NoModifier,resizePoint());QTRY_VERIFY(qAbs(window->property("primaryWidth").toDouble()-initialWidth)<1);
    resize->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(window,Qt::Key_Left);QTRY_VERIFY(window->property("primaryWidth").toDouble()<initialWidth-10);
    QTest::keyClick(window,Qt::Key_Home);QTRY_VERIFY(qAbs(window->property("primaryWidth").toDouble()-initialWidth)<1);QCOMPARE(primary->property("currentPage").toInt(),1);
    for(auto *pane:{primary,secondary}){pane->setProperty("reduceMotion",true);pane->setProperty("fitting",false);}
    primary->setProperty("zoom",1.25);secondary->setProperty("zoom",.75);
    QVERIFY(QMetaObject::invokeMethod(primary,"navigate",Q_ARG(QVariant,2),Q_ARG(QVariant,0)));
    QTRY_COMPARE(primary->property("currentPage").toInt(),2);QCOMPARE(secondary->property("currentPage").toInt(),0);
    window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window.data());
    auto *area=visualItem(qobject_cast<QQuickItem *>(secondary),"readingArea");QVERIFY(area);
    const auto hit=area->mapRectToScene(area->boundingRect()).intersected(qobject_cast<QQuickItem *>(secondary)->mapRectToScene(qobject_cast<QQuickItem *>(secondary)->boundingRect()));QVERIFY(!hit.isEmpty());
    QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,hit.center().toPoint());
    QTRY_COMPARE(window->property("activeSession").value<WorkspaceController *>(),second);
    QTRY_VERIFY(secondary->property("documentKeysEnabled").toBool());
    QVERIFY(!primary->property("documentKeysEnabled").toBool());const auto aZoom=primary->property("zoom").toDouble();
    QTest::keyClick(window,Qt::Key_Plus,Qt::ControlModifier);QTRY_VERIFY(secondary->property("zoom").toDouble()>.75);QCOMPARE(primary->property("zoom").toDouble(),aZoom);
    primary->setProperty("appearance","light");secondary->setProperty("appearance","dark");
    auto *toolbarHost=window->property("sharedToolbarHost").value<QQuickItem *>();QVERIFY(toolbarHost);
    const auto visibleToolbars=[&] {int count=0;for(auto *item:toolbarHost->childItems())if(item->objectName()=="primaryTools" && item->isVisible())++count;return count;};
    for(auto *pane:{primary,secondary}) {
        QVERIFY(QMetaObject::invokeMethod(window,"activatePane",Q_ARG(QVariant,QVariant::fromValue(pane))));
        QTRY_COMPARE(visibleToolbars(),1);
        for(auto *owner:{primary,secondary}) {
            auto *tab=visualItem(sharedHeader,owner==primary?"readerTab0":"readerTab1");
            QVERIFY(tab);
            QCOMPARE(tab->property("readerOwner").value<QObject *>(),owner);
            QCOMPARE(tab->property("emphasized").toBool(),owner==pane);
        }
        for(auto *tools:toolbarHost->childItems())if(tools->objectName()=="primaryTools") {
            auto *owner=tools->property("readerOwner").value<QObject *>();QVERIFY(owner);
            QCOMPARE(tools->isVisible(),owner==pane);
            if(tools->isVisible())QVERIFY(sharedHeader->mapRectToScene(sharedHeader->boundingRect()).adjusted(-.5,-.5,.5,.5).contains(tools->mapRectToScene(tools->boundingRect())));
            auto *button=visualItem(tools,"viewMenuButton");QVERIFY(button);
            QCOMPARE(button->property("theme").value<QObject *>(),owner->property("colors").value<QObject *>());
        }
    }
    first->setPreference("splitFocusZoomPercent",87.5);
    const auto focusZoom=secondary->property("zoom").toDouble();
    QVERIFY(QMetaObject::invokeMethod(secondary,"setFocusReadingMode",Q_ARG(QVariant,true)));QTRY_VERIFY(!sharedHeader->isVisible());
    QCOMPARE(visibleToolbars(),0);
    QCOMPARE(secondary->property("zoomPercent").toDouble(),87.5);
    QCOMPARE(primary->property("zoom").toDouble(),aZoom);
    QVERIFY(QMetaObject::invokeMethod(secondary,"setFocusReadingMode",Q_ARG(QVariant,false)));QTRY_VERIFY(sharedHeader->isVisible());
    QCOMPARE(secondary->property("zoom").toDouble(),focusZoom);
    primary->setProperty("zoom",1.1);QVERIFY(QMetaObject::invokeMethod(window,"resizeSplitPrimary",Q_ARG(QVariant,370.0)));QTest::qWait(200);
    QCOMPARE(primary->property("zoom").toDouble(),1.1);QVERIFY(QMetaObject::invokeMethod(window,"resetSplitRatio"));
    if(window->rendererInterface()->graphicsApi()!=QSGRendererInterface::Software) {
        for(auto *pane:{primary,secondary}) {
            pane->setProperty("paperAppearance","original");
            // The page counter paints its own glyphs over the PDF. Compare every
            // PDF pixel with the source by suppressing only that overlay for this grab.
            auto *pill = pane->findChild<QQuickItem *>("pagePill");
            QVERIFY(pill && pill->isVisible());
            pill->setOpacity(0);
            double error=1e9;QTRY_VERIFY_WITH_TIMEOUT((error=splitRasterInkError(pane,window))<.4,15000);
            pill->setOpacity(1);
            qInfo()<<"Split native ink MAE"<<error<<"DPR"<<window->effectiveDevicePixelRatio();
        }
    }
    TraceCapture capture;QVERIFY(RenderTrace::Window::attach(window,capture.sink));window->update();
    const auto splitFrame=[](const QJsonObject &event,bool swapped) {
        if(event.value("stage")!="scene-queued")return false;
        const auto peer=event.value("secondary_pane").toObject();
        const auto left=event.value("pane_rect").toArray(),right=peer.value("pane_rect").toArray();
        return left.size()==4 && right.size()==4 && (left.at(0).toDouble()>right.at(0).toDouble())==swapped
            && !event.value("context_mismatch").toBool(true) && !peer.value("context_mismatch").toBool(true)
            && event.value("anchor_page").toInt(-1)==2 && peer.value("anchor_page").toInt(-1)==0
            && event.value("zoom").toDouble()==1.1 && event.value("anchor_page_quads").toInt()>0
            && peer.value("anchor_page_quads").toInt()>0;
    };
    QTRY_VERIFY(capture.has(0,[&](const auto &event){return splitFrame(event,false);}));
    const auto beforeSwap=capture.mark();
    const auto bZoom=secondary->property("zoom").toDouble();const auto aHandle=a->documentHandle(),bHandle=b->documentHandle();
    QVERIFY(QMetaObject::invokeMethod(window,"swapSplitPanes"));QVERIFY(window->property("splitSwapped").toBool());
    QCOMPARE(secondarySurface(window),secondary);QCOMPARE(a->documentHandle(),aHandle);QCOMPARE(b->documentHandle(),bHandle);
    QCOMPARE(primary->property("currentPage").toInt(),2);QCOMPARE(secondary->property("zoom").toDouble(),bZoom);
    QVERIFY(qobject_cast<QQuickItem *>(secondary)->x()<qobject_cast<QQuickItem *>(primary)->x());
    QTRY_VERIFY(capture.has(beforeSwap,[&](const auto &event){return splitFrame(event,true);}));
    QVERIFY(QMetaObject::invokeMethod(window,"activatePane",Q_ARG(QVariant,QVariant::fromValue(primary))));
    const auto point=qobject_cast<QQuickItem *>(secondary)->mapToScene(QPointF(180,200));
    QWheelEvent wheel(point,window->mapToGlobal(point.toPoint()),{},QPoint(0,-120),
                      Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
    QCoreApplication::sendEvent(window,&wheel);
    QVERIFY(capture.has(beforeSwap,[&](const auto &event){return event.value("kind")=="input-wheel"
        && event.value("pane_under_pointer")=="secondary" && event.value("zoom_before").toDouble()==bZoom;}));
    const auto seam=divider->mapToScene(QPointF(divider->width()/2,200));
    QWheelEvent seamWheel(seam,window->mapToGlobal(seam.toPoint()),{},QPoint(0,-120),
                          Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
    QCoreApplication::sendEvent(window,&seamWheel);
    QVERIFY(capture.has(beforeSwap,[](const auto &event){return event.value("kind")=="input-wheel"
        && event.value("pane_under_pointer")=="unattributed" && event.value("zoom_before").isNull();}));

    // Even identical PDFs in separate panes have independent reader lifetimes.
    const auto beforeReplace=capture.mark();
    second->openFile(QUrl::fromLocalFile(root+"/tests/fixtures/multipage.pdf"));
    QTRY_VERIFY(second->activeReader()!=b && second->activeReader()->pageCount()==3);
    QTRY_VERIFY(capture.has(beforeReplace,[](const auto &event){
        const auto peer=event.value("secondary_pane").toObject();
        return event.value("kind")=="content" && event.value("epoch").toInteger()==1
            && event.value("anchor_page").toInt(-1)==2 && peer.value("page_count").toInt()==3
            && peer.value("epoch").toInteger()>1 && peer.value("page_quads").toInt()>0
            && !peer.value("context_mismatch").toBool(true);
    }));
    QVERIFY(settleReaderViewport(window,secondary));
    const auto beforeClose=capture.mark();
    QVERIFY(QMetaObject::invokeMethod(window,"closeSplit"));QTRY_VERIFY(!secondarySurface(window));QVERIFY(window->isVisible());
    QCOMPARE(first->activeReader(),a);QCOMPARE(a->documentHandle(),aHandle);QCOMPARE(primary->property("currentPage").toInt(),2);QCOMPARE(primary->property("zoom").toDouble(),1.1);QVERIFY(primary->property("sidebarVisible").toBool());
    window->update();
    QTRY_VERIFY(capture.has(beforeClose,[](const auto &event){return event.value("stage")=="scene-queued"
        && !event.contains("secondary_pane") && event.value("anchor_page").toInt(-1)==2;}));
    QVERIFY(window->close());QTRY_VERIFY(window.isNull());
    QTemporaryDir evidence;QVERIFY(evidence.isValid());
    const auto report=capture.analyze(root,evidence.path());
    QVERIFY2(report.first==0,report.second.constData());
    QVERIFY(report.second.contains("secondary_epochs"));
}

void ReaderChecks::tabMenuMovesAnExistingReaderAfterSplitConfirmation() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    ReaderWindowFactory factory;
    QPointer<QQuickWindow> window(factory.createWindow());
    QVERIFY(window);
    window->resize(1210,800);
    auto *primary=readerSurfaceForTest(window);
    auto *first=paneSession(primary);
    openSplitFixture(root,dir,first,"Parked A");
    auto *parkedA=first->activeReader();
    openSplitFixture(root,dir,first,"Left");
    auto *a=first->activeReader();
    QVERIFY(settleReaderViewport(window));
    const auto parkedDocument=parkedA->documentHandle();
    auto *menu=window->findChild<QObject *>("tabContextMenu");
    auto *split=window->findChild<QQuickItem *>("tabSplitCommand");
    QVERIFY(menu && split);
    const auto request=[&](bool keyboard) {
        window->requestActivate();
        QTRY_COMPARE(QGuiApplication::focusWindow(),window);
        QTest::mouseMove(window,QPoint(window->width()-8,window->height()-8),20);
        const auto *active=first->activeReader();
        const int index=first->tabs().first().toMap().value("reader").value<ReaderController *>()==parkedA ? 0 : 1;
        auto *tab=visualItem(window->contentItem(),QString("tabSurface%1").arg(index));QVERIFY(tab);
        tab->forceActiveFocus(Qt::TabFocusReason);
        QTest::keyClick(window,Qt::Key_Menu);
        QTRY_VERIFY(menu->property("opened").toBool());
        QCOMPARE(split->property("text").toString(),QString("Move to New Split View"));
        QCOMPARE(first->activeReader(),active);
        QTRY_VERIFY(split->isVisible() && split->isEnabled() && split->width()>0);
        if(keyboard) {
            QTest::keyClick(window,Qt::Key_Down);
            QTest::keyClick(window,Qt::Key_Down);
            QTRY_VERIFY(split->property("highlighted").toBool());
            QTest::keyClick(window,Qt::Key_Return);
        } else {
            // Popup.opened can precede the first layout of the item view.
            QSignalSpy frames(window,&QQuickWindow::frameSwapped);
            window->update();
            QTRY_VERIFY(!frames.isEmpty());
            const auto point=split->mapToScene(split->boundingRect().center()).toPoint();
            QVERIFY(QRect(QPoint(),window->size()).contains(point));
            QTest::mouseMove(window,point-QPoint(18,0),20);
            QTest::mouseMove(window,point,20);
            QTRY_VERIFY(split->property("hovered").toBool());
            QTRY_VERIFY(split->property("highlighted").toBool());
            QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,point);
        }
        QTRY_VERIFY(!menu->property("visible").toBool());
    };
    request(false);
    if(QTest::currentTestFailed())return;
    QTRY_VERIFY(window->property("splitIntent").value<QJSValue>().isObject());
    QVERIFY(QMetaObject::invokeMethod(window,"cancelSplitOpen",Q_ARG(QVariant,QString())));
    auto *dialog=window->findChild<QObject *>("splitCurrentWindowDialog");
    if(dialog && dialog->property("visible").toBool())QVERIFY(QMetaObject::invokeMethod(dialog,"reject"));
    QCOMPARE(first->activeReader(),a);
    QCOMPARE(first->tabs().size(),2);
    QVERIFY(!secondarySurface(window));
    QVERIFY(settleReaderViewport(window));
    request(true);
    if(QTest::currentTestFailed())return;
    QVERIFY2(currentWindowSplit(window,"document",true),qPrintable(primary->property("operationStatus").toString()));
    auto *second=paneSession(secondarySurface(window));QVERIFY(second);
    QCOMPARE(first->tabs().size(),1);
    QCOMPARE(second->tabs().size(),1);
    QCOMPARE(first->activeReader(),a);
    QCOMPARE(second->activeReader(),parkedA);
    QCOMPARE(parkedA->documentHandle(),parkedDocument);
    QTRY_VERIFY(!parkedA->pendingCommands() && !a->pendingCommands());
    QVERIFY(settleReaderViewport(window));
    QVERIFY(QMetaObject::invokeMethod(window,"unsplit"));
    QTRY_COMPARE(first->tabs().size(),2);
    QVERIFY(!secondarySurface(window));
    first->selectTab(first->tabs().first().toMap().value("reader").value<ReaderController *>()==parkedA ? 0 : 1);
    QTRY_COMPARE(first->activeReader(),parkedA);
    QVERIFY(settleReaderViewport(window));
    request(false);
    if(QTest::currentTestFailed())return;
    QVERIFY2(currentWindowSplit(window,"document",true),qPrintable(primary->property("operationStatus").toString()));
    QCOMPARE(first->activeReader(),a);
    auto *moved=paneSession(secondarySurface(window));QVERIFY(moved);
    QCOMPARE(moved->activeReader(),parkedA);
    QCOMPARE(parkedA->documentHandle(),parkedDocument);
    QVERIFY(window->close());
}

void ReaderChecks::nativeTabDropTargetsTheHoveredSplitPane_data() {
    QTest::addColumn<int>("slot");
    QTest::addColumn<bool>("after");
    QTest::addColumn<bool>("rightPane");
    QTest::addColumn<int>("localIndex");
    // The linked row displays the active pair before either parked tab.
    QTest::newRow("after-left-active") << 0 << true << false << 2;
    QTest::newRow("before-right-active") << 1 << false << true << 1;
    QTest::newRow("after-right-active") << 1 << true << true << 2;
    QTest::newRow("after-right-parked") << 3 << true << true << 1;
}

void ReaderChecks::nativeTabDropTargetsTheHoveredSplitPane() {
    QFETCH(int,slot);
    QFETCH(bool,after);
    QFETCH(bool,rightPane);
    QFETCH(int,localIndex);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    ReaderWindowFactory factory;
    QPointer<QQuickWindow> source(factory.createWindow()), window(factory.createWindow());
    QVERIFY(source && window);
    window->resize(1210,800);
    auto *origin=paneSession(readerSurfaceForTest(source));
    auto *first=paneSession(readerSurfaceForTest(window));
    QVERIFY(origin && first);
    openSplitFixture(root,dir,origin,"Remaining");
    openSplitFixture(root,dir,origin,"Incoming");
    auto *incoming=origin->activeReader();
    openSplitFixture(root,dir,first,"Parked A");
    openSplitFixture(root,dir,first,"Left");
    QVERIFY(settleReaderViewport(source));
    QVERIFY(settleReaderViewport(window));
    QVERIFY(currentWindowSplit(window));
    auto *second=paneSession(secondarySurface(window));
    QVERIFY(second);
    openSplitFixture(root,dir,second,"Parked B");
    openSplitFixture(root,dir,second,"Right");
    QVERIFY(settleReaderViewport(window,secondarySurface(window)));
    auto *owner=rightPane ? second : first;
    auto *other=rightPane ? first : second;
    const auto untouched=other->tabs();
    auto *tab=visualItem(window->contentItem(),"readerTab"+QString::number(slot));
    QVERIFY(tab && tab->width()>100);
    QCOMPARE(paneSession(tab->property("readerOwner").value<QObject *>()),owner);
    const auto point=tab->mapToScene(QPointF(tab->width()*(after ? 0.75 : 0.25),22)).toPoint();
    const auto token=origin->prepareNativeTabDrag(incoming);
    QVERIFY(!token.isEmpty());
    QMimeData payload;
    payload.setData("application/x-lyrareader-tab",token.toUtf8());
    QDragEnterEvent enter(point,Qt::MoveAction,&payload,Qt::LeftButton,Qt::NoModifier);
    QCoreApplication::sendEvent(window,&enter);
    QDropEvent drop(point,Qt::MoveAction,&payload,Qt::NoButton,Qt::NoModifier);
    if(enter.isAccepted())QCoreApplication::sendEvent(window,&drop);
    origin->finishNativeTabDrag(token,drop.isAccepted());
    QVERIFY(enter.isAccepted() && drop.isAccepted());
    QTRY_COMPARE(origin->tabs().size(),1);
    QCOMPARE(incoming->parent(),owner);
    QCOMPARE(other->tabs(),untouched);
    QCOMPARE(owner->tabs().size(),3);
    QCOMPARE(owner->tabs().at(localIndex).toMap().value("reader").value<ReaderController *>(),incoming);
    source->close();
    window->close();
    QTRY_VERIFY(source.isNull() && window.isNull());
}

void ReaderChecks::linkedTabsUnsplitWithoutClosingReaders() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    ReaderWindowFactory factory;
    QPointer<QQuickWindow> window(factory.createWindow());
    QVERIFY(window);
    window->resize(1210,800);
    auto *primary=readerSurfaceForTest(window);
    auto *first=paneSession(primary);
    openSplitFixture(root,dir,first,"Parked A");
    auto *parkedA=first->activeReader();
    openSplitFixture(root,dir,first,"Left");
    auto *a=first->activeReader();
    QVERIFY(settleReaderViewport(window));
    QVERIFY(currentWindowSplit(window));
    auto *secondary=secondarySurface(window);
    QPointer<WorkspaceController> second(paneSession(secondary));
    QVERIFY(second);
    openSplitFixture(root,dir,second,"Parked B");
    auto *parkedB=second->activeReader();
    openSplitFixture(root,dir,second,"Right");
    auto *b=second->activeReader();
    const auto aDoc=a->documentHandle(), bDoc=b->documentHandle();
    QVERIFY(settleReaderViewport(window,secondary));
    secondary->setProperty("fitting",false);
    secondary->setProperty("zoom",1.25);
    QVERIFY(QMetaObject::invokeMethod(secondary,"navigate",Q_ARG(QVariant,1),Q_ARG(QVariant,100)));
    QTRY_COMPARE(secondary->property("currentPage").toInt(),1);
    for (auto *reader : {a,b,parkedB}) {
        reader->submit("bookmark_create",{{"page",1},{"title","Unsaved bookmark"},{"yPt",20}});
        QTRY_VERIFY(!reader->pendingCommands() && reader->hasUnsavedChanges());
    }
    QVERIFY(settleReaderViewport(window,primary));
    QVERIFY(settleReaderViewport(window,secondary));
    const auto item=[&](const QString &name){return visualItem(window->contentItem(),name);};
    const auto click=[&](QQuickItem *target) {
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,target->mapToScene(target->boundingRect().center()).toPoint());
    };
    QTRY_VERIFY(item("tabSurface3") && item("splitLink"));
    const auto checkOrder=[&](const QList<ReaderController *> &readers) {
        for(int i=0;i<readers.size();++i) {
            auto *surface=item("tabSurface"+QString::number(i));
            QVERIFY(surface);
            QCOMPARE(surface->property("tabReader").value<ReaderController *>(),readers[i]);
        }
    };
    checkOrder({a,b,parkedA,parkedB});
    window->requestActivate();
    QTRY_COMPARE(QGuiApplication::focusWindow(),window.data());
    auto *background=item("tabSurface3");
    QTest::mouseClick(window,Qt::RightButton,Qt::NoModifier,background->mapToScene(background->boundingRect().center()).toPoint());
    auto *context=secondary->findChild<QObject *>("tabContextMenu");
    QVERIFY(context);
    QTRY_VERIFY(context->property("visible").toBool());
    QCOMPARE(context->property("owner").value<ReaderController *>(),parkedB);
    QCOMPARE(second->activeReader(),b);
    QTest::keyClick(window,Qt::Key_Escape);
    QTRY_VERIFY(!context->property("visible").toBool());
    click(item("tabSurface1"));
    QTRY_COMPARE(window->property("activeSession").value<WorkspaceController *>(),second.data());
    auto *link=item("splitLink");
    const auto boundary=item("readerTab0")->mapToScene(QPointF(item("readerTab0")->width()+2,0));
    QVERIFY(qAbs(link->mapToScene(link->boundingRect().center()).x()-boundary.x())<1);
    const auto sceneRect=[](QQuickItem *i){return i->mapRectToScene(i->boundingRect());};
    QVERIFY(item("linkedTabClose0") && item("linkedTabTitle1"));
    QVERIFY(sceneRect(item("linkedTabClose0")).right()<sceneRect(link).left());
    QVERIFY(sceneRect(item("linkedTabTitle1")).left()>sceneRect(link).right());
    click(link);
    QTRY_VERIFY(item("swapSplitPanes") && item("swapSplitPanes")->isVisible());
    if(qEnvironmentVariableIsSet("LYRA_READER_QT_UI_CAPTURE")) {
        QTest::qWait(100);
        QVERIFY(window->grabWindow().save(qEnvironmentVariable("LYRA_READER_QT_UI_CAPTURE")+"/linked.png"));
    }
    QTest::keyClick(window,Qt::Key_Escape);
    QTRY_COMPARE(window->activeFocusItem(),link);
    QVERIFY(!window->property("splitSwapped").toBool());
    QTest::keyClick(window,Qt::Key_Space);
    QTRY_VERIFY(item("swapSplitPanes") && item("swapSplitPanes")->isVisible());
    QTest::keyClick(window,Qt::Key_Return);
    QTRY_VERIFY(window->property("splitSwapped").toBool());
    QTRY_VERIFY(item("tabSurface3"));
    checkOrder({b,a,parkedB,parkedA});
    QCOMPARE(window->property("activeSession").value<WorkspaceController *>(),second.data());
    // Stale/incomplete lists and in-flight UI work must not detach any reader.
    QVERIFY(!first->reunitePane(second,{QVariant::fromValue(b)},b).isEmpty());
    secondary->setProperty("regionSelecting",true);
    QVERIFY(QMetaObject::invokeMethod(window,"unsplit"));
    QCOMPARE(secondarySurface(window),secondary);
    QCOMPARE(b->parent(),second.data());
    secondary->setProperty("regionSelecting",false);
    QVERIFY(settleReaderViewport(window,secondary));
    click(item("splitLink"));
    QTRY_VERIFY(item("unsplitTabs") && item("unsplitTabs")->isVisible());
    click(item("unsplitTabs"));
    QTRY_VERIFY(!secondarySurface(window) && second.isNull());
    QCOMPARE(first->activeReader(),b);
    QCOMPARE(first->tabs().size(),4);
    QVERIFY(settleReaderViewport(window));
    QTRY_COMPARE(primary->property("currentPage").toInt(),1);
    QCOMPARE(primary->property("zoom").toDouble(),1.25);
    QCOMPARE(a->documentHandle(),aDoc);
    QCOMPARE(b->documentHandle(),bDoc);
    QTRY_VERIFY(item("tabSurface3"));
    checkOrder({b,a,parkedB,parkedA});
    for(auto *reader : {a,b,parkedB}) {
        QCOMPARE(reader->parent(),first);
        QVERIFY(reader->hasUnsavedChanges());
        QFile original(root+"/tests/fixtures/multipage.pdf"),file(reader->fileUrl().toLocalFile());
        QVERIFY(original.open(QIODevice::ReadOnly) && file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(),original.readAll()+"%"+QFileInfo(file).completeBaseName().toUtf8()+"\n");
        reader->submit("marks_undo");
        QTRY_VERIFY(!reader->pendingCommands() && !reader->hasUnsavedChanges());
    }
    QVERIFY(window->close());
    QTRY_VERIFY(window.isNull());
}

void ReaderChecks::documentSplitCloseProtectsDirtyTabsAndSavesOnlyItsOwner_data() {
    QTest::addColumn<QString>("decision");for(const auto *decision:{"Save","Discard"})QTest::newRow(decision)<<QString(decision);
}
void ReaderChecks::documentSplitCloseProtectsDirtyTabsAndSavesOnlyItsOwner() {
    QFETCH(QString,decision);QTemporaryDir scratch;QVERIFY(scratch.isValid());
    const auto left=scratch.filePath("primary.pdf"),right=scratch.filePath("secondary.pdf");
    QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",left));QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",right));
    const auto bytes=[](const QString &path){QFile f(path);return f.open(QIODevice::ReadOnly)?f.readAll():QByteArray{};};const auto originalA=bytes(left),originalB=bytes(right);
    ReaderWindowFactory windows;QPointer<QQuickWindow> window(windows.createWindow());QVERIFY(window);auto *primary=readerSurfaceForTest(window);auto *first=paneSession(primary);
    first->openFile(QUrl::fromLocalFile(left));auto *a=first->activeReader();QTRY_VERIFY(a->pageCount()==1 && !a->pendingCommands());QVERIFY(settleReaderViewport(window));QVERIFY(currentWindowSplit(window));
    auto *secondary=secondarySurface(window);QPointer<WorkspaceController> second(paneSession(secondary));QVERIFY(second);second->openFile(QUrl::fromLocalFile(right));QPointer<ReaderController> b(second->activeReader());
    QTRY_VERIFY(b->pageCount()==3 && !b->pendingCommands());b->submit("bookmark_create",{{"page",1},{"title","Secondary saved bookmark"},{"yPt",20}});
    QTRY_VERIFY(!b->pendingCommands() && b->hasUnsavedChanges());QVERIFY(!first->releasePaneWorkspace(second));
    QVERIFY(QMetaObject::invokeMethod(window,"closeSplit"));auto *dialog=secondary->findChild<QObject *>("closeChangesConfirmation");QVERIFY(dialog);
    QTRY_VERIFY(dialog->property("opened").toBool());QVERIFY(clickDialogButton(window,dialog,"Cancel"));QTRY_VERIFY(!dialog->property("visible").toBool());
    QCOMPARE(secondarySurface(window),secondary);QVERIFY(window->isVisible());QVERIFY(b->hasUnsavedChanges());QCOMPARE(bytes(left),originalA);QCOMPARE(bytes(right),originalB);
    QVERIFY(QMetaObject::invokeMethod(window,"closeSplit"));QTRY_VERIFY(dialog->property("opened").toBool());QVERIFY(clickDialogButton(window,dialog,decision));
    QTRY_VERIFY_WITH_TIMEOUT(!secondarySurface(window) && second.isNull() && b.isNull(),15000);
    QVERIFY(window->isVisible());QCOMPARE(first->activeReader(),a);QCOMPARE(bytes(left),originalA);
    if(decision=="Discard")QCOMPARE(bytes(right),originalB);
    else {
        QVERIFY(bytes(right)!=originalB);ReaderController reopened;reopened.openFile(QUrl::fromLocalFile(right));
        QTRY_VERIFY(reopened.pageCount()==3 && !reopened.pendingCommands());const auto bookmarks=reopened.data().value("marks").toMap().value("bookmarks").toList();
        QVERIFY(!bookmarks.isEmpty());QCOMPARE(bookmarks.first().toMap().value("title").toString(),QString("Secondary saved bookmark"));
    }
    QVERIFY(window->close());QTRY_VERIFY(window.isNull());
}

void ReaderChecks::documentSplitPasswordAndNativeDialogsKeepTheWindowOwner() {
    QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|invalid context).*"));
    ReaderWindowFactory windows;QPointer<QQuickWindow> window(windows.createWindow());QVERIFY(window);auto *primary=readerSurfaceForTest(window);auto *first=paneSession(primary);
    first->openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));auto *a=first->activeReader();QTRY_VERIFY(a->pageCount()==1 && !a->pendingCommands());QVERIFY(settleReaderViewport(window));QVERIFY(currentWindowSplit(window));
    auto *secondary=secondarySurface(window);auto *second=paneSession(secondary);second->openFile(QUrl::fromLocalFile(root+"/tests/fixtures/password-inline-aes256.pdf"));auto *b=second->activeReader();
    QTRY_VERIFY(b->passwordRequired() && !b->loading());auto *prompt=secondary->findChild<QObject *>("pdfPasswordScreen");QVERIFY(prompt);QTRY_VERIFY(prompt->property("opened").toBool());
    QCOMPARE(prompt->property("width").toInt(),window->width());QCOMPARE(prompt->property("height").toInt(),window->height());
    QVERIFY(!primary->property("readerKeyboardEnabled").toBool());QVERIFY(!secondary->property("readerKeyboardEnabled").toBool());QCOMPARE(a->pageCount(),1);
    auto *field=secondary->findChild<QObject *>("pdfPasswordField");QVERIFY(field);field->setProperty("text","lyra-reader-test-password");QVERIFY(QMetaObject::invokeMethod(prompt,"submitPassword"));
    QTRY_VERIFY(b->pageCount()==1 && !b->pendingCommands() && !prompt->property("visible").toBool());
    QVERIFY(QMetaObject::invokeMethod(secondary,"showSettings"));auto *settings=secondary->findChild<QQuickWindow *>("settingsWindow");QVERIFY(settings);QTRY_VERIFY(settings->isVisible());QCOMPARE(settings->transientParent(),window.data());
    QVERIFY(settings->close());QTRY_VERIFY(!settings->isVisible());QVERIFY(QMetaObject::invokeMethod(window,"closeSplit"));QTRY_VERIFY(!secondarySurface(window));
    QVERIFY(settleReaderViewport(window));const auto original=a->documentHandle();const auto originalWidth=window->width();
    auto *tab=visualItem(window->contentItem(),"tabSurface0");QVERIFY(tab);
    tab->forceActiveFocus(Qt::TabFocusReason);
    QTest::keyClick(window,Qt::Key_Menu);
    auto *splitEntry=primary->findChild<QQuickItem *>("tabSplitCommand");QVERIFY(splitEntry);
    QTRY_VERIFY(splitEntry->isVisible() && splitEntry->isEnabled());
    QCOMPARE(splitEntry->property("text").toString(),QString("Split View…"));
    QTest::keyClick(window,Qt::Key_Down);
    QTest::keyClick(window,Qt::Key_Down);
    QTRY_VERIFY(splitEntry->property("highlighted").toBool());
    QTest::keyClick(window,Qt::Key_Return);
    auto *picker=window->findChild<QObject *>("splitDocumentPicker");QVERIFY(picker);QTRY_VERIFY(picker->property("visible").toBool());
    QVERIFY(QMetaObject::invokeMethod(picker,"reject"));QTRY_VERIFY(!picker->property("visible").toBool());QVERIFY(!secondarySurface(window));QCOMPARE(window->width(),originalWidth);QCOMPARE(a->documentHandle(),original);
    QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto invalid=scratch.filePath("invalid.pdf");{QFile file(invalid);QVERIFY(file.open(QIODevice::WriteOnly));file.write("synthetic invalid PDF bytes");}
    QVERIFY(QMetaObject::invokeMethod(window,"beginSplitDocument",Q_ARG(QVariant,QUrl::fromLocalFile(invalid))));
    QTRY_VERIFY_WITH_TIMEOUT(!secondarySurface(window) && window->property("splitIntent").isNull(),10000);QCOMPARE(a->documentHandle(),original);QCOMPARE(window->width(),originalWidth);
    const auto locked=QUrl::fromLocalFile(root+"/tests/fixtures/password-inline-aes256.pdf");QVERIFY(QMetaObject::invokeMethod(window,"beginSplitDocument",Q_ARG(QVariant,locked)));
    QTRY_VERIFY(secondarySurface(window));secondary=secondarySurface(window);second=paneSession(secondary);b=second->activeReader();QTRY_VERIFY(b->passwordRequired() && !b->loading());
    prompt=secondary->findChild<QObject *>("pdfPasswordScreen");QVERIFY(prompt);QTRY_VERIFY(prompt->property("opened").toBool());QVERIFY(window->property("splitMode").toString().isEmpty());QCOMPARE(window->width(),originalWidth);
    QVERIFY(QMetaObject::invokeMethod(prompt,"cancelOpen"));QTRY_VERIFY(!secondarySurface(window));QCOMPARE(a->documentHandle(),original);
    QVERIFY(settleReaderViewport(window));QVERIFY(QMetaObject::invokeMethod(window,"beginSplitDocument",Q_ARG(QVariant,QUrl::fromLocalFile(root+"/tests/fixtures/multipage.pdf"))));
    QElapsedTimer opened;opened.start();while(window->property("splitMode").toString().isEmpty() && opened.elapsed()<10000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents,10);auto *confirm=window->findChild<QObject *>("splitCurrentWindowDialog");
        if(confirm && confirm->property("opened").toBool())QMetaObject::invokeMethod(confirm,"accept");QThread::msleep(1);
    }
    QCOMPARE(window->property("splitMode").toString(),QString("document"));QVERIFY(secondarySurface(window));QCOMPARE(paneSession(secondarySurface(window))->activeReader()->pageCount(),3);QCOMPARE(a->documentHandle(),original);
    QVERIFY(QMetaObject::invokeMethod(window,"closeSplit"));QTRY_VERIFY(!secondarySurface(window));QVERIFY(window->close());QTRY_VERIFY(window.isNull());
}

void ReaderChecks::documentSplitQuitCollectsBothRealPanes() {
    QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto left=scratch.filePath("quit-primary.pdf"),right=scratch.filePath("quit-secondary.pdf");
    QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",left));QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",right));
    ReaderWindowFactory windows;QPointer<QQuickWindow> window(windows.createWindow());QVERIFY(window);auto *primary=readerSurfaceForTest(window);auto *first=paneSession(primary);
    first->openFile(QUrl::fromLocalFile(left));QTRY_VERIFY(first->activeReader()->pageCount()==1 && !first->activeReader()->pendingCommands());QVERIFY(settleReaderViewport(window));QVERIFY(currentWindowSplit(window));
    auto *secondary=secondarySurface(window);auto *second=paneSession(secondary);second->openFile(QUrl::fromLocalFile(right));QTRY_VERIFY(second->activeReader()->pageCount()==3 && !second->activeReader()->pendingCommands());
    first->activeReader()->submit("bookmark_create",{{"page",0},{"title","Primary quit save"},{"yPt",20}});
    second->activeReader()->submit("bookmark_create",{{"page",1},{"title","Secondary quit save"},{"yPt",20}});
    QTRY_VERIFY(!first->activeReader()->pendingCommands() && !second->activeReader()->pendingCommands());
    auto *quit=first->quitCoordinator();const auto cleanup=qScopeGuard([&]{quit->cancel();});QSignalSpy accepted(quit,&QuitCoordinator::accepted);
    second->requestQuit();QTRY_COMPARE(quit->phase(),QString("prompt"));QCOMPARE(quit->documents().size(),2);QCOMPARE(quit->owner(),second);QVERIFY(window->contentItem()->isEnabled());
    quit->cancel();QVERIFY(window->isVisible());QVERIFY(first->activeReader()->hasUnsavedChanges() && second->activeReader()->hasUnsavedChanges());
    second->requestQuit();QTRY_COMPARE(quit->phase(),QString("prompt"));quit->decide("save");QTRY_COMPARE_WITH_TIMEOUT(accepted.count(),1,15000);QTRY_VERIFY(window.isNull());
    for(const auto &entry:{qMakePair(left,QString("Primary quit save")),qMakePair(right,QString("Secondary quit save"))}) {
        ReaderController reopened;reopened.openFile(QUrl::fromLocalFile(entry.first));QTRY_VERIFY(!reopened.loading() && reopened.pageCount()>0 && !reopened.pendingCommands());
        const auto marks=reopened.data().value("marks").toMap().value("bookmarks").toList();QVERIFY(!marks.isEmpty());QCOMPARE(marks.first().toMap().value("title").toString(),entry.second);
    }
}

void ReaderChecks::documentSplitFrozenPreviewsAndTransfersKeepTheirOwners() {
    QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|invalid context).*"));
    ReaderWindowFactory windows;QPointer<QQuickWindow> window(windows.createWindow());QVERIFY(window);auto *primary=readerSurfaceForTest(window);auto *first=paneSession(primary);
    const QUrl fixture=QUrl::fromLocalFile(root+"/tests/fixtures/numeric-citations.pdf");first->openFile(fixture);auto *a=first->activeReader();QTRY_VERIFY(a->pageCount()==2 && !a->pendingCommands());QVERIFY(settleReaderViewport(window));QVERIFY(currentWindowSplit(window));
    auto *secondary=secondarySurface(window);QPointer<WorkspaceController> second(paneSession(secondary));second->openFile(fixture);auto *b=second->activeReader();QTRY_VERIFY(b->pageCount()==2 && !b->pendingCommands());
    QList<QPointer<QQuickWindow>> previews;QList<std::weak_ptr<NativeRasterSource>> leases;
    for(const auto &entry:{qMakePair(first,primary),qMakePair(second.data(),secondary)}) {
        auto *reader=entry.first->activeReader();reader->submit("citations",{{"page",0}});QTRY_COMPARE(reader->pendingCommands(),0);
        const auto hits=reader->data().value("citations").toList();QVERIFY(!hits.isEmpty());const auto hit=hits.first().toMap();auto *preview=entry.first->preview();
        preview->openAt(reader,0,hit.value("x_pt").toDouble()+hit.value("width_pt").toDouble()/2,hit.value("y_pt").toDouble()+hit.value("height_pt").toDouble()/2,100,100,1);
        QTRY_VERIFY(preview->visible());preview->openWindow();QPointer<QQuickWindow> auxiliary=entry.second->findChild<QQuickWindow *>("pdfPreviewWindow");QVERIFY(auxiliary);QTRY_VERIFY(auxiliary->isVisible());QCOMPARE(auxiliary->transientParent(),window.data());
        auto *frozen=auxiliary->property("previewReader").value<ReaderController *>();QVERIFY(frozen);leases.append(frozen->renderSource());previews.append(auxiliary);
    }
    QVERIFY(previews[0]!=previews[1]);QVERIFY(QMetaObject::invokeMethod(window,"swapSplitPanes"));QVERIFY(previews[0]->isVisible() && previews[1]->isVisible());
    QVERIFY(QMetaObject::invokeMethod(window,"closeSplit"));QTRY_VERIFY(!secondarySurface(window) && second.isNull() && previews[1].isNull());QTRY_VERIFY(leases[1].expired());
    QVERIFY(previews[0] && previews[0]->isVisible() && !leases[0].expired());QCOMPARE(first->activeReader(),a);
    QVERIFY(previews[0]->close());QTRY_VERIFY(!previews[0]->isVisible());first->preview()->close();
    QVERIFY(currentWindowSplit(window));secondary=secondarySurface(window);second=paneSession(secondary);second->openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));b=second->activeReader();QTRY_VERIFY(b->pageCount()==1 && !b->pendingCommands());
    auto *destination=windows.createWindow();QVERIFY(destination);auto *target=paneSession(readerSurfaceForTest(destination));
    QCOMPARE(first->tabTransferTargets().size(),1);QCOMPARE(second->tabTransferTargets().size(),1);
    QCOMPARE(first->tabTransferTargets().first().toMap().value("windowId").toString(),target->windowTransferId());
    QVERIFY(QMetaObject::invokeMethod(secondary,"saveReadingPosition"));
    const auto transferable=[&]{QVariant reason;return QMetaObject::invokeMethod(secondary,"tabTransferUiBlockReason",Q_RETURN_ARG(QVariant,reason)) && reason.toString().isEmpty();};
    QTRY_VERIFY(transferable());QCOMPARE(second->transferActiveTabTo(target),QString{});
    QVERIFY(QMetaObject::invokeMethod(secondary,"closeAfterTabTransfer"));QTRY_VERIFY(!secondarySurface(window));QVERIFY(window->isVisible());QCOMPARE(target->activeReader(),b);QCOMPARE(first->activeReader(),a);
    QVERIFY(destination->close());QVERIFY(window->close());QTRY_VERIFY(window.isNull());
}

void ReaderChecks::lyraSplitKeepsTheOriginalAssistantAndNeverSendsDuringRelocation_data() {
    QTest::addColumn<bool>("drawerOpen");QTest::addColumn<bool>("running");QTest::addColumn<bool>("ownedSummary");
    QTest::newRow("from-drawer")<<true<<false<<false;QTest::newRow("from-hidden-drawer")<<false<<false<<false;
    QTest::newRow("running-from-drawer")<<true<<true<<false;QTest::newRow("running-from-hidden-drawer")<<false<<true<<false;
    QTest::newRow("owned-summary-from-hidden-drawer")<<false<<false<<true;
}
void ReaderChecks::lyraSplitKeepsTheOriginalAssistantAndNeverSendsDuringRelocation() {
    QFETCH(bool,drawerOpen);QFETCH(bool,running);QFETCH(bool,ownedSummary);QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign|Required property|No such signal|Detected function).*"));
    ReadingPreferenceGuard preferences;MockChatServer server;QVERIFY(server.listen());ReaderWindowFactory windows;QPointer<QQuickWindow> window(windows.createWindow());QVERIFY(window);auto *primary=readerSurfaceForTest(window);auto *session=paneSession(primary);
    primary->setProperty("reduceMotion",true);session->openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));auto *reader=session->activeReader();QTRY_VERIFY(reader->pageCount()==1 && !reader->pendingCommands());QVERIFY(settleReaderViewport(window));
    if(ownedSummary) {
        primary->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic-owned-split"},{"reasoningMode","default"},{"reasoningEncoding","none"}});
        QVERIFY(session->chatGptAccounts()->refreshConnection());QVERIFY(currentWindowSplit(window,"lyra"));
        auto *panel=primary->findChild<QObject *>("aiPanel"),*flow=primary->findChild<QObject *>("aiSummaryWorkflow");QVERIFY(panel && flow);
        const auto cleanup=qScopeGuard([&]{if(flow)QMetaObject::invokeMethod(flow,"cancel",Q_ARG(QVariant,QVariant{}),Q_ARG(QVariant,QVariant{}));});
        QVERIFY(QMetaObject::invokeMethod(panel,"prepareTask",Q_ARG(QVariant,true)));QTRY_COMPARE(reader->pendingCommands(),0);
        const auto plan=reader->aiState().value("plan").toMap();QVERIFY2(!plan.value("summary_review").toString().isEmpty(),qPrintable(reader->aiState().value("status").toString()));
        QVariant approved;QVERIFY(QMetaObject::invokeMethod(flow,"approve",Q_RETURN_ARG(QVariant,approved),Q_ARG(QVariant,QVariant::fromValue(reader)),Q_ARG(QVariant,plan)));QVERIFY(approved.toBool());
        const auto scope=reader->documentReading().value("summary_owner").toString();QVERIFY(!scope.isEmpty());QCOMPARE(server.requests.size(),0);
        QVERIFY(QMetaObject::invokeMethod(window,"closeSplit"));QTRY_COMPARE(window->property("splitMode").toString(),QString{});
        QVERIFY(primary->property("aiPanelVisible").toBool());QCOMPARE(reader->documentReading().value("summary_owner").toString(),scope);QCOMPARE(reader->aiState().value("plan").toMap(),plan);QCOMPARE(server.requests.size(),0);
        QVERIFY(QMetaObject::invokeMethod(flow,"cancel",Q_ARG(QVariant,QVariant{}),Q_ARG(QVariant,QVariant{})));QTRY_VERIFY(reader->documentReading().value("summary_owner").toString().isEmpty());
        return;
    }
    reader->setAiInput("view","translation");reader->setAiInput("question","Unsent split draft");primary->setProperty("aiPanelVisible",drawerOpen);
    reader->prepareAi({{"action","TranslateSelection"},{"current_page",0},{"base_url",server.baseUrl()},{"model","synthetic-split"},{"language","Spanish"},
                       {"reasoning_mode","default"},{"reasoning_encoding","none"},{"document_knowledge_pages",QVariantList{}},{"selection",QVariantMap{{"page",0},{"start",0},{"end",38}}}});
    QTRY_VERIFY(!reader->pendingCommands());const auto plan=reader->aiState().value("plan").toMap();QVERIFY2(!plan.isEmpty(),qPrintable(reader->aiState().value("status").toString()));
    if(running) {
        server.responses.append({{MockChatServer::delta({{"content","Synthetic held partial"}}),QByteArray("data: [DONE]\n\n")},20,200,true});
        QVERIFY(reader->startAi("local",plan));QTRY_COMPARE(server.requests.size(),1);
        QTRY_VERIFY(reader->aiState().value("running").toBool() && reader->aiState().value("output").toString().contains("held partial"));
    }
    const int sent=running?1:0;
    auto *panel=primary->findChild<QObject *>("aiPanel"),*surface=primary->property("assistantSurface").value<QObject *>(),*notes=primary->findChild<QObject *>("readingNotesSidebar");QVERIFY(panel && surface && notes);
    const auto count=WorkspaceController::allWorkspaces().size();const auto handle=reader->documentGeneration();
    auto *move=primary->findChild<QQuickItem *>("moveLyraToSplit");
    QVERIFY(move);
    if(drawerOpen) {
        QTRY_VERIFY(move->isVisible() && move->isEnabled());
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,move->mapToScene(move->boundingRect().center()).toPoint());
    }
    QVERIFY(currentWindowSplit(window,"lyra",drawerOpen));
    QVERIFY(!move->isVisible());
    QVERIFY(!secondarySurface(window));QCOMPARE(WorkspaceController::allWorkspaces().size(),count);QCOMPARE(primary->findChild<QObject *>("aiPanel"),panel);QCOMPARE(primary->findChild<QObject *>("readingNotesSidebar"),notes);
    auto *body=window->findChild<QQuickItem *>("lyraSplitBody");QVERIFY(body);QCOMPARE(qobject_cast<QQuickItem *>(surface)->parentItem(),body);QVERIFY(panel->property("visible").toBool());
    QCOMPARE(reader->aiState().value("plan").toMap(),plan);QCOMPARE(reader->aiState().value("input").toMap().value("question").toString(),QString("Unsent split draft"));QCOMPARE(reader->documentGeneration(),handle);QCOMPARE(server.requests.size(),sent);
    if (drawerOpen) {
        QVERIFY(QMetaObject::invokeMethod(primary, "showPerformancePanel"));
        QVERIFY(primary->property("performancePanelVisible").toBool());
        QVERIFY(panel->property("visible").toBool());
    }
    QVERIFY(QMetaObject::invokeMethod(window,"closeSplit"));QTRY_COMPARE(window->property("splitMode").toString(),QString{});QCOMPARE(primary->property("aiPanelVisible").toBool(),drawerOpen);
    QVERIFY(!primary->property("performancePanelVisible").toBool());
    if (drawerOpen) QTRY_VERIFY(panel->property("visible").toBool());
    QCOMPARE(qobject_cast<QQuickItem *>(surface)->parentItem(),primary->property("assistantHome").value<QQuickItem *>());QCOMPARE(reader->aiState().value("plan").toMap(),plan);QCOMPARE(server.requests.size(),sent);
    QVERIFY(currentWindowSplit(window,"lyra"));QVERIFY(QMetaObject::invokeMethod(primary,"showAiPanel",Q_ARG(QVariant,false)));QTRY_COMPARE(window->property("splitMode").toString(),QString{});QVERIFY(!primary->property("aiPanelVisible").toBool());QCOMPARE(server.requests.size(),sent);
    if(running) {
        QVERIFY(reader->aiState().value("running").toBool());reader->cancelAi();
        QTRY_VERIFY(!reader->aiState().value("running").toBool());QCOMPARE(server.requests.size(),sent);
    }
    window->close();QTRY_VERIFY_WITH_TIMEOUT(window.isNull(),15000);
}


void ReaderChecks::splitDocumentSelectionsKeepCopyMarkupAndCancellationWithTheirPane() {
    QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|invalid context|Cannot assign|Unable to assign|Mouse event.*outside target window).*"));
    ReadingPreferenceGuard preferences;QTemporaryDir scratch;QVERIFY(scratch.isValid());
    const auto left=scratch.filePath("primary-selection.pdf"),right=scratch.filePath("secondary-selection.pdf");
    QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",left));
    QVERIFY(QFile::copy(QCoreApplication::applicationDirPath()+"/fixtures/qt-nine-pages.pdf",right));
    ReaderWindowFactory windows;QPointer<QQuickWindow> window(windows.createWindow());QVERIFY(window);
    window->resize(1201,821);auto *primary=readerSurfaceForTest(window);auto *first=paneSession(primary);
    first->openFile(QUrl::fromLocalFile(left));auto *a=first->activeReader();
    QTRY_VERIFY(a->pageCount()==3 && !a->loading() && !a->pendingCommands());QVERIFY(settleReaderViewport(window));
    QVERIFY(currentWindowSplit(window));auto *secondary=secondarySurface(window);auto *second=paneSession(secondary);
    second->openFile(QUrl::fromLocalFile(right));QPointer<ReaderController> b(second->activeReader());
    QTRY_VERIFY(b->pageCount()==9 && !b->loading() && !b->pendingCommands());
    for(auto *pane:{primary,secondary}) {
        auto *reader=paneSession(pane)->activeReader();pane->setProperty("reduceMotion",true);
        QVERIFY(settleReaderViewport(window,pane));pane->setProperty("fitting",false);pane->setProperty("zoom",.24);
        QVERIFY(QMetaObject::invokeMethod(pane,"navigate",Q_ARG(QVariant,0),Q_ARG(QVariant,0)));
        reader->requestText(0);reader->requestText(1);QTRY_VERIFY(reader->textPages().contains("0") && reader->textPages().contains("1"));
        QVERIFY(settleReaderViewport(window,pane));QVERIFY(QMetaObject::invokeMethod(pane,"saveReadingPosition"));
    }
    const auto point=[&](QObject *pane,int page) {
        auto *reader=paneSession(pane)->activeReader();auto *sheet=visualItem(qobject_cast<QQuickItem *>(pane),"pdfPage"+QString::number(page));
        if(!sheet)return QPoint(-1,-1);
        for(const auto &value:reader->textPages().value(QString::number(page)).toMap().value("chars").toList()) {
            const auto c=value.toMap();const auto w=c.value("width_pt").toDouble(),h=c.value("height_pt").toDouble();
            if(w>1 && h>1)return sheet->mapToScene(QPointF(c.value("x_pt").toDouble()+w/2,c.value("y_pt").toDouble()+h/2)*pane->property("zoom").toDouble()).toPoint();
        }
        return QPoint(-1,-1);
    };
    window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window.data());QStringList copied;
    for(auto *pane:{primary,secondary}) {
        auto *reader=paneSession(pane)->activeReader();auto *other=pane==primary ? b.data():a;
        auto *grab=pane->findChild<SelectionGrabber *>("documentSelectionPointer");QVERIFY(grab);
        QTRY_VERIFY(point(pane,0).x()>0 && point(pane,1).y()>point(pane,0).y());
        QVERIFY(settleReaderViewport(window,pane));
        auto *area=visualItem(qobject_cast<QQuickItem *>(pane),"readingArea");QVERIFY(area);
        const auto clip=area->mapRectToScene(area->boundingRect()).intersected(QRectF(QPointF(),QSizeF(window->size())));
        QVERIFY(clip.contains(point(pane,0)) && clip.contains(point(pane,1)));
        const auto pressedZoom=pane->property("zoom").toDouble();
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,point(pane,0));QTRY_VERIFY(grab->pressed());
        QCOMPARE(pane->property("zoom").toDouble(),pressedZoom);
        QCOMPARE(window->property("activeSession").value<WorkspaceController *>(),paneSession(pane));
        QTest::mouseMove(window,point(pane,1),20);
        QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,point(pane,1));
        QTRY_VERIFY(!grab->pressed() && !pane->property("selectionPointerPending").toBool() && !reader->documentSelection().value("pending").toBool());
        // Optional shared margin evidence may refresh the first multi-page result.
        // Let that publication settle; do not repeat Copy or another user action.
        QTest::qWait(80);QTRY_VERIFY(!reader->documentSelection().value("pending").toBool());
        const auto selection=reader->documentSelection().value("selection").toMap();
        QCOMPARE(selection.value("fragments").toList().size(),2);const auto expected=selection.value("text").toString();QVERIFY(!expected.isEmpty());
        QTest::keyClick(window,Qt::Key_C,Qt::ControlModifier);QCOMPARE(QGuiApplication::clipboard()->text(),expected);copied.append(expected);
        QVERIFY(QMetaObject::invokeMethod(pane,"markSelection",Q_ARG(QVariant,"highlight")));
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        const auto marks=reader->data().value("marks").toMap().value("annotations").toList();QSet<int> pages;
        for(const auto &mark:marks)pages.insert(mark.toMap().value("page").toInt());QCOMPARE(pages,QSet<int>({0,1}));
        QVERIFY(other->data().value("marks").toMap().value("annotations").toList().isEmpty());
        reader->submit("marks_undo");QTRY_COMPARE(reader->pendingCommands(),0);
        QVERIFY(reader->data().value("marks").toMap().value("annotations").toList().isEmpty());
        QTRY_VERIFY(!reader->hasUnsavedChanges());QVERIFY(settleReaderViewport(window,pane));
        // The other pane's passage survives a mark/undo in this one.
        if(pane==secondary)QCOMPARE(a->documentSelection().value("selection").toMap().value("text").toString(),copied.first());
        {
            const QVariantMap range{{"page",0},{"start",0},{"end",0},{"anchorPage",0},{"anchorIndex",0},{"endPage",1},{"endIndex",0}};
            pane->setProperty("selection",range);QTRY_VERIFY(!reader->documentSelection().value("pending").toBool());
            copied[pane==primary?0:1]=reader->documentSelection().value("selection").toMap().value("text").toString();
        }
    }
    QVERIFY(copied[0]!=copied[1]);
    // Changing the command owner from a tab keeps tab keyboard navigation,
    // while Copy must use the passage belonging to that pane.
    for(auto *pane:{primary,secondary}) {
        auto *tab=visualItem(window->contentItem(),pane==primary?"tabSurface0":"tabSurface1");
        QVERIFY(tab);
        QCOMPARE(tab->property("tabReader").value<ReaderController *>(),paneSession(pane)->activeReader());
        const auto at=tab->mapToScene(QPointF(tab->width()/2,tab->height()/2)).toPoint();
        QVERIFY(QRect(QPoint(),window->size()).contains(at));
        const auto zoom=pane->property("zoom").toDouble();
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,at);
        QTRY_COMPARE(window->property("activeSession").value<WorkspaceController *>(),paneSession(pane));
        QCOMPARE(pane->property("zoom").toDouble(),zoom);
        QGuiApplication::clipboard()->setText("Copy did not reach the active pane");
        QTest::keyClick(window,Qt::Key_C,Qt::ControlModifier);
        QCOMPARE(QGuiApplication::clipboard()->text(),pane==primary ? copied[0]:copied[1]);
        QCOMPARE(window->activeFocusItem(),tab);
    }
    // A hidden PDF canvas cannot retain a relocation guard for a later real resize.
    secondary->setProperty("textViewVisible",true);
    QVERIFY(QMetaObject::invokeMethod(window,"activatePane",Q_ARG(QVariant,QVariant::fromValue(primary))));
    QVERIFY(QMetaObject::invokeMethod(window,"activatePane",Q_ARG(QVariant,QVariant::fromValue(secondary))));
    auto *canvas=secondary->property("documentCanvas").value<QObject *>();QVERIFY(canvas);
    QVERIFY(canvas->property("focusLayout").isNull() || canvas->property("focusLayout").value<QJSValue>().isNull());
    secondary->setProperty("textViewVisible",false);
    QPointer<SelectionGrabber> retiring=secondary->findChild<SelectionGrabber *>("documentSelectionPointer");QVERIFY(retiring);
    QVERIFY(QMetaObject::invokeMethod(secondary,"navigate",Q_ARG(QVariant,0),Q_ARG(QVariant,0)));
    QVERIFY(settleReaderViewport(window,secondary));
    const auto press=point(secondary,0);QVERIFY(QRect(QPoint(),window->size()).contains(press));
    QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,press);QTRY_VERIFY(retiring->pressed());
    b->requestDocumentSelection(0,0,8,5);
    QVERIFY(QMetaObject::invokeMethod(window,"closeSplit"));QTRY_VERIFY(!secondarySurface(window) && b.isNull() && retiring.isNull());
    QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,QPoint(2,2));QTest::qWait(80);
    QVERIFY(window->isVisible());QCOMPARE(first->activeReader(),a);
    QVERIFY(QMetaObject::invokeMethod(primary,"copySelection"));QCOMPARE(QGuiApplication::clipboard()->text(),copied.first());
    QVERIFY(a->data().value("marks").toMap().value("annotations").toList().isEmpty());
    QVERIFY(window->close());QTRY_VERIFY(window.isNull());
}

void ReaderChecks::assistantHistoryKeepsMountedDraftsAcrossPinnedAndOverlayLayouts_data() {
    QTest::addColumn<bool>("dark");QTest::newRow("light")<<false;QTest::newRow("dark")<<true;
}
void ReaderChecks::assistantHistoryKeepsMountedDraftsAcrossPinnedAndOverlayLayouts() {
    QFETCH(bool,dark);ReadingPreferenceGuard preferences;
    QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign|Cannot anchor|is not a function).*"));
    QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto oldCache=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");
    const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",oldCache);});qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",scratch.filePath("cache").toUtf8());
    const auto path=scratch.filePath("history-workspace.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",path));
    MockChatServer sentinel;QVERIFY(sentinel.listen());NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);
    auto *surface=readerSurfaceForTest(window);surface->setProperty("reduceMotion",true);surface->setProperty("appearance",dark?"dark":"light");
    surface->setProperty("aiSettings",QVariantMap{{"baseUrl",sentinel.baseUrl()},{"model","synthetic-history-only"}});
    view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==3 && !reader->pendingCommands());
    QVERIFY(QMetaObject::invokeMethod(surface,"openAiWorkspace",Q_ARG(QVariant,"chat")));
    auto *panel=surface->findChild<QObject *>("aiPanel");QVERIFY(panel);
    auto *frame=visualItem(window->contentItem(),"aiHistoryWorkspace"),*scrim=visualItem(window->contentItem(),"aiHistoryScrim");QVERIFY(frame && scrim);
    QPointer<QQuickItem> composer=visualItem(window->contentItem(),"aiQuestion");QVERIFY(composer);QTRY_VERIFY(composer->isVisible());
    window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);composer->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(composer->hasActiveFocus());
    for(const auto ch:QString("Synthetic retained history draft"))QTest::keyClick(window,ch.toLatin1());const auto draft=composer->property("text").toString();QCOMPARE(draft,QString("Synthetic retained history draft"));
    const auto cursor=composer->property("cursorPosition");QTRY_COMPARE(reader->pendingCommands(),0);
    QVERIFY(!frame->property("canPin").toBool());QVERIFY(QMetaObject::invokeMethod(panel,"openHistory"));QTRY_VERIFY(frame->property("expanded").toBool());QTRY_VERIFY(scrim->isVisible());
    QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(composer && composer==visualItem(window->contentItem(),"aiQuestion"));QCOMPARE(composer->property("text").toString(),draft);
    // A real outside click dismisses only the overlay and keeps the same editor.
    QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,scrim->mapToScene(QPointF(scrim->width()-8,20)).toPoint());QTRY_VERIFY(!scrim->isVisible());
    QCOMPARE(composer->property("cursorPosition"),cursor);QCOMPARE(composer->property("text").toString(),draft);
    QVERIFY(currentWindowSplit(window,"lyra"));window->resize(1900,950);QVERIFY(QMetaObject::invokeMethod(window,"resizeSplitPrimary",Q_ARG(QVariant,1000)));
    QTRY_VERIFY(frame->property("canPin").toBool());QTRY_VERIFY(frame->property("expanded").toBool());QVERIFY(!scrim->isVisible());
    QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(composer.data(),visualItem(window->contentItem(),"aiQuestion"));QCOMPARE(composer->property("text").toString(),draft);
    auto *drawer = visualItem(frame, "aiHistoryDrawer");
    auto *detail = visualItem(frame, "aiHistoryWorkspaceDetail");
    QVERIFY(drawer && detail);
    const auto expandedWidth = detail->width();
    QCOMPARE(drawer->width(), 190.);
    QCOMPARE(detail->x(), drawer->width());
    QVERIFY(!drawer->property("moving").toBool());
    // The pinned detail must follow the visible edge throughout the slide.
    for (const double progress : {.25, .5, .75}) {
        QVERIFY(drawer->setProperty("progressOverride", progress));
        QCOMPARE(drawer->width(), 190. * progress);
        QCOMPARE(detail->x(), drawer->width());
        QCOMPARE(detail->width() + detail->x(), frame->width());
    }
    QVERIFY(drawer->setProperty("progressOverride", -1.));
    QCOMPARE(detail->width(), expandedWidth);
    QVERIFY(QMetaObject::invokeMethod(panel,"openHistory"));QTRY_VERIFY(!frame->property("expanded").toBool());QVERIFY(visualItem(window->contentItem(),"aiHistoryWorkspaceDetail")->width()>expandedWidth+180);
    QVERIFY(QMetaObject::invokeMethod(surface,"openAiWorkspace",Q_ARG(QVariant,"summary")));QTRY_VERIFY(!frame->property("expanded").toBool());
    QVERIFY(QMetaObject::invokeMethod(panel,"openHistory"));QTRY_VERIFY(frame->property("expanded").toBool());QTRY_COMPARE(reader->pendingCommands(),0);
    QVERIFY(QMetaObject::invokeMethod(surface,"openAiWorkspace",Q_ARG(QVariant,"chat")));QTRY_VERIFY(!frame->property("expanded").toBool());
    QCOMPARE(composer.data(),visualItem(window->contentItem(),"aiQuestion"));QCOMPARE(composer->property("text").toString(),draft);
    window->resize(1100,850);QVERIFY(QMetaObject::invokeMethod(window,"resizeSplitPrimary",Q_ARG(QVariant,720)));QTRY_VERIFY(!frame->property("canPin").toBool());QVERIFY(!frame->property("expanded").toBool());
    QVERIFY(QMetaObject::invokeMethod(panel,"openHistory"));QTRY_VERIFY(scrim->isVisible());
    QVERIFY(drawer->setProperty("progressOverride", .5));
    QCOMPARE(drawer->width(), frame->property("columnWidth").toReal() / 2);
    QCOMPARE(detail->x(), 0.);
    QCOMPARE(detail->width(), frame->width());
    QVERIFY(drawer->setProperty("progressOverride", -1.));
    QVERIFY(QMetaObject::invokeMethod(panel,"dismissHistory"));QTRY_VERIFY(!scrim->isVisible());
    QVERIFY(QMetaObject::invokeMethod(window,"closeSplit"));QTRY_COMPARE(window->property("splitMode").toString(),QString{});
    QCOMPARE(composer.data(),visualItem(window->contentItem(),"aiQuestion"));QCOMPARE(composer->property("text").toString(),draft);QCOMPARE(sentinel.requests.size(),0);
}

void ReaderChecks::readerEscapeDismissesTheLatestVisibleLayerAndFindLeavesFocusMode_data() {
    QTest::addColumn<bool>("dark");QTest::newRow("light")<<false;QTest::newRow("dark")<<true;
}
void ReaderChecks::readerEscapeDismissesTheLatestVisibleLayerAndFindLeavesFocusMode() {
    QFETCH(bool,dark);ReadingPreferenceGuard preferences;NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);
    QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign|is not a function).*"));
    auto *surface=readerSurfaceForTest(window);surface->setProperty("reduceMotion",true);surface->setProperty("appearance",dark?"dark":"light");window->resize(1500,900);
    view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/multipage.pdf"));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==3 && !reader->pendingCommands());
    window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);QVERIFY(QMetaObject::invokeMethod(surface,"focusReadingView"));
    QVERIFY(QMetaObject::invokeMethod(surface,"setSecondaryRow",Q_ARG(QVariant,"annotate"),Q_ARG(QVariant,false)));
    surface->setProperty("annotationTool","ink");QTest::keyClick(window,Qt::Key_Escape);QCOMPARE(surface->property("annotationTool").toString(),QString("select"));QCOMPARE(surface->property("secondaryRow").toString(),QString("annotate"));
    QTest::keyClick(window,Qt::Key_Escape);QCOMPARE(surface->property("secondaryRow").toString(),QString{});
    QVERIFY(QMetaObject::invokeMethod(surface,"setSecondaryRow",Q_ARG(QVariant,"lyra"),Q_ARG(QVariant,false)));
    QVERIFY(QMetaObject::invokeMethod(surface,"showAiPanel",Q_ARG(QVariant,true)));QVERIFY(surface->property("aiPanelVisible").toBool());
    surface->setProperty("searchQuery","Synthetic query");QTest::keyClick(window,Qt::Key_F,Qt::ControlModifier);QTRY_VERIFY(surface->property("searchVisible").toBool());
    QTRY_VERIFY((window->activeFocusItem() && QStringList{"searchField","panelSearchField"}.contains(window->activeFocusItem()->objectName())));
    QTest::keyClick(window,Qt::Key_Escape);QTRY_VERIFY(!surface->property("searchVisible").toBool());QCOMPARE(surface->property("searchQuery").toString(),QString{});QVERIFY(surface->property("aiPanelVisible").toBool());QCOMPARE(surface->property("secondaryRow").toString(),QString("lyra"));
    QTest::keyClick(window,Qt::Key_Escape);QTRY_VERIFY(!surface->property("aiPanelVisible").toBool());QCOMPARE(surface->property("secondaryRow").toString(),QString("lyra"));
    QTest::keyClick(window,Qt::Key_Escape);QCOMPARE(surface->property("secondaryRow").toString(),QString{});
    // Explicit closes remove their entry instead of reviving an older drawer.
    QVERIFY(QMetaObject::invokeMethod(surface,"setSecondaryRow",Q_ARG(QVariant,"export"),Q_ARG(QVariant,false)));
    QVERIFY(QMetaObject::invokeMethod(surface,"showAiPanel",Q_ARG(QVariant,true)));QVERIFY(QMetaObject::invokeMethod(surface,"showAiPanel",Q_ARG(QVariant,false)));
    QTest::keyClick(window,Qt::Key_Escape);QCOMPARE(surface->property("secondaryRow").toString(),QString{});QVERIFY(!surface->property("aiPanelVisible").toBool());
    surface->setProperty("overviewVisible",true);QVERIFY(QMetaObject::invokeMethod(surface,"setFocusReadingMode",Q_ARG(QVariant,true)));
    QTest::keyClick(window,Qt::Key_F,Qt::ControlModifier);QTRY_VERIFY(!surface->property("focusReadingMode").toBool());QVERIFY(!surface->property("overviewVisible").toBool());
    QTRY_VERIFY((window->activeFocusItem() && QStringList{"searchField","panelSearchField"}.contains(window->activeFocusItem()->objectName())));QTest::keyClick(window,Qt::Key_Escape);
    QVERIFY(QMetaObject::invokeMethod(surface,"openAiWorkspace",Q_ARG(QVariant,"chat")));auto *question=visualItem(window->contentItem(),"aiQuestion");QVERIFY(question);question->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(question->hasActiveFocus());
    QInputMethodEvent composition(QString("synthetic composition"),{});QCoreApplication::sendEvent(question,&composition);QTRY_VERIFY(question->property("inputMethodComposing").toBool());
    QVERIFY(QMetaObject::invokeMethod(surface,"cancelReadingInteraction"));QVERIFY(surface->property("aiPanelVisible").toBool());QVERIFY(question->property("inputMethodComposing").toBool());
    QInputMethodEvent stop;QCoreApplication::sendEvent(question,&stop);QTRY_VERIFY(!question->property("inputMethodComposing").toBool());
    QVERIFY(QMetaObject::invokeMethod(surface,"showAiPanel",Q_ARG(QVariant,false)));QTRY_COMPARE(reader->pendingCommands(),0);
}
void ReaderChecks::readerCloseKeysUseTheActivePaneAndProtectDirtyTabs() {
    ReadingPreferenceGuard preferences;QTemporaryDir scratch;QVERIFY(scratch.isValid());
    const auto left=scratch.filePath("keys-primary.pdf"),right=scratch.filePath("keys-secondary.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",left));QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",right));
    ReaderWindowFactory windows;QPointer<QQuickWindow> window(windows.createWindow());QVERIFY(window);auto *primary=readerSurfaceForTest(window);auto *first=paneSession(primary);first->openFile(QUrl::fromLocalFile(left));auto *a=first->activeReader();QTRY_VERIFY(a->pageCount()==1 && !a->pendingCommands());
    // Opening the file finishes before the restored viewport and paper plan.
    // Wait for admission, then request the split exactly once.
    QVERIFY(settleReaderViewport(window,primary));
    auto splitBlockReason=[&] {
        QVariant reason;
        if(!QMetaObject::invokeMethod(primary,"splitUiBlockReason",Q_RETURN_ARG(QVariant,reason)))
            return QString("Unable to query split readiness");
        return reason.toString();
    };
    QTRY_COMPARE(splitBlockReason(),QString{});
    QVERIFY(currentWindowSplit(window));QPointer<QObject> secondary=secondarySurface(window);auto *second=paneSession(secondary);QVERIFY(second);second->openFile(QUrl::fromLocalFile(right));QPointer<ReaderController> b(second->activeReader());QTRY_VERIFY(b->pageCount()==3 && !b->pendingCommands());
    primary->setProperty("reduceMotion",true);secondary->setProperty("reduceMotion",true);
    QVERIFY(QMetaObject::invokeMethod(primary,"setSecondaryRow",Q_ARG(QVariant,"export"),Q_ARG(QVariant,false)));QVERIFY(QMetaObject::invokeMethod(secondary,"setSecondaryRow",Q_ARG(QVariant,"annotate"),Q_ARG(QVariant,false)));
    QVERIFY(QMetaObject::invokeMethod(window,"activatePane",Q_ARG(QVariant,QVariant::fromValue(secondary.data()))));window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);QVERIFY(QMetaObject::invokeMethod(secondary,"focusReadingView"));
    QTest::keyClick(window,Qt::Key_Escape);QCOMPARE(secondary->property("secondaryRow").toString(),QString{});QCOMPARE(primary->property("secondaryRow").toString(),QString("export"));
    b->submit("bookmark_create",{{"page",1},{"title","Synthetic close protection"},{"yPt",20}});QTRY_VERIFY(!b->pendingCommands() && b->hasUnsavedChanges());
    QTest::keyClick(window,Qt::Key_W,Qt::ControlModifier);auto *dialog=secondary->findChild<QObject *>("closeChangesConfirmation");QVERIFY(dialog);QTRY_VERIFY(dialog->property("opened").toBool());QVERIFY(clickDialogButton(window,dialog,"Cancel"));QTRY_VERIFY(!dialog->property("visible").toBool());QCOMPARE(second->tabs().size(),1);QCOMPARE(first->activeReader(),a);
    window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);QVERIFY(QMetaObject::invokeMethod(secondary,"focusReadingView"));QTest::keyClick(window,Qt::Key_W,Qt::ControlModifier);QTRY_VERIFY(dialog->property("opened").toBool());QVERIFY(clickDialogButton(window,dialog,"Discard"));QTRY_VERIFY(b.isNull());QCOMPARE(first->activeReader(),a);QVERIFY(window->isVisible());
    QVERIFY(secondary);QCOMPARE(second->tabs().size(),1);QCOMPARE(second->activeReader()->pageCount(),0);QVERIFY(QMetaObject::invokeMethod(secondary,"closeCurrentTabOrWindow"));QTRY_VERIFY(!window->property("activeSecondary").toBool());QCOMPARE(first->activeReader(),a);
    QVERIFY(QMetaObject::invokeMethod(window,"closeSplit"));QTRY_VERIFY(!secondarySurface(window));first->showHome();QCOMPARE(first->activeIndex(),-1);QVERIFY(QMetaObject::invokeMethod(primary,"focusReadingView"));
    QTest::keyClick(window,Qt::Key_W,Qt::ControlModifier);QTRY_COMPARE(first->activeReader(),a);QVERIFY(window->isVisible());
    QTest::keyClick(window,Qt::Key_W,Qt::ControlModifier);QTRY_COMPARE(first->tabs().size(),1);QTRY_COMPARE(first->activeReader()->pageCount(),0);QVERIFY(window->isVisible());

    // QtTest can process target destruction between a key release and its
    // following modifier releases. Guard these events individually.
    QTest::keyPress(window,Qt::Key_W,Qt::ControlModifier);

    if(window)QTest::keyRelease(window,Qt::Key_W);

    if(window)QTest::keyRelease(window,Qt::Key_Control);
    QTRY_VERIFY(window.isNull());
}

void ReaderChecks::readerAcceleratorsRespectEditorsAndSplitOwnership() {
    QTest::failOnWarning(QRegularExpression(".*(TypeError:|ReferenceError:|Binding loop|Ambiguous shortcut|Unable to assign).*"));
    ReadingPreferenceGuard preferences;
    QTemporaryDir scratch;
    QVERIFY(scratch.isValid());
    const auto path = scratch.filePath("reader-keys.pdf");
    QVERIFY(QFile::copy(QCoreApplication::applicationDirPath() + "/fixtures/qt-nine-pages.pdf", path));
    ReaderWindowFactory windows;
    QPointer<QQuickWindow> window(windows.createWindow());
    QVERIFY(window);
    auto *primary = readerSurfaceForTest(window);
    primary->setProperty("reduceMotion", true);
    auto *first = paneSession(primary);
    first->openFile(QUrl::fromLocalFile(path));
    auto *reader = first->activeReader();
    QTRY_VERIFY(reader->pageCount() == 9 && !reader->pendingCommands());
    QVERIFY(settleReaderViewport(window));
    window->requestActivate();
    QTRY_COMPARE(QGuiApplication::focusWindow(), window.data());
    const auto key = [&](Qt::Key k, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        QTest::keyClick(window, k, Qt::ControlModifier | modifiers);
    };
    const auto focus = [&](QObject *pane) {
        QVERIFY(QMetaObject::invokeMethod(pane, "focusReadingView"));
        QTRY_VERIFY(pane->property("readerAccelerators").toBool());
    };
    focus(primary);
    key(Qt::Key_9, Qt::ShiftModifier);
    QTRY_COMPARE(primary->property("fitPreset").toString(), "page");
    key(Qt::Key_9);
    QTRY_COMPARE(primary->property("fitPreset").toString(), "width");
    auto *number = visualItem(window->contentItem(), "pageNumber");
    QVERIFY(number);
    number->forceActiveFocus();
    QTRY_VERIFY(number->hasActiveFocus());
    key(Qt::Key_Right);
    key(Qt::Key_3);
    key(Qt::Key_9, Qt::ShiftModifier);
    QCOMPARE(primary->property("currentPage").toInt(), 0);
    QCOMPARE(primary->property("layoutMode").toString(), "Continuous");
    QCOMPARE(primary->property("fitPreset").toString(), "width");

    focus(primary);
    key(Qt::Key_Right);
    QTRY_COMPARE(primary->property("currentPage").toInt(), 1);
    key(Qt::Key_Left);
    QTRY_COMPARE(primary->property("currentPage").toInt(), 0);
    key(Qt::Key_3);
    QTRY_COMPARE(primary->property("layoutMode").toString(), "Facing");
    key(Qt::Key_1);
    QTRY_COMPARE(primary->property("layoutMode").toString(), "Continuous");
    QVERIFY(settleReaderViewport(window));
    const bool sidebar = primary->property("sidebarVisible").toBool();
    key(Qt::Key_S, Qt::AltModifier);
    QTRY_COMPARE(primary->property("sidebarVisible").toBool(), !sidebar);
    key(Qt::Key_B);
    QTRY_COMPARE(primary->property("sidebarVisible").toBool(), sidebar);
    key(Qt::Key_F);
    QTRY_VERIFY(primary->property("searchVisible").toBool() && primary->property("readingTextInputActive").toBool());
    primary->setProperty("searchQuery", "Bench fixture");
    QVERIFY(QMetaObject::invokeMethod(primary, "runSearch"));
    QTRY_VERIFY(!reader->pendingCommands());
    QTRY_COMPARE(primary->property("searchIndex").toInt(), 0);
    key(Qt::Key_G);
    QTRY_COMPARE(primary->property("searchIndex").toInt(), 1);
    key(Qt::Key_G, Qt::ShiftModifier);
    QTRY_COMPARE(primary->property("searchIndex").toInt(), 0);
    QVERIFY(QMetaObject::invokeMethod(primary, "closeSearch"));
    focus(primary);
    auto *info = primary->findChild<QObject *>("documentInformationDialog");
    QVERIFY(info);
    key(Qt::Key_I, Qt::AltModifier);
    QTRY_VERIFY(info->property("opened").toBool());
    key(Qt::Key_3);
    QCOMPARE(primary->property("layoutMode").toString(), "Continuous");
    QVERIFY(QMetaObject::invokeMethod(info, "reject"));
    QTRY_VERIFY(!info->property("visible").toBool() && !reader->pendingCommands());
    focus(primary);
    QVERIFY(settleReaderViewport(window));
    const auto allowed = [&] {
        QVariant reason;
        return QMetaObject::invokeMethod(primary, "splitUiBlockReason", Q_RETURN_ARG(QVariant, reason))
            && reason.toString().isEmpty();
    };
    QTRY_VERIFY(allowed());
    auto *picker = window->findChild<QObject *>("splitDocumentPicker");
    QVERIFY(picker);
    key(Qt::Key_Backslash);
    QTRY_VERIFY(picker->property("visible").toBool());
    QVERIFY(QMetaObject::invokeMethod(picker, "reject"));
    QTRY_VERIFY(!picker->property("visible").toBool());
    window->requestActivate();
    QTRY_COMPARE(QGuiApplication::focusWindow(), window.data());
    focus(primary);
    QTRY_VERIFY(allowed());
    QVERIFY(currentWindowSplit(window));
    auto *other = secondarySurface(window);
    QVERIFY(other);
    paneSession(other)->openFile(QUrl::fromLocalFile(root + "/tests/fixtures/multipage.pdf"));
    auto *second = paneSession(other)->activeReader();
    QTRY_VERIFY(second->pageCount() == 3 && !second->pendingCommands());
    QVERIFY(settleReaderViewport(window, other));
    other->setProperty("reduceMotion", true);
    auto *pane = qobject_cast<QQuickItem *>(other);
    auto *area = visualItem(pane, "readingArea");
    QVERIFY(area);
    const auto hit = area->mapRectToScene(area->boundingRect())
        .intersected(pane->mapRectToScene(pane->boundingRect()));
    QVERIFY(!hit.isEmpty());
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, hit.center().toPoint());
    QTRY_VERIFY(other->property("readerAccelerators").toBool());
    QVERIFY(!primary->property("readerAccelerators").toBool());
    key(Qt::Key_3);
    QTRY_COMPARE(other->property("layoutMode").toString(), "Facing");
    QCOMPARE(primary->property("layoutMode").toString(), "Continuous");
    key(Qt::Key_Backslash, Qt::AltModifier | Qt::ShiftModifier);
    QTRY_VERIFY(window->property("splitSwapped").toBool());
    key(Qt::Key_Backslash, Qt::ShiftModifier);
    QTRY_VERIFY(!secondarySurface(window));
    QCOMPARE(first->activeReader(), second);
    QCOMPARE(first->tabs().size(), 2);
    QVERIFY(window->close());
    QTRY_VERIFY(window.isNull());
}

void ReaderChecks::readerMenuAndPagePillFollowTheActiveDocument() {
    QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign|Required property|No such signal|Detected function).*"));
    ReadingPreferenceGuard preferences;
    ReaderWindowFactory windows;
    QPointer<QQuickWindow> window(windows.createWindow());
    QVERIFY(window);
    window->resize(700, 480);
    window->requestActivate();
    QTRY_COMPARE(QGuiApplication::focusWindow(), window.data());
    auto *primary = readerSurfaceForTest(window);
    auto *session = paneSession(primary);
    QVERIFY(session);
    QVERIFY(!window->property("menuBar").value<QObject *>());
    QVERIFY(!primary->property("footer").value<QObject *>());
    auto *button = window->findChild<QQuickItem *>("lyraMenuButton");
    auto *menu = primary->findChild<QObject *>("lyraMenu");
    auto *pill = primary->findChild<QQuickItem *>("pagePill");
    auto *number = primary->findChild<QQuickItem *>("pageNumber");
    auto *area = primary->findChild<QQuickItem *>("readingArea");
    auto *tabs = primary->findChild<QQuickItem *>("readerTabRow");
    QVERIFY(button && menu && pill && number && area && tabs);
    const auto rect = [](QQuickItem *item) { return item->mapRectToScene(item->boundingRect()); };
    const auto click = [&](QQuickItem *item) {
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, rect(item).center().toPoint());
    };
    const auto capture = [&](const QString &name) {
        const auto path = qEnvironmentVariable("LYRA_READER_TOOLBAR_EVIDENCE");
        if (path.isEmpty()) return;
        QTest::qWait(100);
        QVERIFY(window->grabWindow().save(path + "-" + name + ".png"));
    };
    QTRY_VERIFY(button->isVisible() && !pill->isVisible());
    QCOMPARE(rect(tabs).top(), 0.);
    QTest::keyClick(window, Qt::Key_F10);
    QTRY_VERIFY(menu->property("opened").toBool());
    QTRY_COMPARE(menu->property("currentIndex").toInt(), 0);
    const auto checkAppMenu = [](QObject *popup) {
        QCOMPARE(popup->property("count").toInt(), 7);
        const QStringList expected{"Open File…", "Open Recent", "", "Settings…", "About LyraReader", "", "Quit LyraReader"};
        for (int row = 0; row < expected.size(); ++row) {
            QQmlExpression query(QQmlEngine::contextForObject(popup), popup,
                QStringLiteral("itemAt(%1)").arg(row));
            auto *item = query.evaluate().value<QObject *>();
            QVERIFY(item);
            QCOMPARE(item->property("text").toString(), expected.at(row));
        }
    };
    checkAppMenu(menu);
    QVERIFY(!primary->findChild<QObject *>("fileMenu"));
    QVERIFY(!primary->findChild<QObject *>("viewMenu"));
    capture("home-menu");
    QTest::keyClick(window, Qt::Key_Escape);
    QTRY_VERIFY(!menu->property("visible").toBool());
    QTRY_VERIFY(button->hasActiveFocus());
    session->openFile(QUrl::fromLocalFile(root + "/tests/fixtures/multipage.pdf"));
    auto *reader = session->activeReader();
    QTRY_VERIFY(reader->pageCount() == 3 && !reader->pendingCommands());
    QVERIFY(settleReaderViewport(window));
    QTRY_VERIFY(pill->isVisible());
    QCOMPARE(rect(area).bottom(), qreal(window->height()));
    QVERIFY(qAbs(rect(pill).center().x() - rect(area).center().x()) < 1);
    QCOMPARE(rect(area).bottom() - rect(pill).bottom(), 16.);
    const auto zoom = primary->property("zoom");
    QTest::keyClick(window, Qt::Key_L, Qt::ControlModifier);
    QTRY_VERIFY(number->hasActiveFocus());
    QTest::keyClick(window, Qt::Key_2);
    QTest::keyClick(window, Qt::Key_Return);
    QTRY_COMPARE(primary->property("currentPage").toInt(), 1);
    QTRY_COMPARE(pill->property("label").toString(), QString("2 / 3"));
    click(pill);
    QTRY_VERIFY(number->hasActiveFocus());
    QTest::keyClick(window, Qt::Key_3);
    QTest::keyClick(window, Qt::Key_Escape);
    QTRY_VERIFY(!number->hasActiveFocus());
    QCOMPARE(primary->property("currentPage").toInt(), 1);
    QCOMPARE(primary->property("zoom"), zoom);
    capture("page-pill");
    auto *status = primary->findChild<QQuickItem *>("operationStatusLabel");
    QVERIFY(status);
    primary->setProperty("operationStatus", "Example notification");
    QTRY_VERIFY(status->isVisible());
    QCOMPARE(status->property("text").toString(), QString("Example notification"));
    QCOMPARE(rect(area).bottom(), qreal(window->height()));
    primary->setProperty("operationStatus", "");
    QTRY_VERIFY(!status->isVisible());

    auto *recent = primary->findChild<QObject *>("openRecentMenu");
    QVERIFY(recent);
    QTRY_VERIFY(!session->recentDocuments().isEmpty());
    QTest::keyClick(window, Qt::Key_F10);
    QTRY_VERIFY(menu->property("opened").toBool());
    checkAppMenu(menu);
    capture("document-menu");
    QTest::keyClick(window, Qt::Key_Down);
    QTest::keyClick(window, Qt::Key_Right);
    QTRY_VERIFY(recent->property("opened").toBool());
    QTRY_VERIFY(recent->property("count").toInt() > 0);
    QTest::keyClick(window, Qt::Key_Return);
    QTRY_VERIFY(!menu->property("visible").toBool());
    QCOMPARE(session->activeReader(), reader);
    for (auto key : {Qt::Key_F, Qt::Key_V}) {
        QTest::keyClick(window, key, Qt::AltModifier);
        QCoreApplication::processEvents();
        QVERIFY(!menu->property("visible").toBool());
    }
    QVERIFY(QMetaObject::invokeMethod(primary, "toggleFocusReadingMode"));
    QTRY_VERIFY(!pill->isVisible() && !button->isVisible());
    QVERIFY(QMetaObject::invokeMethod(primary, "toggleFocusReadingMode"));
    QTRY_VERIFY(pill->isVisible() && button->isVisible());
    window->resize(1200, 800);
    QVERIFY(settleReaderViewport(window));
    session->openFile(QUrl::fromLocalFile(root + "/tests/fixtures/text-page.pdf"));
    auto *secondTab = session->activeReader();
    QTRY_VERIFY(secondTab->pageCount() == 1 && !secondTab->pendingCommands());
    QVERIFY(settleReaderViewport(window));
    auto *firstTab = visualItem(window->contentItem(), "tabSurface0");
    auto *info = primary->findChild<QQuickItem *>("tabDocumentInformation");
    auto *dialog = primary->findChild<QObject *>("documentInformationDialog");
    QVERIFY(firstTab && info && dialog);
    QTest::mouseClick(window, Qt::RightButton, Qt::NoModifier, firstTab->mapToScene({20,15}).toPoint());
    QTRY_VERIFY(info->isVisible() && info->isEnabled());
    QCOMPARE(session->activeReader(), secondTab);
    capture("tab-menu");
    click(info);
    QTRY_VERIFY(dialog->property("visible").toBool());
    QCOMPARE(session->activeReader(), reader);
    QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
    QTRY_VERIFY(!dialog->property("visible").toBool() && !reader->pendingCommands());
    QVERIFY(settleReaderViewport(window));
    QVERIFY(currentWindowSplit(window));
    auto *secondary = secondarySurface(window);
    QVERIFY(secondary);
    auto *other = paneSession(secondary);
    other->openFile(QUrl::fromLocalFile(root + "/tests/fixtures/text-page.pdf"));
    QTRY_COMPARE(other->activeReader()->pageCount(), 1);
    auto *secondPill = secondary->findChild<QQuickItem *>("pagePill");
    auto *secondMenu = secondary->findChild<QObject *>("lyraMenu");
    QVERIFY(secondPill && secondMenu);
    QTRY_VERIFY(secondPill->isVisible() && pill->isVisible());
    QCOMPARE(secondPill->property("label").toString(), QString("1 / 1"));
    QCOMPARE(window->findChildren<QQuickItem *>("lyraMenuButton").size(), 1);
    click(secondPill);
    QTRY_VERIFY(secondary->property("commandActive").toBool());
    QTest::keyClick(window, Qt::Key_Escape);
    click(button);
    QTRY_VERIFY(secondMenu->property("opened").toBool());
    QVERIFY(!menu->property("visible").toBool());
    checkAppMenu(secondMenu);
    capture("split-menu");
    QTest::keyClick(window, Qt::Key_Escape);
    QVERIFY(QMetaObject::invokeMethod(window, "closeSplit"));
    QTRY_VERIFY(!secondarySurface(window));
    QVERIFY(window->close());
}
