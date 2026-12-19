#include "ReadingPerformance.h"
#include "SelectionGrabber.h"
#include "ReaderChecksSupport.h"


QRectF nativeMathGlyphInk(const QTextDocument *document,const QString &glyph,int from) {
    const auto cursor=document->find(glyph,from);if(cursor.isNull())return QRectF{};
    const auto block=cursor.block();const auto *layout=block.layout();if(!layout)return QRectF{};
    const int offset=cursor.selectionStart()-block.position();const auto line=layout->lineForTextPosition(offset);if(!line.isValid())return QRectF{};
    const QFontMetricsF metrics(cursor.charFormat().font().resolve(document->defaultFont()));
    return metrics.tightBoundingRect(glyph).translated(document->documentLayout()->blockBoundingRect(block).topLeft()+QPointF(line.cursorToX(offset),line.y()+line.ascent()));
}

QObject *readerSurfaceForTest(QObject *object) {
    if(!object || !qobject_cast<QQuickWindow *>(object))return object;
    auto *surface=object->property("readerPane").value<QObject *>();
    return surface ? surface : object;
}

void registerReaderTypes() {
    qmlRegisterUncreatableType<ReaderController>("LyraReader",1,0,"ReaderController","Created by host");
    qmlRegisterType<ReadingScrollMemory>("LyraReader",1,0,"ReadingScrollMemory");
    qmlRegisterType<ReadingMarkdown>("LyraReader",1,0,"ReadingMarkdown");
    qmlRegisterType<ReadingTextGeometry>("LyraReader",1,0,"ReadingTextGeometry");
    qmlRegisterType<ReadingPerformance>("LyraReader",1,0,"ReadingPerformance");
    qmlRegisterType<ReadingTargets>("LyraReader",1,0,"ReadingTargets");
    qmlRegisterType<AnnotationPassageText>("LyraReader",1,0,"AnnotationPassageText");
    qmlRegisterType<ReadingSourceHighlight>("LyraReader",1,0,"ReadingSourceHighlight");
    qmlRegisterSingletonType<WheelPolicy>("LyraReader",1,0,"WheelPolicy",[](QQmlEngine *,QJSEngine *)->QObject *{return new WheelPolicy;});
    qmlRegisterType<AuditController>("LyraReader",1,0,"AuditController");
    qmlRegisterUncreatableType<ConnectionTestController>("LyraReader",1,0,"ConnectionTestController","Created by workspace");
    qmlRegisterType<NavigationController>("LyraReader",1,0,"NavigationController");
    qmlRegisterType<FileDialogNavigation>("LyraReader",1,0,"FileDialogNavigation");
    qmlRegisterType<DisplayCalibration>("LyraReader",1,0,"DisplayCalibration");
    qmlRegisterType<WindowGeometryActivity>("LyraReader",1,0,"WindowGeometryActivity");
    qmlRegisterType<AuxiliaryWindowPolicy>("LyraReader",1,0,"AuxiliaryWindowPolicy");
    qmlRegisterType<AuxiliaryWindowOwner>("LyraReader",1,0,"AuxiliaryWindowOwner");
    qmlRegisterType<PageItem>("LyraReader",1,0,"PdfPage");
    qmlRegisterType<CropItem>("LyraReader",1,0,"PdfCrop");
    qmlRegisterType<SelectionGrabber>("LyraReader",1,0,"SelectionGrabber");
    qmlRegisterType<ContentDragItem>("LyraReader",1,0,"ContentDragPreview");
    qmlRegisterType<AnnotationOverlay>("LyraReader",1,0,"PdfAnnotations");
}

// A real process boundary: no QObject destructors or cleanup can retire the crash fixture.
int quitRecoveryChild(int argc,char **argv) {
    if(argc!=5)return 2;
    const auto mode=QString::fromLocal8Bit(argv[2]),path=QString::fromLocal8Bit(argv[3]),cache=QString::fromLocal8Bit(argv[4]);
    qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",cache.toUtf8());
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    int count=1;QApplication application(count,argv);application.setQuitOnLastWindowClosed(false);
    QCoreApplication::setOrganizationName("LyraReaderChecks");QCoreApplication::setApplicationName("LyraReaderQuitChild");
    QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,cache+"/settings");
    QQuickStyle::setStyle("Fusion");registerReaderTypes();
    auto wait=[](const std::function<bool()> &ready){QElapsedTimer timer;timer.start();while(!ready() && timer.elapsed()<15000){QCoreApplication::processEvents(QEventLoop::AllEvents,10);QThread::msleep(1);}return ready();};
    NativeCorpus::Viewer view;if(!view.window)return 3;view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
    if(!wait([&]{return reader->pageCount()==3 && !reader->loading() && reader->pendingCommands()==0;}))return 4;
    reader->submit("bookmark_create",{{"page",0},{"title","Process-boundary bookmark"},{"yPt",20}});
    if(!wait([&]{return reader->pendingCommands()==0 && reader->hasUnsavedChanges();}))return 5;
    reader->submit("page_stage",{{"operation",QVariantMap{{"Rotate",QVariantMap{{"pages",QVariantList{1}},{"quarter_turns",1}}}}}});
    if(!wait([&]{return reader->pendingCommands()==0 && reader->data().value("marks").toMap().value("page_pending").toBool();}))return 6;
    if(mode=="crash")std::_Exit(9);
    const auto decision=mode=="discard-event"?QString("discard"):mode;
    if(decision!="save" && decision!="discard")return 7;
    auto *quit=view.workspace.quitCoordinator();int accepted=0;QObject::connect(quit,&QuitCoordinator::accepted,&application,[&]{++accepted;});
    if(mode=="discard-event")application.installEventFilter(quit);
    view.workspace.requestQuit();if(!wait([&]{return quit->phase()=="prompt";}))return 8;
    quit->decide(decision);if(!wait([&]{return !quit->busy();}) || accepted!=1 || view.window->isVisible()){qWarning()<<quit->message();return 10;}
    if(mode=="discard-event") {
        QCoreApplication::processEvents(QEventLoop::AllEvents,50);
        QEvent event(QEvent::Quit);QCoreApplication::sendEvent(&application,&event);
        QCoreApplication::processEvents(QEventLoop::AllEvents,50);
        if(quit->busy() || accepted!=1 || view.window->isVisible()){qWarning()<<"Accepted quit restarted the closed editors"<<quit->phase()<<accepted;return 11;}
    }
    std::_Exit(9);
}

// This headless worker exits while HTTP is still in flight, without destructors,
// cancellation or an explicit Save. Only the already completed timer write survives.
int regionAutosaveCrashChild(int argc,char **argv) {
    if(argc!=4)return 2;
    const auto path=QString::fromLocal8Bit(argv[2]),cache=QString::fromLocal8Bit(argv[3]);qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",cache.toUtf8());
    int count=1;QApplication application(count,argv);application.setQuitOnLastWindowClosed(false);
    auto wait=[](const std::function<bool()> &ready){QElapsedTimer timer;timer.start();while(!ready() && timer.elapsed()<15000){QCoreApplication::processEvents(QEventLoop::AllEvents,10);QThread::msleep(1);}return ready();};
    MockChatServer server;if(!server.listen())return 3;server.responses.append({{MockChatServer::delta({{"content","RECOVERED_PARTIAL"}}),QByteArray("data: [DONE]\n\n")},50,200,true});
    ReaderController reader;reader.openFile(QUrl::fromLocalFile(path));if(!wait([&]{return reader.pageCount()==1 && !reader.loading() && !reader.pendingCommands();}))return 4;
    if(!reader.captureAiRegion(0,{{"x",60},{"y",55},{"width",420},{"height",180}},1) || !wait([&]{return reader.aiRegion().contains("image_png");}))return 5;
    reader.setAiRegionQuestion("SENT_BEFORE_ABRUPT_EXIT");if(!wait([&]{return !reader.hasUnsavedReadingNotes();}))return 6;
    reader.prepareAiRegion({{"baseUrl",server.baseUrl()},{"model","synthetic-crash-autosave"},{"imageInput",false}});if(!wait([&]{return !reader.aiState().value("plan").toMap().isEmpty() && !reader.pendingCommands();}))return 7;
    if(!reader.startAi("local",reader.aiState().value("plan").toMap()) || !wait([&]{return reader.aiState().value("output").toString().contains("RECOVERED_PARTIAL") && reader.aiState().value("running").toBool() && reader.aiRegion().value("saved").toBool() && !reader.pendingCommands();}))return 8;
    const QJsonObject proof{{"id",reader.aiRegion().value("history_id").toString()},{"turn",reader.aiState().value("regionTurn").toString()},{"png_sha256",QString::fromLatin1(QCryptographicHash::hash(QByteArray::fromBase64(reader.aiRegion().value("image_png").toByteArray()),QCryptographicHash::Sha256).toHex())},{"requests",server.requests.size()}};
    QFile receipt(cache+"/autosave-child-receipt.json");const auto bytes=QJsonDocument(proof).toJson(QJsonDocument::Compact);if(!receipt.open(QIODevice::WriteOnly) || receipt.write(bytes)!=bytes.size() || !receipt.flush())return 10;
    std::_Exit(9);
}

QQuickItem *visualItem(QQuickItem *root,const QString &name) {
    if(root->objectName()==name)return root;
    for(auto *child:root->childItems())if(auto *found=visualItem(child,name))return found;
    return nullptr;
}
// Read-only UI inspection must preserve its model and use real native key events.
void verifyReadOnlyKeyboard(QQuickWindow *window,QQuickItem *field,bool allowEmpty) {
    QVERIFY(field && field->isVisible() && field->isEnabled());
    QVERIFY(field->property("readOnly").toBool());
    auto *accessible=QAccessible::queryAccessibleInterface(field);QVERIFY(accessible && !accessible->text(QAccessible::Name).isEmpty());
    QVERIFY2(field->property("selectByKeyboard").toBool(),qPrintable(field->objectName()+": read-only text must support keyboard inspection"));
    const auto original=field->property("text").toString();QVERIFY(allowEmpty || !original.isEmpty());
    window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);
    field->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(field->hasActiveFocus());
    QTest::keyClick(window,Qt::Key_End,Qt::ControlModifier);QTRY_COMPARE(field->property("cursorPosition").toInt(),original.size());
    QTest::keyClick(window,Qt::Key_Home,Qt::ControlModifier|Qt::ShiftModifier);QCOMPARE(field->property("selectedText").toString(),original);
    if(!original.isEmpty()){QTest::keyClick(window,Qt::Key_C,Qt::ControlModifier);QCOMPARE(QGuiApplication::clipboard()->text(),original);}
    QTest::keyClick(window,Qt::Key_X);QCOMPARE(field->property("text").toString(),original);
}
QQuickItem *visibleReadOnlyText(QQuickItem *item,const QString &text) {
    if(item->isVisible() && item->property("readOnly").toBool() && item->property("text").toString()==text)return item;
    for(auto *child:item->childItems())if(auto *found=visibleReadOnlyText(child,text))return found;
    return nullptr;
}
bool clickDialogButton(QQuickWindow *window,QObject *dialog,const QString &text) {
    auto *footer=qvariant_cast<QQuickItem *>(dialog->property("footer"));
    if(!footer)return false;
    for(auto *button:footer->findChildren<QQuickItem *>())if(button->property("text").toString()==text &&
        button->metaObject()->indexOfSignal("clicked()")>=0 && button->isVisible() && button->isEnabled()) {
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,button->mapToScene(QPointF(button->width()/2,button->height()/2)).toPoint());
        return true;
    }
    return false;
}

QStringList qmlBindingLoops(const QSignalSpy &warnings) {
    QStringList result;
    for(const auto &arguments:warnings)for(const auto &error:qvariant_cast<QList<QQmlError>>(arguments.first()))
        if(error.description().contains("Binding loop"))result.append(error.toString());
    return result;
}

// A native compositor can acknowledge a different initial size after engine data
// is ready. Drain that configuration and the viewport's queued fit before input.
bool settleReaderViewport(QQuickWindow *window,QObject *surface) {
    if(!surface)surface=readerSurfaceForTest(window);
    auto *item=qobject_cast<QQuickItem *>(surface);
    QElapsedTimer timer;timer.start();QVariantList previous;int stable=0;
    while(timer.elapsed()<5000) {
        QTest::qWait(40);auto *list=visualItem(item ? item:window->contentItem(),"pageList");if(!list)return false;
        const QVariantList current{window->width(),window->height(),window->effectiveDevicePixelRatio(),surface->property("calibrationFactor"),surface->property("zoom"),list->width(),list->height(),list->property("contentWidth"),list->property("contentHeight"),list->property("contentX"),list->property("contentY")};
        if(current==previous && !surface->property("positionRestoring").toBool()
                && !surface->property("sidePanelMotionActive").toBool())++stable;else stable=0;
        if(stable>=3)return true;previous=current;
    }
    return false;
}

// Wait for the native layout and its clipping bounds before injecting a pointer.
// A fully enabled control can still lie outside an unfolding or newly resized card.
bool settleRegionControl(QQuickWindow *window,QQuickItem *card,QQuickItem *control,ReaderController *reader) {
    QElapsedTimer timer;timer.start();QRectF previous;int stable=0;
    while(timer.elapsed()<5000) {
        QTest::qWait(40);const auto rect=control->mapRectToScene(QRectF(0,0,control->width(),control->height()));
        auto *viewport=card->parentItem();
        const bool inside=viewport && control->isVisible() && control->isEnabled()
            && card->contains(control->mapToItem(card,QPointF(0,0))) && card->contains(control->mapToItem(card,QPointF(control->width(),control->height())))
            && viewport->contains(control->mapToItem(viewport,QPointF(0,0))) && viewport->contains(control->mapToItem(viewport,QPointF(control->width(),control->height())));
        if(inside && window->isVisible() && !card->property("motionActive").toBool() && !reader->aiRegionPaper().value("loading").toBool()
                && qAbs(rect.x()-previous.x())<.01 && qAbs(rect.y()-previous.y())<.01 && rect.size()==previous.size())++stable;else stable=0;
        if(stable>=3)return true;previous=rect;
    }
    return false;
}

bool settleRasterWork(ReaderController *reader) {
    QElapsedTimer elapsed;elapsed.start();int idleMs=0;
    while(elapsed.elapsed()<5000) {
        QTest::qWait(20);const auto jobs=RasterJobs::statistics();
        if(reader->pendingRasters()==0 && jobs.value("queued").toInt()==0 && jobs.value("running").toInt()==0)idleMs+=20;else idleMs=0;
        // Span both the surface debounce and delayed budget retry. Work planned before
        // motion is allowed to finish; it must not be counted as a new geometry demand.
        if(idleMs>=240)return true;
    }
    return false;
}
