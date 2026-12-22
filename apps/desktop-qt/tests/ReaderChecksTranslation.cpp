#include "ReaderChecks.h"
#include "ReaderChecksSupport.h"

void ReaderChecks::inplaceTranslationControlsChooseVisiblePiecesAndAvoidTextAndTears() {
        QQmlEngine engine;QQmlComponent component(&engine);component.setData(R"QML(import QtQuick
import "qrc:/qml/TranslationPlacement.js" as Placement
QtObject { function place(pieces,viewport,size,gap) { return Placement.place(pieces,viewport,size,gap); } }
)QML",QUrl("synthetic-placement.qml"));QScopedPointer<QObject> object(component.create());QVERIFY2(object,qPrintable(component.errorString()));
        const auto rect=[](double x,double y,double width,double height){return QVariantMap{{"x",x},{"y",y},{"width",width},{"height",height}};};
        const auto place=[&](const QVariantList &pieces,const QVariantMap &gap=QVariantMap{}){QVariant result;const bool invoked=QMetaObject::invokeMethod(object.data(),"place",Q_RETURN_ARG(QVariant,result),Q_ARG(QVariant,pieces),Q_ARG(QVariant,rect(0,0,400,300)),Q_ARG(QVariant,QVariantMap({{"width",80},{"height",22}})),Q_ARG(QVariant,gap));return invoked ? result.value<QJSValue>().toVariant().toMap() : QVariantMap{};};
        auto result=place({rect(100,100,100,50)});QCOMPARE(result.value("position").toString(),QString("right"));QCOMPARE(result.value("x").toDouble(),204.);QCOMPARE(result.value("y").toDouble(),100.);QVERIFY(!result.value("inside").toBool());
        QCOMPARE(place({rect(100,100,295,50)}).value("position").toString(),QString("above"));
        QCOMPARE(place({rect(100,0,295,50)}).value("position").toString(),QString("below"));
        QCOMPARE(place({rect(100,0,295,298)}).value("position").toString(),QString("left"));
        QCOMPARE(place({rect(100,0,295,90)},rect(0,90,400,80)).value("position").toString(),QString("left"));
        result=place({rect(0,0,400,300)});QCOMPARE(result.value("position").toString(),QString("inside"));QVERIFY(result.value("inside").toBool());QCOMPARE(result.value("x").toDouble(),316.);QCOMPARE(result.value("y").toDouble(),4.);
        result=place({rect(100,-100,100,50),rect(100,120,100,60)});QCOMPARE(result.value("anchorIndex").toInt(),1);QCOMPARE(result.value("y").toDouble(),120.);
        result=place({rect(100,200,100,20),rect(100,100,100,20)});QCOMPARE(result.value("anchorIndex").toInt(),1);QCOMPARE(result.value("y").toDouble(),100.);
        QVERIFY(place({rect(100,400,100,20)}).isEmpty());QVERIFY(place({rect(qQNaN(),0,100,20)}).isEmpty());
    }

void ReaderChecks::inplaceTranslationFitDecisionsStayInPdfPointsAcrossDisplayScales() {
        QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign).*"));
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);window->resize(900,760);view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());QVERIFY(settleReaderViewport(window));QVERIFY(settleRasterWork(reader));auto *page=qobject_cast<PageItem *>(visualItem(window->contentItem(),"pdfPage0"));QVERIFY(page && page->loaded());
        // Exercise a real native text layout at its one-line boundary. The
        // presentation model is synthetic: it cannot dispatch or persist a job.
        const QString text="abcdefghijabcdefghijabcdefghijabcdefghij";auto font=QGuiApplication::font();font.setPixelSize(7);const QFontMetricsF metrics(font);const double width=qCeil(metrics.horizontalAdvance(text))+5,height=qCeil(metrics.height())+3;
        QQmlComponent appComponent(&view.engine);appComponent.setData(R"QML(import QtQuick
QtObject {
    id: model
    required property var colors
    required property var pages
    required property var sourcePage
    property real zoom: 1
    property real width: 900
    property real height: 760
    property bool active: true
    property string operationStatus: ""
    property var selection: ({page:0,start:0,end:2})
    function focusReadingView() {}
    property QtObject currentReader: QtObject {
        property real documentGeneration: 1
        property bool loading: false
        property var pages: model.pages
        property var translationOverlays: []
        function inspectTranslations(page) {}
    }
    property QtObject paperMap: QtObject {
        property bool detached: false
        readonly property var controller: detached ? null : model.currentReader
        readonly property bool loaded: model.sourcePage.loaded
        readonly property bool refined: model.sourcePage.refined
        readonly property var paperAppearance: model.sourcePage.paperAppearance
        readonly property rect visibleRegion: model.sourcePage.visibleRegion
        readonly property bool paperGeometryActive: false
        readonly property real paperGeometryRevision: 0
        readonly property real paperSceneLimit: model.sourcePage.paperSceneLimit
        function translationPaperColor(rect) { return model.sourcePage.translationPaperColor(rect); }
        function translationInkColor(paper) { return model.sourcePage.translationInkColor(paper); }
        function paperRegion(rect, revision) { return model.sourcePage.paperRegion(rect, revision); }
        function paperPoint(point) { return model.sourcePage.paperPoint(point); }
    }
})QML",QUrl("synthetic-inline-fit.qml"));
        QScopedPointer<QObject> app(appComponent.createWithInitialProperties({{"colors",readerSurfaceForTest(window)->property("colors")},{"pages",reader->pages()},{"sourcePage",QVariant::fromValue(page)}}));QVERIFY2(app,qPrintable(appComponent.errorString()));auto *owner=readerSurfaceForTest(app)->property("currentReader").value<QObject *>();QVERIFY(owner);
        const QVariantMap target{{"page",0},{"start",0},{"end",39},{"source_text","PUBLIC_SYNTHETIC_FIT_SOURCE"},{"source_font_pt",18.},{"is_block",true},{"rect",QVariantMap{{"x_pt",40.},{"y_pt",60.},{"width_pt",width},{"height_pt",height}}}};
        owner->setProperty("translationOverlays",QVariantList{QVariantMap{{"id","synthetic-fit"},{"target",target},{"text",text},{"original",false},{"language","French"},{"model","synthetic"}}});
        QQmlComponent component(&view.engine,QUrl("qrc:/qml/TranslationLayer.qml"));QScopedPointer<QObject> layerObject(component.createWithInitialProperties({{"app",QVariant::fromValue(app.data())},{"page",0},{"paperMap",app->property("paperMap")}}));QVERIFY2(layerObject,qPrintable(component.errorString()));auto *layer=qobject_cast<QQuickItem *>(layerObject.data());QVERIFY(layer);layer->setParentItem(page);layer->setSize(page->size());layer->setZ(1000);
        QPointer<QQuickItem> chip(visualItem(layer,"translationChip"));QVERIFY(chip);QTRY_VERIFY(!chip->property("clipped").toBool());const auto firstWidth=chip->width();QCOMPARE(chip->property("placement").toString(),QString("right"));QVERIFY(qAbs(chip->x()-(40+width+4))<.01);
        for(double zoom:{.25,1.,3.,.5,1.}){readerSurfaceForTest(app)->setProperty("zoom",zoom);QTest::qWait(20);QVERIFY2(!chip->property("clipped").toBool(),qPrintable(QString("A fitting source passage became clipped solely at scale %1").arg(zoom)));QCOMPARE(chip->width(),firstWidth);QCOMPARE(chip->height(),22.);}
        MockChatServer sentinel;QVERIFY(sentinel.listen());QString large(8191,QChar('x'));large+=QString::fromUcs4(U"🚀");large+=QString(100,QChar('z'));large+="\n<img src='"+sentinel.baseUrl()+"/never-load'>";
        auto sourceTarget=target;sourceTarget.insert("source_text","<b>Literal source</b> <img src='"+sentinel.baseUrl()+"/never-load'>");owner->setProperty("translationOverlays",QVariantList{QVariantMap{{"id","synthetic-fit"},{"target",sourceTarget},{"text",large},{"original",false},{"language","French"},{"model","synthetic"}}});
        QTRY_VERIFY((chip=visualItem(layer,"translationChip")) && chip->isVisible() && chip->property("clipped").toBool());QPointer<QQuickItem> paint(visualItem(layer,"inplaceTranslationText"));QVERIFY(paint);QVERIFY(paint->property("readOnly").toBool());QVERIFY(paint->activeFocusOnTab());QVERIFY(paint->property("selectByMouse").toBool() && paint->property("selectByKeyboard").toBool());QCOMPARE(paint->property("text").toString(),QString(8191,QChar('x'))+QChar(0x2026));
        auto *full=visualItem(chip,"translationDisclosure");QTRY_VERIFY2(full && full->isVisible(),qPrintable(QString("chip visible=%1 clipped=%2 original=%3").arg(chip->isVisible()).arg(chip->property("clipped").toBool()).arg(chip->property("original").toBool())));QVERIFY(QMetaObject::invokeMethod(full,"clicked"));auto *popup=layer->findChild<QObject *>("translationFullText");QVERIFY(popup);QTRY_VERIFY(popup->property("visible").toBool());auto *body=layer->findChild<QObject *>("translationDisclosureText"),*source=layer->findChild<QObject *>("translationDisclosureSource");QVERIFY(body && source);QCOMPARE(body->property("text").toString(),large);QCOMPARE(source->property("text").toString(),sourceTarget.value("source_text").toString());QCOMPARE(body->property("textFormat").toInt(),int(Qt::PlainText));QCOMPARE(source->property("textFormat").toInt(),int(Qt::PlainText));QVERIFY(body->property("readOnly").toBool() && body->property("selectByMouse").toBool());QVERIFY(body->property("selectByKeyboard").toBool() && source->property("selectByKeyboard").toBool());body->setProperty("focus",true);QTest::keyClick(window,Qt::Key_Home,Qt::ControlModifier);QTest::keyClick(window,Qt::Key_Right,Qt::ShiftModifier);QCOMPARE(body->property("selectedText").toString(),QString("x"));
        QVERIFY(QMetaObject::invokeMethod(popup,"close"));QTRY_VERIFY(!popup->property("visible").toBool());window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);paint->forceActiveFocus(Qt::MouseFocusReason);QTRY_VERIFY(paint->hasActiveFocus());QTRY_COMPARE(paint->property("text").toString(),large);QVERIFY(readerSurfaceForTest(app)->property("selection").isNull());
        QCOMPARE(window->activeFocusItem(),paint.data());QTest::keyClick(window,Qt::Key_A,Qt::ControlModifier);QTRY_COMPARE(window->activeFocusItem(),paint.data());QTRY_COMPARE(paint->property("selectedText").toString(),large);QTest::keyClick(window,Qt::Key_C,Qt::ControlModifier);QCOMPARE(QGuiApplication::clipboard()->text(),large);QCOMPARE(paint->property("textFormat").toInt(),int(Qt::PlainText));
        for(double zoom:{.25,3.,1.}){readerSurfaceForTest(app)->setProperty("zoom",zoom);QTest::qWait(20);QVERIFY(paint->hasActiveFocus());QCOMPARE(paint->property("selectedText").toString(),large);}
        QTest::keyClick(window,Qt::Key_F10,Qt::ShiftModifier);auto *textMenu=paint->findChild<QObject *>("translationTextMenu");QVERIFY(textMenu);QTRY_VERIFY(textMenu->property("visible").toBool());QTest::keyClick(window,Qt::Key_Escape);QTRY_VERIFY(!textMenu->property("visible").toBool());QTRY_COMPARE(window->activeFocusItem(),paint.data());QCOMPARE(paint->property("selectedText").toString(),large);
        QTest::keyClick(window,Qt::Key_Z);QCOMPARE(paint->property("text").toString(),large);
        QVERIFY(QMetaObject::invokeMethod(full,"clicked"));QTRY_VERIFY(popup->property("visible").toBool());owner->setProperty("documentGeneration",2.);QTRY_VERIFY(!popup->property("visible").toBool());QTest::qWait(50);QVERIFY(sentinel.requests.isEmpty());
        QTRY_VERIFY(!paint);QTRY_VERIFY(!chip);chip=visualItem(layer,"translationChip");paint=visualItem(layer,"inplaceTranslationText");QVERIFY(chip && paint);auto *paperFacade=app->property("paperMap").value<QObject *>();QVERIFY(paperFacade);paperFacade->setProperty("detached",true);QTRY_VERIFY(!chip->isVisible());QTRY_VERIFY(!paint || !paint->isVisible());
    }

void ReaderChecks::inplaceTranslationShortAnswersFitWithoutDisclosureAcrossZoom() {
        QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign).*"));QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("synthetic-short-chip.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        MockChatServer server;QVERIFY(server.listen());server.responder=[](const QByteArray &){return MockChatServer::Response{{MockChatServer::delta({{"content","Oui"}}),QByteArray("data: [DONE]\n\n")},20};};
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);window->resize(900,760);readerSurfaceForTest(window)->setProperty("reduceMotion",true);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());reader->requestText(0);QTRY_VERIFY(reader->textPages().contains("0"));const auto chars=reader->textPages().value("0").toMap().value("chars").toList();
        const QVariantMap request{{"action","TranslateSelection"},{"current_page",0},{"selection",QVariantMap{{"page",0},{"start",0},{"end",chars.size()-1}}},{"question",QVariant{}},{"language","French"},{"history",QVariantList{}},{"region",QVariant{}},{"base_url",server.baseUrl()},{"model","synthetic-short"},{"temperature",QVariant{}},{"max_tokens",QVariant{}},{"reasoning_mode","default"},{"reasoning_encoding","none"},{"document_knowledge",false},{"document_knowledge_text",QVariant{}},{"document_knowledge_pages",QVariantList{}}};
        QVERIFY(reader->prepareInplaceTranslation(request));QTRY_COMPARE(reader->pendingCommands(),0);const auto plan=reader->aiState().value("plan").toMap();const auto parts=plan.value("parts").toList();QVERIFY(!parts.isEmpty());QVERIFY(server.requests.isEmpty());QVERIFY(reader->startAi("local",plan));QTRY_VERIFY(!reader->aiState().value("running").toBool());QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(server.requests.size(),parts.size());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"applyFit",Q_ARG(QVariant,"page"),Q_ARG(QVariant,0)));QVERIFY(settleReaderViewport(window));QVERIFY(settleRasterWork(reader));QPointer<QQuickItem> chip=visualItem(window->contentItem(),"translationChip");QVERIFY(chip && chip->isVisible());auto *full=visualItem(chip,"translationDisclosure");QVERIFY(full);QTRY_VERIFY(!full->isVisible());QVERIFY(!chip->property("clipped").toBool());const auto width=chip->width();
        auto *text=visualItem(window->contentItem(),"inplaceTranslationText");QVERIFY(text && text->isVisible());window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);readerSurfaceForTest(window)->setProperty("selection",QVariantMap{{"page",0},{"start",0},{"end",2}});const auto hit=text->mapToScene(QPointF(1,1)).toPoint();QVERIFY(window->contentItem()->contains(hit));QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,hit);QTRY_COMPARE(window->activeFocusItem(),text);QVERIFY(readerSurfaceForTest(window)->property("selection").isNull() || readerSurfaceForTest(window)->property("selection").value<QJSValue>().isNull());QVERIFY(!readerSurfaceForTest(window)->property("readerPageNavigationEnabled").toBool());QTest::keyClick(window,Qt::Key_A,Qt::ControlModifier);QCOMPARE(text->property("selectedText").toString(),QString("Oui"));QTest::keyClick(window,Qt::Key_C,Qt::ControlModifier);QCOMPARE(QGuiApplication::clipboard()->text(),QString("Oui"));QTest::keyClick(window,Qt::Key_Z);QCOMPARE(text->property("text").toString(),QString("Oui"));QCOMPARE(server.requests.size(),parts.size());
        const auto beforeScroll=readerSurfaceForTest(window)->property("pageList").value<QObject *>();QVERIFY(beforeScroll);const auto oldY=beforeScroll->property("contentY").toDouble();QTest::keyClick(window,Qt::Key_End,Qt::ControlModifier);QCOMPARE(beforeScroll->property("contentY").toDouble(),oldY);QTest::keyClick(window,Qt::Key_Escape);QTRY_VERIFY(window->activeFocusItem()!=text);
        for(double zoom:{.25,1.,3.}){readerSurfaceForTest(window)->setProperty("fitting",false);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"changeZoom",Q_ARG(QVariant,zoom),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));QVERIFY(settleReaderViewport(window));QVERIFY(chip);QCOMPARE(chip->height(),22.);QCOMPARE(chip->width(),width);QVERIFY(!chip->property("clipped").toBool());QCOMPARE(server.requests.size(),parts.size());}
    }

void ReaderChecks::inplaceTranslationKeepsPreviewCacheAndPaperGeometry_data() {
        QTest::addColumn<QString>("theme");QTest::newRow("light")<<QString("light");QTest::newRow("dark")<<QString("dark");
    }

void ReaderChecks::inplaceTranslationKeepsPreviewCacheAndPaperGeometry() {
        QFETCH(QString,theme);
        QTemporaryDir scratch;QVERIFY(scratch.isValid());
        const auto previous=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");
        const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",previous);});
        qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",scratch.filePath("cache").toUtf8());
        const auto path=scratch.filePath("synthetic-inplace-translation.pdf");
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        QFile pdf(path);QVERIFY(pdf.open(QIODevice::ReadOnly));const auto original=pdf.readAll();pdf.close();
        MockChatServer server;QVERIFY(server.listen());
        server.responder=[](const QByteArray &){return MockChatServer::Response{{MockChatServer::delta({{"content",QString("A synthetic translation with enough words to exercise fitting and the full text disclosure. ").repeated(20)}}),QByteArray("data: [DONE]\n\n")},30};};
        NativeCorpus::Viewer view;QVERIFY(view.window);QSignalSpy warnings(&view.engine,&QQmlEngine::warnings);auto *window=view.window;readerSurfaceForTest(window)->setProperty("appearance",theme);window->resize(900,760);
        view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_VERIFY(!reader->loading() && reader->pageCount()==1 && !reader->pendingCommands());
        reader->requestText(0);QTRY_VERIFY(reader->textPages().contains("0"));
        const auto chars=reader->textPages().value("0").toMap().value("chars").toList();QVERIFY(!chars.isEmpty());
        const QVariantMap request{{"action","TranslateSelection"},{"current_page",0},{"selection",QVariantMap{{"page",0},{"start",0},{"end",chars.size()-1}}},{"question",QVariant{}},{"language","French"},{"history",QVariantList{}},{"region",QVariant{}},{"base_url",server.baseUrl()},{"model","synthetic-inplace"},{"temperature",QVariant{}},{"max_tokens",QVariant{}},{"reasoning_mode","default"},{"reasoning_encoding","none"},{"document_knowledge",false},{"document_knowledge_text",QVariant{}},{"document_knowledge_pages",QVariantList{}}};
        QVERIFY(reader->prepareInplaceTranslation(request));QTRY_COMPARE(reader->pendingCommands(),0);
        const auto plan=reader->aiState().value("plan").toMap();const auto parts=plan.value("parts").toList();QVERIFY(!parts.isEmpty());QCOMPARE(plan.value("kind").toString(),QString("inplace_translation"));QVERIFY(server.requests.isEmpty());
        QVERIFY(reader->startAi("local",plan));QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("running").toBool(),15000);QTRY_COMPARE(reader->pendingCommands(),0);
        QCOMPARE(server.requests.size(),parts.size());QVERIFY(server.maximumActiveRequests<=3);QCOMPARE(reader->translationOverlays().size(),parts.size());
        for(const auto &part:parts){const auto body=part.toMap().value("wire_body").toString().toUtf8();QVERIFY(std::any_of(server.requests.begin(),server.requests.end(),[&](const QByteArray &r){return r.mid(r.indexOf("\r\n\r\n")+4)==body;}));}
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"applyFit",Q_ARG(QVariant,"page"),Q_ARG(QVariant,0)));
        QVERIFY(settleReaderViewport(window));QVERIFY(settleRasterWork(reader));
        auto *page=qobject_cast<PageItem *>(visualItem(window->contentItem(),"pdfPage0"));QVERIFY(page);QTRY_VERIFY(page->loaded());
        QTRY_VERIFY(visualItem(window->contentItem(),"inplaceTranslationText"));
        auto *chip=visualItem(window->contentItem(),"translationChip");QVERIFY(chip && chip->isVisible());
        auto *primary=visualItem(chip,"translationPrimary");auto *full=visualItem(chip,"translationDisclosure");QVERIFY(primary && full && full->isVisible());
        QCOMPARE(chip->height(),22.);QVERIFY(chip->width()>=48);QCOMPARE(QQmlProperty(primary,"font.pixelSize").read().toInt(),10);QCOMPARE(QQmlProperty(primary,"font.weight").read().toInt(),int(QFont::Medium));QCOMPARE(primary->property("text").toString(),QString("Show original"));
        // The canvas is in passage order; the cache DTO is sorted by opaque ID.
        // Match the actual control, rather than assuming both first entries agree.
        const auto overlayId=chip->parentItem()->property("passageId").toString();QVERIFY(!overlayId.isEmpty());
        const auto selectedOverlay=[&]() -> QVariantMap {
            for(const auto &entry:reader->translationOverlays())if(entry.toMap().value("id").toString()==overlayId)return entry.toMap();
            return {};
        };
        QVERIFY(!selectedOverlay().isEmpty());const auto beforeToggle=reader->translationOverlays();
        QSignalSpy toggles(chip,SIGNAL(toggleRequested()));QVERIFY(toggles.isValid());
        window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);primary->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(primary->hasActiveFocus());QTest::keyClick(window,Qt::Key_Space);
        QTRY_COMPARE(toggles.size(),1);
        for(const auto &entry:beforeToggle)if(entry.toMap().value("id").toString()!=overlayId)QVERIFY(reader->translationOverlays().contains(entry));
        QTRY_VERIFY(selectedOverlay().value("original").toBool());QTRY_VERIFY((chip=visualItem(window->contentItem(),"translationChip")) && (primary=visualItem(chip,"translationPrimary")) && primary->hasActiveFocus());
        QCOMPARE(primary->property("text").toString(),QString("Translate"));full=visualItem(chip,"translationDisclosure");QVERIFY(full && !full->isVisible());QCOMPARE(server.requests.size(),parts.size());
        QTest::keyClick(window,Qt::Key_Space);QTRY_VERIFY(!selectedOverlay().value("original").toBool());QTRY_VERIFY((chip=visualItem(window->contentItem(),"translationChip")) && (full=visualItem(chip,"translationDisclosure")) && full->isVisible());
        primary=visualItem(chip,"translationPrimary");QVERIFY(primary);auto *chipAccessible=QAccessible::queryAccessibleInterface(primary);QVERIFY(chipAccessible);QVERIFY(chipAccessible->text(QAccessible::Description).contains("synthetic-inplace"));QVERIFY(chipAccessible->text(QAccessible::Description).contains("Page 1"));
        const auto coverBeforeDisclosure=selectedOverlay();full->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(window,Qt::Key_Space);
        auto *translationLayer=visualItem(window->contentItem(),"translationLayer0");QVERIFY(translationLayer);auto *disclosure=translationLayer->findChild<QObject *>("translationFullText");QVERIFY(disclosure);QTRY_VERIFY(disclosure->property("visible").toBool());QVERIFY(!disclosure->property("modal").toBool());QCOMPARE(disclosure->property("width").toDouble(),440.);QCOMPARE(disclosure->property("height").toDouble(),260.);
        auto *disclosed=translationLayer->findChild<QObject *>("translationDisclosureText");auto *source=translationLayer->findChild<QObject *>("translationDisclosureSource");QVERIFY(disclosed && source);QVERIFY(disclosed->property("text").toString().size()>1000);QCOMPARE(source->property("text").toString(),coverBeforeDisclosure.value("target").toMap().value("source_text").toString());
        const auto chipEvidence=qEnvironmentVariable("LYRA_READER_INLINE_CHIP_EVIDENCE");if(!chipEvidence.isEmpty()){QVERIFY(QDir().mkpath(chipEvidence));QVERIFY(window->grabWindow().save(chipEvidence+"/chip-disclosure-"+theme+".png"));}
        QTest::keyClick(window,Qt::Key_Tab);QTest::keyClick(window,Qt::Key_Escape);QTRY_VERIFY(!disclosure->property("visible").toBool());QCOMPARE(server.requests.size(),parts.size());QTRY_VERIFY((chip=visualItem(window->contentItem(),"translationChip")) && (full=visualItem(chip,"translationDisclosure")) && full->hasActiveFocus());
        primary=visualItem(chip,"translationPrimary");QVERIFY(primary);
        // A queued disclosure restoration must not override a later explicit control focus.
        QQmlExpression delayedFocus(QQmlEngine::contextForObject(translationLayer),translationLayer,
            QStringLiteral("restoreChipFocus({reader:owner,generation:generation,id:entries[0].id,disclosure:true})"));
        delayedFocus.evaluate();QVERIFY2(!delayedFocus.hasError(),qPrintable(delayedFocus.error().toString()));
        primary->forceActiveFocus(Qt::TabFocusReason);QCoreApplication::processEvents();
        QTRY_VERIFY(primary->hasActiveFocus());
        QTest::keyClick(window,Qt::Key_Space);QTRY_VERIFY(selectedOverlay().value("original").toBool());
        const auto toggled=selectedOverlay();QVERIFY(toggled.value("original").toBool());reader->toggleTranslation(toggled.value("id").toString());
        const auto cover=selectedOverlay();const auto id=cover.value("id").toString();
        reader->toggleTranslation(id);QVERIFY(selectedOverlay().value("original").toBool());
        reader->toggleTranslation(id);QVERIFY(!selectedOverlay().value("original").toBool());
        QCOMPARE(server.requests.size(),parts.size());
        const auto rect=cover.value("target").toMap().value("rect").toMap();
        const QRectF bounds(rect.value("x_pt").toDouble(),rect.value("y_pt").toDouble(),rect.value("width_pt").toDouble(),rect.value("height_pt").toDouble());
        const auto paper=page->translationPaperColor(bounds);QVERIFY(paper.isValid());QVERIFY(page->translationInkColor(paper).isValid());QVERIFY(!page->translationPaperColor(QRectF(qQNaN(),0,2,2)).isValid());
        const auto completed=reader->completedRasters();
        QPointer<QQuickItem> nativeText(visualItem(window->contentItem(),"inplaceTranslationText"));QVERIFY(nativeText);nativeText->forceActiveFocus(Qt::MouseFocusReason);QTest::keyClick(window,Qt::Key_A,Qt::ControlModifier);const auto nativeSelection=nativeText->property("selectedText").toString();QVERIFY(!nativeSelection.isEmpty());
        QVERIFY(page->configurePaper(reader->pages().first().toMap().value("height").toDouble(),bounds.center().y(),80));
        QTRY_VERIFY(nativeText && nativeText->hasActiveFocus());QCOMPARE(nativeText->property("selectedText").toString(),nativeSelection);
        QTest::qWait(80);QCOMPARE(server.requests.size(),parts.size());QCOMPARE(reader->completedRasters(),completed);
        reader->inspectTranslations(0);QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(server.requests.size(),parts.size());
        const auto evidence=qEnvironmentVariable("LYRA_READER_TRANSLATION_EVIDENCE");if(!evidence.isEmpty()){QVERIFY(QDir().mkpath(evidence));QVERIFY(window->grabWindow().save(evidence+"/translation-"+theme+".png"));}
        chip=visualItem(window->contentItem(),"translationChip");QVERIFY(chip);full=visualItem(chip,"translationDisclosure");QVERIFY(full && full->isVisible());QVERIFY(QMetaObject::invokeMethod(full,"clicked"));QTRY_VERIFY(disclosure->property("visible").toBool());QPointer<QObject> previousDisclosure(disclosure);
        const auto generation=reader->documentGeneration();reader->openFile(QUrl::fromLocalFile(path));QTRY_VERIFY(reader->documentGeneration()!=generation && reader->pageCount()==1 && !reader->loading());QTRY_COMPARE(reader->pendingCommands(),0);QTRY_VERIFY(!previousDisclosure || !previousDisclosure->property("visible").toBool());
        reader->inspectTranslations(0);QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(reader->translationOverlays().size(),parts.size());
        QVERIFY(reader->prepareInplaceTranslation(request));QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(reader->aiState().value("plan").toMap().isEmpty());QCOMPARE(server.requests.size(),parts.size());
        QVERIFY(pdf.open(QIODevice::ReadOnly));QCOMPARE(pdf.readAll(),original);QVERIFY(!reader->hasUnsavedChanges());
        for(const auto &record:warnings)for(const auto &warning:qvariant_cast<QList<QQmlError>>(record.first()))QVERIFY2(!warning.url().toString().contains("TranslationLayer.qml") && !warning.url().toString().contains("TranslationChip.qml"),qPrintable(warning.toString()));
    }

void ReaderChecks::inplaceTranslationSelectionActionsSwitchLocallyAndRejectStaleMenus() {
        QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign).*"));
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto previous=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",previous);});qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",scratch.filePath("cache").toUtf8());
        const auto path=scratch.filePath("synthetic-selection-actions.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));MockChatServer server;QVERIFY(server.listen());
        server.responder=[](const QByteArray &){return MockChatServer::Response{{MockChatServer::delta({{"content","Local cached translation."}}),QByteArray("data: [DONE]\n\n")},0};};
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);readerSurfaceForTest(window)->setProperty("reduceMotion",true);readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic-actions"}});view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());reader->requestText(0);QTRY_VERIFY(reader->textPages().contains("0"));QTRY_COMPARE(reader->pendingCommands(),0);reader->setAiInput("language","French");
        const auto chars=reader->textPages().value("0").toMap().value("chars").toList();const QVariantMap range{{"page",0},{"start",0},{"end",chars.size()-1}};
        QVariantMap request{{"action","TranslateSelection"},{"current_page",0},{"selection",range},{"question",QVariant{}},{"language","French"},{"history",QVariantList{}},{"region",QVariant{}},{"base_url",server.baseUrl()},{"model","synthetic-actions"},{"temperature",QVariant{}},{"max_tokens",QVariant{}},{"reasoning_mode","default"},{"reasoning_encoding","none"},{"document_knowledge",false},{"document_knowledge_text",QVariant{}},{"document_knowledge_pages",QVariantList{}}};
        QVERIFY(reader->prepareInplaceTranslation(request));QTRY_COMPARE(reader->pendingCommands(),0);const auto first=reader->aiState().value("plan").toMap();QVERIFY(reader->startAi("local",first));QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("running").toBool(),15000);QTRY_COMPARE(reader->pendingCommands(),0);const auto entries=reader->translationOverlays();QVERIFY(entries.size()>1);const auto sent=server.requests.size();QCOMPARE(sent,first.value("parts").toList().size());
        QStringList ids;for(const auto &value:entries){const auto entry=value.toMap();ids.append(entry.value("id").toString());QVERIFY(!entry.value("prompt_version").toString().isEmpty());}
        QVERIFY(reader->setTranslationOriginal({ids.first()},true,reader->documentGeneration()));QVERIFY(!reader->setTranslationOriginal({ids.last(),"unknown"},true,reader->documentGeneration()));QVERIFY(!reader->translationOverlays().last().toMap().value("original").toBool());QVERIFY(!reader->setTranslationOriginal(ids,true,reader->documentGeneration()+1));
        readerSurfaceForTest(window)->setProperty("selection",range);QTRY_COMPARE(readerSurfaceForTest(window)->property("translationSelectionTitle").toString(),QString("Show original"));
        const auto context=[&]{return readerSurfaceForTest(window)->property("translationSelectionContext").value<QJSValue>().toVariant();};
        const auto perform=[&](const QVariant &ticket){QVariant result;const bool invoked=QMetaObject::invokeMethod(readerSurfaceForTest(window),"performTranslationAction",Q_RETURN_ARG(QVariant,result),Q_ARG(QVariant,ticket));return invoked && result.toBool();};
        auto ask=request;ask.insert("action","AskSelection");ask.insert("question","A synthetic preview only");reader->prepareAi(ask,{},{});QTRY_COMPARE(reader->pendingCommands(),0);const auto unsent=reader->aiState().value("plan");QVERIFY(!unsent.toMap().isEmpty());
        const auto stale=context();QVERIFY(perform(stale));for(const auto &value:reader->translationOverlays())QVERIFY(value.toMap().value("original").toBool());QVERIFY(!perform(stale));QCOMPARE(reader->aiState().value("plan"),unsent);QCOMPARE(server.requests.size(),sent);QVERIFY(!readerSurfaceForTest(window)->property("aiPanelVisible").toBool());QCOMPARE(readerSurfaceForTest(window)->property("translationSelectionTitle").toString(),QString("Translate"));
        auto *menu=window->findChild<QObject *>("selectionContextMenu");auto *item=window->findChild<QQuickItem *>("selectionTranslationAction");QVERIFY(menu && item);window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);QVERIFY(QMetaObject::invokeMethod(menu,"open"));QTRY_VERIFY(menu->property("visible").toBool());item->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(window,Qt::Key_Return);QTRY_VERIFY(!menu->property("visible").toBool());for(const auto &value:reader->translationOverlays())QVERIFY(!value.toMap().value("original").toBool());QCOMPARE(server.requests.size(),sent);QCOMPARE(reader->aiState().value("plan"),unsent);
        auto *pointer=visualItem(window->contentItem(),"pdfPointer");QVERIFY(pointer);pointer->forceActiveFocus(Qt::OtherFocusReason);QTest::keyClick(window,Qt::Key_L,Qt::ControlModifier|Qt::ShiftModifier);for(const auto &value:reader->translationOverlays())QVERIFY(value.toMap().value("original").toBool());QCOMPARE(server.requests.size(),sent);
        const auto target=entries.first().toMap().value("target").toMap();readerSurfaceForTest(window)->setProperty("selection",QVariantMap{{"page",0},{"start",target.value("end")},{"end",target.value("start")}});const auto partial=reader->translationSelectionAction(0,target.value("end").toInt(),target.value("start").toInt()," French ","synthetic-actions");QCOMPARE(partial.value("kind").toInt(),int(ReaderController::ShowCachedTranslation));QCOMPARE(partial.value("ids").toStringList(),QStringList{ids.first()});QCOMPARE(reader->translationSelectionAction(0,-1,2,"French","synthetic-actions").value("kind").toInt(),int(ReaderController::NoTranslationAction));
        QVERIFY(QMetaObject::invokeMethod(menu,"open"));QTRY_VERIFY(menu->property("visible").toBool());const auto frozen=context();readerSurfaceForTest(window)->setProperty("selection",range);QTRY_VERIFY(!menu->property("visible").toBool());QVERIFY(!perform(frozen));
        readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl","http://127.0.0.1:9/v1"},{"model","different-current-model"}});QCOMPARE(reader->translationSelectionAction(0,0,chars.size()-1,"French","different-current-model").value("kind").toInt(),int(ReaderController::PrepareSelectionTranslation));QVERIFY(perform(context()));QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(reader->aiState().value("plan").toMap().value("model").toString()=="different-current-model");QCOMPARE(server.requests.size(),sent);QVERIFY(readerSurfaceForTest(window)->property("aiPanelVisible").toBool());
        const auto oldContext=context();const auto other=scratch.filePath("synthetic-other-document.pdf");QVERIFY(QFile::copy(path,other));view.workspace.openFile(QUrl::fromLocalFile(other));QTRY_VERIFY(view.workspace.activeReader()!=reader);QVERIFY(!perform(oldContext));QVERIFY(!reader->hasUnsavedChanges());
        auto *nextReader=view.workspace.activeReader();QTRY_VERIFY(!nextReader->loading() && !nextReader->pendingCommands());nextReader->requestText(0);QTRY_VERIFY(nextReader->textPages().contains("0"));QTRY_COMPARE(nextReader->pendingCommands(),0);readerSurfaceForTest(window)->setProperty("selection",range);
        const auto third=scratch.filePath("synthetic-reentrant-document.pdf");QVERIFY(QFile::copy(path,third));bool changedOwner=false;
        const auto replaceOwner=connect(nextReader,&ReaderController::aiStateChanged,this,[&]{if(!changedOwner && nextReader->aiState().value("input").toMap().value("action").toInt()==3){changedOwner=true;view.workspace.openFile(QUrl::fromLocalFile(third));}});
        QVERIFY(!perform(context()));disconnect(replaceOwner);QVERIFY(changedOwner);QTRY_VERIFY(view.workspace.activeReader()!=nextReader && !view.workspace.activeReader()->loading());QVERIFY(view.workspace.activeReader()->aiState().value("input").toMap().value("view").toString()!="translation");QVERIFY(!view.workspace.activeReader()->aiState().value("input").toMap().value("inplace").toBool());
    }

void ReaderChecks::inplaceTranslationSelectionRetryOnlyPreviewsTheFailedSubset() {
        QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign).*"));QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto previous=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",previous);});qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",scratch.filePath("cache").toUtf8());
        const auto path=scratch.filePath("synthetic-mixed-selection.pdf");{QPdfWriter writer(path);writer.setResolution(72);writer.setPageSize(QPageSize(QSizeF(612,792),QPageSize::Point));QPainter painter(&writer);auto font=QGuiApplication::font();font.setPixelSize(12);painter.setFont(font);for(int i=0;i<6;++i)painter.drawText(QPointF(40,80+i*70),QString("Public synthetic paragraph %1 for a range-scoped retry.").arg(i));QVERIFY(painter.end());}
        MockChatServer server;QVERIFY(server.listen());QSet<QByteArray> failures;bool retrying=false;server.responder=[&](const QByteArray &body){if(!retrying && failures.contains(body))return MockChatServer::Response{{QByteArray(R"({"error":{"message":"Synthetic retryable failure."}})")},0,503};return MockChatServer::Response{{MockChatServer::delta({{"content","A complete synthetic answer."}}),QByteArray("data: [DONE]\n\n")},0};};
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);readerSurfaceForTest(window)->setProperty("reduceMotion",true);readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic-old-model"}});view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());reader->requestText(0);QTRY_VERIFY(reader->textPages().contains("0"));QTRY_COMPARE(reader->pendingCommands(),0);reader->setAiInput("language","French");const auto chars=reader->textPages().value("0").toMap().value("chars").toList();const QVariantMap range{{"page",0},{"start",0},{"end",chars.size()-1}};
        const QVariantMap request{{"action","TranslateSelection"},{"current_page",0},{"selection",range},{"question",QVariant{}},{"language","French"},{"history",QVariantList{}},{"region",QVariant{}},{"base_url",server.baseUrl()},{"model","synthetic-old-model"},{"temperature",QVariant{}},{"max_tokens",QVariant{}},{"reasoning_mode","default"},{"reasoning_encoding","none"},{"document_knowledge",false},{"document_knowledge_text",QVariant{}},{"document_knowledge_pages",QVariantList{}}};
        QVERIFY(reader->prepareInplaceTranslation(request));QTRY_COMPARE(reader->pendingCommands(),0);const auto first=reader->aiState().value("plan").toMap();const auto parts=first.value("parts").toList();QCOMPARE(parts.size(),6);for(int index:{1,4})failures.insert(parts[index].toMap().value("wire_body").toString().toUtf8());QVERIFY(reader->startAi("local",first));QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("running").toBool(),15000);QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(reader->translationOverlays().size(),4);const auto kept=reader->translationOverlays();QCOMPARE(server.requests.size(),6);
        readerSurfaceForTest(window)->setProperty("selection",range);readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic-new-model"}});QTRY_COMPARE(readerSurfaceForTest(window)->property("translationSelectionTitle").toString(),QString("Retry Translation"));QCOMPARE(reader->translationSelectionAction(0,0,chars.size()-1,"French","synthetic-new-model").value("ids").toStringList().size(),2);QVariant accepted;QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"performTranslationAction",Q_RETURN_ARG(QVariant,accepted),Q_ARG(QVariant,readerSurfaceForTest(window)->property("translationSelectionContext").value<QJSValue>().toVariant())));QVERIFY(accepted.toBool());QTRY_COMPARE(reader->pendingCommands(),0);const auto retry=reader->aiState().value("plan").toMap();const auto retryParts=retry.value("parts").toList();QCOMPARE(retryParts.size(),2);QCOMPARE(reader->translationOverlays(),kept);QCOMPARE(server.requests.size(),6);QCOMPARE(retry.value("model").toString(),QString("synthetic-new-model"));retrying=true;QVERIFY(reader->startAi("local",retry));QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("running").toBool(),15000);QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(server.requests.size(),8);QCOMPARE(reader->translationOverlays().size(),6);
        for(const auto &part:retryParts){const auto body=part.toMap().value("wire_body").toString().toUtf8();QVERIFY(std::any_of(server.requests.cbegin()+6,server.requests.cend(),[&](const QByteArray &actual){return actual.mid(actual.indexOf("\r\n\r\n")+4)==body;}));}for(const auto &entry:kept)QVERIFY(reader->translationOverlays().contains(entry));QVERIFY(!reader->hasUnsavedChanges());
    }

void ReaderChecks::inplaceTranslationCanvasKeyboardSelectionKeepsTheExplicitSendBoundary() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto previous=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",previous);});qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",scratch.filePath("cache").toUtf8());
        const auto path=scratch.filePath("synthetic-keyboard-translation.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));MockChatServer server;QVERIFY(server.listen());
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic-keyboard"}});view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(!reader->loading() && reader->pageCount()==1 && !reader->pendingCommands());reader->requestText(0);QTRY_VERIFY(reader->textPages().contains("0"));
        auto *pointer=visualItem(window->contentItem(),"pdfPointer");QVERIFY(pointer);window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);QTest::keyClick(window,Qt::Key_L,Qt::ControlModifier);QTest::keyClick(window,Qt::Key_Return);QTest::keyClick(window,Qt::Key_A,Qt::ControlModifier);
        const auto selected=readerSurfaceForTest(window)->property("selection").value<QJSValue>().toVariant().toMap();QCOMPARE(selected.value("page").toInt(),0);QCOMPARE(selected.value("start").toInt(),0);QCOMPARE(selected.value("end").toInt(),reader->textPages().value("0").toMap().value("chars").toList().size()-1);
        QTest::keyClick(window,Qt::Key_L,Qt::ControlModifier|Qt::ShiftModifier);QVERIFY(reader->aiState().value("input").toMap().value("inplace").toBool());QVERIFY(server.requests.isEmpty());auto *panel=window->findChild<QObject *>("aiPanel");QVERIFY(panel);QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(reader->aiState().value("plan").toMap().value("kind").toString(),QString("inplace_translation"));QVERIFY(server.requests.isEmpty());QVERIFY(reader->translationOverlays().isEmpty());
    }

void ReaderChecks::inplaceTranslationOriginalModeFollowsRevisionsAndUndoWithoutRequests() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto previous=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",previous);});qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",scratch.filePath("cache").toUtf8());
        const auto path=scratch.filePath("synthetic-translation-view-state.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",path));MockChatServer server;QVERIFY(server.listen());server.responder=[](const QByteArray &){return MockChatServer::Response{{MockChatServer::delta({{"content","A synthetic saved translation."}}),QByteArray("data: [DONE]\n\n")},20};};
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(!reader->loading() && reader->pageCount()==3 && !reader->pendingCommands());reader->requestText(0);QTRY_VERIFY(reader->textPages().contains("0"));const auto chars=reader->textPages().value("0").toMap().value("chars").toList();
        const QVariantMap request{{"action","TranslateSelection"},{"current_page",0},{"selection",QVariantMap{{"page",0},{"start",0},{"end",chars.size()-1}}},{"question",QVariant{}},{"language","French"},{"history",QVariantList{}},{"region",QVariant{}},{"base_url",server.baseUrl()},{"model","synthetic-view-state"},{"temperature",QVariant{}},{"max_tokens",QVariant{}},{"reasoning_mode","default"},{"reasoning_encoding","none"},{"document_knowledge",false},{"document_knowledge_text",QVariant{}},{"document_knowledge_pages",QVariantList{}}};
        QVERIFY(reader->prepareInplaceTranslation(request));QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(reader->startAi("local",reader->aiState().value("plan").toMap()));QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("running").toBool(),10000);QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(!reader->translationOverlays().isEmpty());const auto count=server.requests.size();
        const auto viewKey=reader->translationOverlays().first().toMap().value("view_key").toString();QVERIFY(!viewKey.isEmpty());
        const auto entry=[&](int page){for(const auto &v:reader->translationOverlays()){const auto e=v.toMap();if(e.value("view_key").toString()==viewKey && e.value("target").toMap().value("page").toInt()==page)return e;}return QVariantMap{};};
        reader->toggleTranslation(entry(0).value("id").toString());QVERIFY(entry(0).value("original").toBool());
        reader->submit("page_stage",{{"operation",QVariantMap{{"Rotate",QVariantMap{{"pages",QVariantList{1}},{"quarter_turns",1}}}}}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);reader->inspectTranslations(0);QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(entry(0).value("original").toBool());
        reader->submit("page_stage",{{"operation",QVariantMap{{"Move",QVariantMap{{"pages",QVariantList{0}},{"destination",2}}}}}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);reader->inspectTranslations(2);QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(entry(2).value("original").toBool());
        reader->submit("page_undo");QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);reader->inspectTranslations(0);QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(entry(0).value("original").toBool());
        reader->submit("page_redo");QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);reader->inspectTranslations(2);QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(entry(2).value("original").toBool());reader->toggleTranslation(entry(2).value("id").toString());QVERIFY(!entry(2).value("original").toBool());
        reader->submit("page_undo");QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);reader->inspectTranslations(0);QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(entry(0).value("original").toBool());
        reader->submit("page_redo");QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);reader->inspectTranslations(2);QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(!entry(2).value("original").toBool());
        reader->submit("document_save");QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);reader->inspectTranslations(2);QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(!entry(2).isEmpty());QVERIFY(!entry(2).value("original").toBool());QVERIFY(!reader->hasUnsavedChanges());QCOMPARE(server.requests.size(),count);
    }

void ReaderChecks::inplaceTranslationResetNotificationsRespectControllerLifetime() {
        QPointer<ReaderController> reader=new ReaderController;
        connect(reader,&ReaderController::translationOverlaysChanged,this,[&]{delete reader.data();},Qt::DirectConnection);
        reader->openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));
        QVERIFY(reader);QTRY_VERIFY(reader.isNull());
    }

void ReaderChecks::inplaceTranslationRejectsAStalePreviewAndCancelledAdmission() {
        ReaderController reader;QSignalSpy completed(&reader,&ReaderController::openFinished);reader.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));QTRY_VERIFY(!completed.isEmpty());QTRY_COMPARE(reader.pendingCommands(),0);
        reader.requestText(0);QTRY_VERIFY(reader.textPages().contains("0"));
        const auto chars=reader.textPages().value("0").toMap().value("chars").toList();
        const QVariantMap request{{"action","TranslateSelection"},{"current_page",0},{"selection",QVariantMap{{"page",0},{"start",0},{"end",chars.size()-1}}},{"question",QVariant{}},{"language","French"},{"history",QVariantList{}},{"region",QVariant{}},{"base_url","http://127.0.0.1:9/v1"},{"model","synthetic-stale"},{"temperature",QVariant{}},{"max_tokens",QVariant{}},{"reasoning_mode","default"},{"reasoning_encoding","none"},{"document_knowledge",false},{"document_knowledge_text",QVariant{}},{"document_knowledge_pages",QVariantList{}}};
        QVERIFY(reader.prepareInplaceTranslation(request));QTRY_COMPARE(reader.pendingCommands(),0);const auto plan=reader.aiState().value("plan").toMap();QVERIFY(!plan.isEmpty());
        reader.setAiInput("language","German");QVERIFY(!reader.startAi("local",plan));QVERIFY(!reader.aiState().value("running").toBool());
        QVERIFY(reader.prepareInplaceTranslation(request));QTRY_COMPARE(reader.pendingCommands(),0);const auto next=reader.aiState().value("plan").toMap();QVERIFY(!next.isEmpty());reader.invalidateAiPlan();QVERIFY(!reader.startAi("local",next));
        QVERIFY(reader.prepareInplaceTranslation(request));QTRY_COMPARE(reader.pendingCommands(),0);const auto sendingPlan=reader.aiState().value("plan").toMap();
        bool sendReentered=false;const auto sendConnection=connect(&reader,&ReaderController::aiStateChanged,&reader,[&]{if(!sendReentered && reader.aiState().value("running").toBool()){sendReentered=true;reader.setAiInput("language","Dutch");}},Qt::DirectConnection);
        QVERIFY(!reader.startAi("local",sendingPlan));QVERIFY(sendReentered);QVERIFY(!reader.aiState().value("running").toBool());disconnect(sendConnection);QTRY_COMPARE(reader.pendingCommands(),0);
        bool reentered=false;const auto connection=connect(&reader,&ReaderController::aiStateChanged,&reader,[&]{if(!reentered && reader.aiState().value("status").toString().startsWith("Preparing in-place")){reentered=true;reader.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/multipage.pdf"));}},Qt::DirectConnection);
        QVERIFY(!reader.prepareInplaceTranslation(request));QVERIFY(reentered);disconnect(connection);QTRY_VERIFY(!reader.loading() && reader.pageCount()==3 && !reader.pendingCommands());QVERIFY(reader.translationOverlays().isEmpty());QVERIFY(reader.aiState().value("plan").toMap().isEmpty());
    }

void ReaderChecks::summaryCacheReopensCompletedBatchAndSingleRowsWithoutRequests_data() {
        QTest::addColumn<QString>("theme");QTest::newRow("light")<<QString("light");QTest::newRow("dark")<<QString("dark");
    }

void ReaderChecks::summaryCacheReopensCompletedBatchAndSingleRowsWithoutRequests() {
        QFETCH(QString,theme);QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto previous=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",previous);});const auto cache=scratch.filePath("cache");qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",cache.toUtf8());
        const auto path=scratch.filePath("synthetic-cached-summary.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",path));QFile pdf(path);QVERIFY(pdf.open(QIODevice::ReadOnly));const auto original=pdf.readAll();pdf.close();MockChatServer server;QVERIFY(server.listen());
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;readerSurfaceForTest(window)->setProperty("appearance",theme);window->resize(760,700);QSignalSpy warnings(&view.engine,&QQmlEngine::warnings);readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic-cache-model"}});view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_COMPARE(reader->pageCount(),3);QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showAiPanel",Q_ARG(QVariant,true)));auto *panel=window->findChild<QObject *>("aiPanel");QVERIFY(panel);
        QVERIFY(QMetaObject::invokeMethod(panel,"prepareBatch",Q_ARG(QVariant,"Page"),Q_ARG(QVariant,0),Q_ARG(QVariant,-1)));QTRY_COMPARE(reader->pendingCommands(),0);const auto plan=reader->aiState().value("plan").toMap();const auto parts=plan.value("parts").toList();QCOMPARE(parts.size(),3);QHash<QByteArray,QString> markers;for(int i=0;i<parts.size();++i)markers.insert(parts[i].toMap().value("wire_body").toString().toUtf8(),QString("SAVED_BATCH_%1").arg(i));bool refresh=false;
        server.responder=[&](const QByteArray &body){return MockChatServer::Response{{MockChatServer::delta({{"content",refresh?QString("SAVED_SINGLE_REFRESH"):markers.value(body,QString("UNEXPECTED_BODY"))}}),QByteArray("data: [DONE]\n\n")},20};};
        QVERIFY(reader->startAi("local",plan));QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("running").toBool(),10000);QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(server.requests.size(),3);
        QString cachePath;QDirIterator files(cache,{"summaries.json"},QDir::Files,QDirIterator::Subdirectories);while(files.hasNext())cachePath=files.next();QVERIFY(!cachePath.isEmpty());QFile stored(cachePath);QVERIFY(stored.open(QIODevice::ReadOnly));QCOMPARE(QJsonDocument::fromJson(stored.readAll()).object().value("entries").toArray().size(),3);stored.close();
        const auto generation=reader->documentGeneration();reader->openFile(QUrl::fromLocalFile(path));QTRY_VERIFY(reader->documentGeneration()!=generation);QTRY_COMPARE(reader->pageCount(),3);QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(QMetaObject::invokeMethod(panel,"prepareBatch",Q_ARG(QVariant,"Page"),Q_ARG(QVariant,0),Q_ARG(QVariant,-1)));QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(reader->aiState().value("plan").toMap().isEmpty());QCOMPARE(server.requests.size(),3);
        for(int i=0;i<3;++i){const auto row=reader->summaryBatchState().value("rows").toMap().value(QString("page:%1").arg(i+1)).toMap();QCOMPARE(row.value("state").toString(),QString("ready"));QCOMPARE(row.value("result").toMap().value("output").toString(),QString("SAVED_BATCH_%1").arg(i));QCOMPARE(row.value("result").toMap().value("responsePlan").toMap().value("source_pages").toList(),QVariantList{i+1});}
        reader->loadSummaryCatalog("Page");QTRY_COMPARE(reader->pendingCommands(),0);auto *entry=qobject_cast<QQuickItem *>(window->findChild<QObject *>("openSummaryCatalog"));QVERIFY(entry);window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);entry->forceActiveFocus();QTest::keyClick(window,Qt::Key_Space);auto *dialog=window->findChild<QObject *>("summaryCatalogDialog");QVERIFY(dialog);QTRY_VERIFY(dialog->property("visible").toBool());auto *content=dialog->property("contentItem").value<QQuickItem *>();QVERIFY(content);QQuickItem *open=nullptr;QTRY_VERIFY((open=visualItem(content,"openCachedSummaryCatalogRow")));QCOMPARE(open->property("unitId").toString(),QString("page:1"));QVERIFY(open->isEnabled());open->forceActiveFocus();QTest::keyClick(window,Qt::Key_Space);QTRY_VERIFY(!dialog->property("visible").toBool());QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(reader->aiState().value("output").toString(),QString("SAVED_BATCH_0"));QVERIFY(reader->aiState().value("status").toString().contains("Nothing sent"));QCOMPARE(server.requests.size(),3);
        QVERIFY(reader->setSummaryLanguageDraft("fr",reader->documentGeneration()));QVERIFY(reader->applySummaryLanguage(reader->documentGeneration()));reader->openCachedSummary("page:1","synthetic-cache-model");QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(reader->aiState().value("status").toString().contains("No saved summary"));QVERIFY(reader->aiState().value("output").toString().isEmpty());QCOMPARE(server.requests.size(),3);
        QVERIFY(reader->setSummaryLanguageDraft("",reader->documentGeneration()));QVERIFY(reader->applySummaryLanguage(reader->documentGeneration()));refresh=true;QVERIFY(QMetaObject::invokeMethod(panel,"prepareUnit",Q_ARG(QVariant,"page:1")));QTRY_COMPARE(reader->pendingCommands(),0);const auto single=reader->aiState().value("plan").toMap();QCOMPARE(single.value("parts").toList().first().toMap().value("wire_body"),parts.first().toMap().value("wire_body"));QVERIFY(reader->startAi("local",single));QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("running").toBool(),10000);QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(server.requests.size(),4);QVERIFY(reader->aiState().value("cacheWarning").toString().isEmpty());QVERIFY(stored.open(QIODevice::ReadOnly));QVERIFY(stored.readAll().contains("SAVED_SINGLE_REFRESH"));stored.close();
        server.responder=[&](const QByteArray &){return MockChatServer::Response{{MockChatServer::delta({{"content","PARTIAL_MUST_NOT_REPLACE"}}),QByteArray("data: [DONE]\n\n")},20,200,true};};
        QVERIFY(QMetaObject::invokeMethod(panel,"prepareUnit",Q_ARG(QVariant,"page:1")));QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(reader->startAi("local",reader->aiState().value("plan").toMap()));QTRY_VERIFY(reader->aiState().value("output").toString().contains("PARTIAL_MUST_NOT_REPLACE"));reader->cancelAi();QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("running").toBool(),10000);QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(server.requests.size(),5);QVERIFY(stored.open(QIODevice::ReadOnly));const auto kept=stored.readAll();stored.close();QVERIFY(kept.contains("SAVED_SINGLE_REFRESH"));QVERIFY(!kept.contains("PARTIAL_MUST_NOT_REPLACE"));
        reader->openFile(QUrl::fromLocalFile(path));QTRY_VERIFY(!reader->loading());QTRY_COMPARE(reader->pageCount(),3);QTRY_COMPARE(reader->pendingCommands(),0);reader->loadSummaryCatalog("Page");QTRY_COMPARE(reader->pendingCommands(),0);reader->openCachedSummary("page:1","synthetic-cache-model");QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(reader->aiState().value("output").toString(),QString("SAVED_SINGLE_REFRESH"));QCOMPARE(server.requests.size(),5);
        for(const bool duringAdmission:{true,false}) {
            bool superseded=false;const auto signal=duringAdmission?&ReaderController::commandsChanged:&ReaderController::aiStateChanged;
            const auto admitted=connect(reader,signal,this,[&]{if(!superseded && (!duringAdmission || reader->pendingCommands()>0)){superseded=true;reader->openCachedSummary("page:1","synthetic-other-model");}});
            reader->openCachedSummary("page:1","synthetic-cache-model");QTRY_COMPARE(reader->pendingCommands(),0);disconnect(admitted);QVERIFY(superseded);QVERIFY(reader->aiState().value("output").toString().isEmpty());QVERIFY(reader->aiState().value("status").toString().contains("No saved summary"));QCOMPARE(server.requests.size(),5);
            reader->openCachedSummary("page:1","synthetic-cache-model");QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(reader->aiState().value("output").toString(),QString("SAVED_SINGLE_REFRESH"));
        }
        QVERIFY(!reader->hasUnsavedChanges());QVERIFY(pdf.open(QIODevice::ReadOnly));QCOMPARE(pdf.readAll(),original);QCOMPARE(warnings.size(),0);
        const auto evidence=qEnvironmentVariable("LYRA_READER_SUMMARY_CACHE_EVIDENCE");if(!evidence.isEmpty()){QTest::qWait(80);QVERIFY(window->grabWindow().save(evidence+"-"+theme+".png"));}
    }

void ReaderChecks::summaryCacheCancelKeepsOnlyCompletedRowsAndTheNextPreviewSendsNothing() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto previous=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",previous);});qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",scratch.filePath("cache").toUtf8());const auto path=scratch.filePath("synthetic-summary-cancel.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",path));MockChatServer server;QVERIFY(server.listen());NativeCorpus::Viewer view;QVERIFY(view.window);readerSurfaceForTest(view.window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic-cache-cancel"}});view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_COMPARE(reader->pageCount(),3);QTRY_COMPARE(reader->pendingCommands(),0);auto *panel=view.window->findChild<QObject *>("aiPanel");QVERIFY(panel);QVERIFY(QMetaObject::invokeMethod(panel,"prepareBatch",Q_ARG(QVariant,"Page"),Q_ARG(QVariant,0),Q_ARG(QVariant,-1)));QTRY_COMPARE(reader->pendingCommands(),0);const auto plan=reader->aiState().value("plan").toMap();const auto first=plan.value("parts").toList().first().toMap().value("wire_body").toString().toUtf8();server.responder=[&](const QByteArray &body){return body==first?MockChatServer::Response{{MockChatServer::delta({{"content","COMPLETE_CACHED_BEFORE_CANCEL"}}),QByteArray("data: [DONE]\n\n")},20}:MockChatServer::Response{{MockChatServer::delta({{"content","PARTIAL_NOT_CACHED"}}),QByteArray("data: [DONE]\n\n")},20,200,true};};QVERIFY(reader->startAi("local",plan));QTRY_COMPARE(reader->summaryBatchState().value("rows").toMap().value("page:1").toMap().value("state").toString(),QString("ready"));QVERIFY2(reader->summaryBatchState().value("rows").toMap().value("page:1").toMap().value("cache_warning").toString().isEmpty(),qPrintable(reader->summaryBatchState().value("rows").toMap().value("page:1").toMap().value("cache_warning").toString()));QString completedCache;QDirIterator savedFiles(scratch.filePath("cache"),{"summaries.json"},QDir::Files,QDirIterator::Subdirectories);while(savedFiles.hasNext())completedCache=savedFiles.next();QVERIFY(!completedCache.isEmpty());QFile completedFile(completedCache);QVERIFY(completedFile.open(QIODevice::ReadOnly));QVERIFY(completedFile.readAll().contains("COMPLETE_CACHED_BEFORE_CANCEL"));completedFile.close();reader->cancelAi();QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("running").toBool(),10000);QTRY_COMPARE(reader->pendingCommands(),0);const auto sent=server.requests.size();
        reader->openFile(QUrl::fromLocalFile(path));QTRY_VERIFY(!reader->loading());QTRY_COMPARE(reader->pageCount(),3);QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(QMetaObject::invokeMethod(panel,"prepareBatch",Q_ARG(QVariant,"Page"),Q_ARG(QVariant,0),Q_ARG(QVariant,-1)));QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(server.requests.size(),sent);const auto rows=reader->summaryBatchState().value("rows").toMap();QCOMPARE(rows.value("page:1").toMap().value("result").toMap().value("output").toString(),QString("COMPLETE_CACHED_BEFORE_CANCEL"));QCOMPARE(rows.value("page:1").toMap().value("state").toString(),QString("ready"));QCOMPARE(rows.value("page:2").toMap().value("state").toString(),QString("prepared"));QVERIFY(rows.value("page:2").toMap().value("result").toMap().value("output").toString().isEmpty());QCOMPARE(reader->aiState().value("plan").toMap().value("parts").toList().size(),2);QVERIFY(!reader->hasUnsavedChanges());
    }

void ReaderChecks::layeredSummaryBatchKeepsCanonicalBodiesConcurrencyAndRowIdentity_data() {
        QTest::addColumn<QString>("theme");QTest::newRow("light")<<QString("light");QTest::newRow("dark")<<QString("dark");
    }

void ReaderChecks::layeredSummaryBatchKeepsCanonicalBodiesConcurrencyAndRowIdentity() {
        QFETCH(QString,theme);
        const auto auditPath=qEnvironmentVariable("LYRA_READER_DOCUMENT_CACHE_DIR")+"/Audit/ai-requests.jsonl";
        const auto auditRows=[&]{QList<QJsonObject> rows;QFile audit(auditPath);if(audit.open(QIODevice::ReadOnly))for(const auto &line:audit.readAll().split('\n'))if(!line.isEmpty())rows.append(QJsonDocument::fromJson(line).object());return rows;};const auto initialAudit=auditRows().size();
        MockChatServer server;QVERIFY(server.listen());QTemporaryDir scratch;const auto path=scratch.filePath("synthetic-batch.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",path));QFile file(path);QVERIFY(file.open(QIODevice::ReadOnly));const auto original=file.readAll();file.close();NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;readerSurfaceForTest(window)->setProperty("appearance",theme);window->resize(700,600);QSignalSpy warnings(&view.engine,&QQmlEngine::warnings);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_COMPARE(reader->pageCount(),3);QTRY_COMPARE(reader->pendingCommands(),0);readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic-batch"}});QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showAiPanel",Q_ARG(QVariant,true)));auto *panel=window->findChild<QObject *>("aiPanel");QVERIFY(panel);QVERIFY(QMetaObject::invokeMethod(panel,"prepareBatch",Q_ARG(QVariant,"Page"),Q_ARG(QVariant,0),Q_ARG(QVariant,-1)));QTRY_COMPARE(reader->pendingCommands(),0);const auto first=reader->aiState().value("plan").toMap();QCOMPARE(first.value("kind").toString(),QString("summary_batch"));QVERIFY(reader->setSummaryLanguageDraft("French",reader->documentGeneration()));QVERIFY(reader->applySummaryLanguage(reader->documentGeneration()));QVERIFY(!reader->startAi("local",first));QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_COMPARE(reader->pendingCommands(),0);const auto plan=reader->aiState().value("plan").toMap();const auto parts=plan.value("parts").toList();QCOMPARE(parts.size(),3);QCOMPARE(server.requests.size(),0);
        auto *disclosure=visualItem(window->contentItem(),"summaryBatchLimits");QVERIFY2(disclosure,"The batch view must disclose the shared request and concurrency bounds");QVERIFY(disclosure->isVisible());const auto sharedLimits=reader->summaryBatchState().value("limits").toMap();QCOMPARE(disclosure->property("text").toString(),QString("Up to %1 requests per batch · %2 in flight").arg(sharedLimits.value("max_requests_per_batch").toInt()).arg(sharedLimits.value("max_concurrent_requests").toInt()));QVERIFY(disclosure->mapRectToItem(window->contentItem(),disclosure->boundingRect()).right()<=window->width()+.5);
        auto *dialog=window->findChild<QObject *>("aiPayloadDialog");QVERIFY(dialog);QVERIFY(QMetaObject::invokeMethod(dialog,"open"));QTRY_VERIFY(dialog->property("visible").toBool());auto *picker=window->findChild<QObject *>("summaryBatchPayloadRow");auto *payload=window->findChild<QObject *>("aiWirePayload");QVERIFY(picker && payload);QHash<QByteArray,QString> markers;
        for(int i=0;i<parts.size();++i){const auto body=parts[i].toMap().value("wire_body").toString();QVERIFY(body.contains("French"));QVERIFY(picker->setProperty("currentIndex",i));QTRY_COMPARE(payload->property("text").toString(),body);markers.insert(body.toUtf8(),QString("BATCH-ROW-%1").arg(i));}QVERIFY(QMetaObject::invokeMethod(dialog,"close"));QTRY_VERIFY(!dialog->property("visible").toBool());QCOMPARE(server.requests.size(),0);
        QHash<QByteArray,int> attempts;server.responder=[&](const QByteArray &body){if(!markers.contains(body))return MockChatServer::Response{{"unknown synthetic body"},0,400};const auto marker=markers.value(body);const auto attempt=++attempts[body];if(marker=="BATCH-ROW-1" && attempt==2)return MockChatServer::Response{{QByteArray("{\"error\":{\"message\":\"Synthetic row refusal\"}}")},0,500};return MockChatServer::Response{{MockChatServer::delta({{"content",marker}}),MockChatServer::delta({{"reasoning_content","WHY_"+marker}}),MockChatServer::usage(),QByteArray("data: [DONE]\n\n")},250};};
        auto *send=visualItem(window->contentItem(),"sendAiRequest");QVERIFY(send);window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);send->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(window,Qt::Key_Space);QTRY_COMPARE(server.requests.size(),2);QVERIFY(reader->aiState().value("running").toBool());QVERIFY(reader->setSummaryLanguageDraft("German",reader->documentGeneration()));QVERIFY(!reader->applySummaryLanguage(reader->documentGeneration()));
        const auto currentAnswer=[&]() -> QQuickItem * {
            auto *row=visualItem(window->contentItem(),"summaryBatchRow_page:1");
            if(!row)return nullptr;
            for(auto *result:row->findChildren<QObject *>())
                if(result->property("answerName").toString()==QStringLiteral("summaryBatchAnswer_page:1")
                        && result->property("value").isValid())
                    return qobject_cast<QQuickItem *>(result->property("textControl").value<QObject *>());
            return nullptr;
        };
        // AiResult replaces its empty placeholder when Markdown blocks arrive.
        // Observe its canonical text control instead of retaining the deleted placeholder.
        QPointer<QQuickItem> answer;QTRY_VERIFY((answer=currentAnswer()) && answer->isVisible()
            && answer->property("text").toString().contains("BATCH-ROW-0"));
        QPointer<QQuickItem> stable(answer);answer->forceActiveFocus(Qt::TabFocusReason);QTest::qWait(150);QVERIFY(stable);QCOMPARE(currentAnswer(),stable.data());QCOMPARE(window->activeFocusItem(),stable.data());
        QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("running").toBool(),10000);QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(server.requests.size(),3);const auto limit=reader->summaryBatchState().value("limits").toMap().value("max_concurrent_requests").toInt();QCOMPARE(server.maximumActiveRequests,limit);QCOMPARE(reader->summaryBatchState().value("phase").toString(),QString("finished"));QCOMPARE(reader->summaryBatchState().value("ready").toInt(),3);QSet<QByteArray> sent;
        for(const auto &request:server.requests)sent.insert(request.mid(request.indexOf("\r\n\r\n")+4));QCOMPARE(sent,QSet<QByteArray>(markers.keyBegin(),markers.keyEnd()));
        for(int i=0;i<3;++i){const auto row=reader->summaryBatchState().value("rows").toMap().value(QString("page:%1").arg(i+1)).toMap();const auto result=row.value("result").toMap();QCOMPARE(row.value("state").toString(),QString("ready"));QCOMPARE(result.value("output").toString(),QString("BATCH-ROW-%1").arg(i));QCOMPARE(result.value("reasoning").toString(),QString("WHY_BATCH-ROW-%1").arg(i));QCOMPARE(result.value("unitLanguage").toString(),QString("French"));QCOMPARE(result.value("usage").toMap().value("total_tokens").toInt(),10);QCOMPARE(result.value("responsePlan").toMap().value("source_pages").toList(),QVariantList{i+1});}
        for(int retry=0;retry<2;++retry){QVERIFY(QMetaObject::invokeMethod(panel,"prepareBatch",Q_ARG(QVariant,"Page"),Q_ARG(QVariant,0),Q_ARG(QVariant,1)));QTRY_COMPARE(reader->pendingCommands(),0);const auto one=reader->aiState().value("plan").toMap();QCOMPARE(one.value("parts").toList().size(),1);QCOMPARE(one.value("parts").toList().first().toMap().value("wire_body"),parts[1].toMap().value("wire_body"));QVERIFY(reader->startAi("local",one));QVERIFY(!reader->startAi("local",one));QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("running").toBool(),10000);QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(server.requests.size(),4+retry);const auto rows=reader->summaryBatchState().value("rows").toMap();QCOMPARE(rows.value("page:1").toMap().value("result").toMap().value("output").toString(),QString("BATCH-ROW-0"));QCOMPARE(rows.value("page:3").toMap().value("result").toMap().value("output").toString(),QString("BATCH-ROW-2"));QCOMPARE(rows.value("page:2").toMap().value("state").toString(),retry?QString("ready"):QString("failed"));if(!retry){QCOMPARE(reader->summaryBatchState().value("phase").toString(),QString("failed"));QVERIFY(rows.value("page:2").toMap().value("result").toMap().value("failure").toMap().contains("code"));}}
        const auto proof=reader->summaryBatchState().value("rows").toMap().value("page:1").toMap().value("result").toMap().value("responsePlan");QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,2),Q_ARG(QVariant,0)));QTRY_COMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),2);QVERIFY(QMetaObject::invokeMethod(panel,"followHistoryLink",Q_ARG(QVariant,"p.2"),Q_ARG(QVariant,proof)));QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),2);QVERIFY(QMetaObject::invokeMethod(panel,"followHistoryLink",Q_ARG(QVariant,"p.1"),Q_ARG(QVariant,proof)));QTRY_COMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),0);
        QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(!reader->aiState().contains("plan"));QCOMPARE(server.requests.size(),5);QTRY_COMPARE(auditRows().size(),initialAudit+5);for(qsizetype i=initialAudit;i<auditRows().size();++i)QCOMPARE(auditRows()[i].value("action").toString(),QString("summary_layer"));
        QFile audit(auditPath);QVERIFY(audit.open(QIODevice::ReadOnly));const auto auditBytes=audit.readAll();for(const auto &privateValue:{QByteArray("synthetic-batch.pdf"),QByteArray("BATCH_ANSWER"),QByteArray("French")})QVERIFY(!auditBytes.contains(privateValue));QVERIFY(!reader->hasUnsavedChanges());QVERIFY(file.open(QIODevice::ReadOnly));QCOMPARE(file.readAll(),original);QCOMPARE(warnings.size(),0);const auto evidence=qEnvironmentVariable("LYRA_READER_SUMMARY_BATCH_EVIDENCE");if(!evidence.isEmpty()){QTest::qWait(80);QVERIFY(window->grabWindow().save(evidence+"-"+theme+".png"));}
    }

void ReaderChecks::layeredSummaryBatchStopsQueuedRequestsAndDropsOldDocumentCallbacks() {
        MockChatServer server;QVERIFY(server.listen());QTemporaryDir scratch;const auto path=scratch.filePath("synthetic-bounded-batch.pdf"),other=scratch.filePath("synthetic-next-document.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/index-past-120.pdf",path));QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",other));NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;QSignalSpy warnings(&view.engine,&QQmlEngine::warnings);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_COMPARE(reader->pageCount(),130);QTRY_COMPARE(reader->pendingCommands(),0);readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic-cancel-batch"}});QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showAiPanel",Q_ARG(QVariant,true)));auto *panel=window->findChild<QObject *>("aiPanel");QVERIFY(panel);QVERIFY(QMetaObject::invokeMethod(panel,"prepareBatch",Q_ARG(QVariant,"Page"),Q_ARG(QVariant,0),Q_ARG(QVariant,-1)));QTRY_COMPARE(reader->pendingCommands(),0);const auto plan=reader->aiState().value("plan").toMap();const auto parts=plan.value("parts").toList();const auto limits=reader->summaryBatchState().value("limits").toMap();QCOMPARE(parts.size(),limits.value("max_requests_per_batch").toInt());const auto first=parts.first().toMap().value("wire_body").toString().toUtf8();server.responder=[&](const QByteArray &body){return body==first?MockChatServer::Response{{MockChatServer::delta({{"content","COMPLETE_BEFORE_STOP"}}),QByteArray("data: [DONE]\n\n")},30}:MockChatServer::Response{{MockChatServer::delta({{"content","PARTIAL_BEFORE_STOP"}}),QByteArray("data: [DONE]\n\n")},20,200,true};};QVERIFY(reader->startAi("local",plan));QTRY_COMPARE(server.requests.size(),limits.value("max_concurrent_requests").toInt()+1);QTRY_COMPARE(reader->summaryBatchState().value("rows").toMap().value("page:1").toMap().value("state").toString(),QString("ready"));reader->cancelAi();QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("running").toBool(),10000);QTRY_COMPARE(reader->pendingCommands(),0);QTRY_COMPARE(server.activeConnections(),0);const auto count=server.requests.size();QTest::qWait(150);QCOMPARE(server.requests.size(),count);const auto completed=reader->summaryBatchState().value("rows").toMap().value("page:1").toMap();QCOMPARE(completed.value("state").toString(),QString("ready"));QCOMPARE(completed.value("result").toMap().value("output").toString(),QString("COMPLETE_BEFORE_STOP"));QCOMPARE(reader->summaryBatchState().value("phase").toString(),QString("cancelled"));
        QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_COMPARE(reader->pendingCommands(),0);const auto next=reader->aiState().value("plan").toMap();QCOMPARE(next.value("parts").toList().size(),parts.size()-1);QVERIFY(reader->startAi("local",next));QTRY_VERIFY(server.requests.size()>count);const auto generation=reader->documentGeneration();reader->openFile(QUrl::fromLocalFile(other));QTRY_COMPARE(reader->pageCount(),1);QTRY_COMPARE(reader->pendingCommands(),0);QTRY_COMPARE(server.activeConnections(),0);const auto after=server.requests.size();QTest::qWait(150);QCOMPARE(server.requests.size(),after);QVERIFY(reader->summaryBatchState().isEmpty());QVERIFY(!reader->aiState().contains("plan"));QVERIFY(!reader->prepareSummaryBatch("Page",0,{},generation));
        QVERIFY(QMetaObject::invokeMethod(panel,"prepareBatch",Q_ARG(QVariant,"Page"),Q_ARG(QVariant,0),Q_ARG(QVariant,-1)));QTRY_COMPARE(reader->pendingCommands(),0);const auto staleConnection=reader->aiState().value("plan").toMap();QVERIFY(!staleConnection.isEmpty());readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic-changed-batch"}});QVERIFY(!reader->startAi("local",staleConnection));QCOMPARE(server.requests.size(),after);
        QVERIFY(QMetaObject::invokeMethod(panel,"prepareBatch",Q_ARG(QVariant,"Page"),Q_ARG(QVariant,0),Q_ARG(QVariant,-1)));QTRY_COMPARE(reader->pendingCommands(),0);const auto revisionPlan=reader->aiState().value("plan").toMap();QVERIFY(reader->startAi("local",revisionPlan));QTRY_VERIFY(server.requests.size()>after);const auto revisionGeneration=reader->documentGeneration();const QVariantMap rotation{{"operation",QVariantMap{{"Rotate",QVariantMap{{"pages",QVariantList{0}},{"quarter_turns",1}}}}}};reader->submit("page_stage",rotation);QTRY_VERIFY(reader->error().contains("Cancel the active AI request"));QCOMPARE(reader->documentGeneration(),revisionGeneration);reader->cancelAi();QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("running").toBool(),10000);QTRY_COMPARE(reader->pendingCommands(),0);reader->submit("page_stage",rotation);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);QTRY_VERIFY(reader->documentGeneration()!=revisionGeneration);QTRY_COMPARE(server.activeConnections(),0);QVERIFY(reader->summaryBatchState().isEmpty());QVERIFY(!reader->startAi("local",revisionPlan));reader->submit("document_discard");QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);QVERIFY(!reader->hasUnsavedChanges());const auto afterRevision=server.requests.size();
        QVERIFY(QMetaObject::invokeMethod(panel,"prepareBatch",Q_ARG(QVariant,"Page"),Q_ARG(QVariant,0),Q_ARG(QVariant,-1)));QTRY_COMPARE(reader->pendingCommands(),0);const auto unsent=reader->aiState().value("plan").toMap();QVERIFY(!unsent.isEmpty());bool reopened=false;const auto connection=connect(reader,&ReaderController::aiStateChanged,this,[&]{if(!reopened && reader->aiState().value("status").toString()==QStringLiteral("Starting the summary batch…")){reopened=true;reader->openFile(QUrl::fromLocalFile(other));}});QVERIFY(!reader->startAi("local",unsent));QVERIFY(reopened);disconnect(connection);QTRY_COMPARE(reader->pageCount(),1);QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(server.requests.size(),afterRevision);QVERIFY(reader->summaryBatchState().isEmpty());QCOMPARE(warnings.size(),0);QVERIFY(!reader->hasUnsavedChanges());
    }

void ReaderChecks::singleSummaryUnitPreviewSendCancelAndRetryUseTheExistingTransport_data() {
        QTest::addColumn<QString>("theme");QTest::newRow("light")<<QString("light");QTest::newRow("dark")<<QString("dark");
    }

void ReaderChecks::singleSummaryUnitPreviewSendCancelAndRetryUseTheExistingTransport() {
        QFETCH(QString,theme);MockChatServer server;QVERIFY(server.listen());
        server.responses.append({{MockChatServer::delta({{"reasoning_content","Summary rationale"}}),MockChatServer::delta({{"content","UNIT_ANSWER [p.25] invented [p.26]"}}),MockChatServer::usage(),QByteArray("data: [DONE]\n\n")},20});
        server.responses.append({{MockChatServer::delta({{"content","UNIT_PARTIAL"}}),QByteArray("data: [DONE]\n\n")},20,200,true});
        server.responses.append({{MockChatServer::delta({{"content","UNIT_RETRY"}}),QByteArray("data: [DONE]\n\n")},20});
        const auto auditPath=qEnvironmentVariable("LYRA_READER_DOCUMENT_CACHE_DIR")+"/Audit/ai-requests.jsonl";
        const auto auditRows=[&]{QList<QJsonObject> rows;QFile file(auditPath);if(file.open(QIODevice::ReadOnly))for(const auto &line:file.readAll().split('\n'))if(!line.isEmpty())rows.append(QJsonDocument::fromJson(line).object());return rows;};const auto initialAudit=auditRows().size();
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("unit-summary.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/index-past-120.pdf",path));QFile original(path);QVERIFY(original.open(QIODevice::ReadOnly));const auto originalBytes=original.readAll();original.close();
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;readerSurfaceForTest(window)->setProperty("appearance",theme);QSignalSpy warnings(&view.engine,&QQmlEngine::warnings);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_COMPARE(reader->pageCount(),130);QTRY_COMPARE(reader->pendingCommands(),0);readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic-unit-model"}});QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showAiPanel",Q_ARG(QVariant,true)));auto *panel=window->findChild<QObject *>("aiPanel");QVERIFY(panel);
        reader->setAiInput("action",2);reader->setAiInput("question","UNSENT_UNIT_QUESTION");reader->loadSummaryCatalog("Page",24);QTRY_COMPARE(reader->pendingCommands(),0);
        auto *entry=qobject_cast<QQuickItem *>(window->findChild<QObject *>("openSummaryCatalog"));QVERIFY(entry);window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);entry->forceActiveFocus();QTest::keyClick(window,Qt::Key_Space);auto *dialog=window->findChild<QObject *>("summaryCatalogDialog");QVERIFY(dialog);QTRY_VERIFY(dialog->property("visible").toBool());auto *content=dialog->property("contentItem").value<QQuickItem *>();QVERIFY(content);QQuickItem *preview=nullptr;QTRY_VERIFY((preview=visualItem(content,"previewSummaryCatalogRow")));QCOMPARE(preview->property("unitId").toString(),QString("page:25"));preview->forceActiveFocus();QTest::keyClick(window,Qt::Key_Space);QTRY_VERIFY(!dialog->property("visible").toBool());QTRY_COMPARE(reader->pendingCommands(),0);
        const auto plan=reader->aiState().value("plan").toMap();QVERIFY2(!plan.isEmpty(),qPrintable(reader->aiState().value("status").toString()));QCOMPARE(plan.value("action").toString(),QString("SummarizePageLine"));QCOMPARE(plan.value("source_pages").toList(),QVariantList{25});QCOMPARE(reader->summaryUnitContext().value("id").toString(),QString("page:25"));QCOMPARE(server.requests.size(),0);QCOMPARE(auditRows().size(),initialAudit);const auto wire=plan.value("parts").toList().first().toMap().value("wire_body").toString().toUtf8();QVERIFY(!wire.isEmpty());QVERIFY(!wire.contains("UNSENT_UNIT_QUESTION"));
        auto *prepareButton=window->findChild<QObject *>("prepareAiRequest");QVERIFY(prepareButton);QVERIFY(prepareButton->property("enabled").toBool());QCOMPARE(prepareButton->property("text").toString(),QString("Preview Summary"));auto *target=window->findChild<QObject *>("aiSummaryTarget");QVERIFY(target);QVERIFY(!target->property("visible").toBool());auto *title=window->findChild<QObject *>("aiSummaryUnitTitle");QVERIFY(title);QVERIFY(title->property("text").toString().contains("25"));
        QVERIFY(reader->startAi("local",plan));QTRY_COMPARE(server.requests.size(),1);QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("running").toBool(),10000);QTRY_COMPARE(reader->pendingCommands(),0);const auto body=server.requests.first().mid(server.requests.first().indexOf("\r\n\r\n")+4);QCOMPARE(body,wire);QVERIFY(reader->aiState().value("output").toString().contains("UNIT_ANSWER"));QCOMPARE(reader->aiState().value("reasoning").toString(),QString("Summary rationale"));QCOMPARE(reader->aiState().value("usage").toMap().value("total_tokens").toInt(),10);QVERIFY(reader->aiState().value("unitTitle").toString().contains("25"));
        const auto previousPage=readerSurfaceForTest(window)->property("currentPage");QVERIFY(QMetaObject::invokeMethod(panel,"followLink",Q_ARG(QVariant,"p.26")));QCOMPARE(readerSurfaceForTest(window)->property("currentPage"),previousPage);QVERIFY(QMetaObject::invokeMethod(panel,"followLink",Q_ARG(QVariant,"p.25")));QTRY_COMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),24);
        reader->loadSummaryCatalog("Abstract");QTRY_COMPARE(reader->pendingCommands(),0);reader->setAiInput("view","translation");reader->setAiInput("view","summary");QCOMPARE(reader->summaryUnitContext().value("id").toString(),QString("page:25"));QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_COMPARE(reader->pendingCommands(),0);const auto retryPlan=reader->aiState().value("plan").toMap();QCOMPARE(retryPlan,plan);QVERIFY(reader->startAi("local",retryPlan));QTRY_COMPARE(server.requests.size(),2);QTRY_VERIFY(reader->aiState().value("output").toString().contains("UNIT_PARTIAL"));reader->cancelAi();QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("running").toBool(),10000);QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(reader->aiState().value("output").toString().contains("UNIT_PARTIAL"));QVERIFY(reader->startAi("local",retryPlan));QTRY_COMPARE(server.requests.size(),3);QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("running").toBool(),10000);QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(reader->aiState().value("output").toString(),QString("UNIT_RETRY"));
        QTRY_COMPARE(auditRows().size(),initialAudit+3);for(qsizetype i=initialAudit;i<auditRows().size();++i)QCOMPARE(auditRows()[i].value("action").toString(),QString("summary_layer"));QCOMPARE(auditRows()[initialAudit+1].value("outcome").toString(),QString("cancelled"));QFile audit(auditPath);QVERIFY(audit.open(QIODevice::ReadOnly));const auto auditBytes=audit.readAll();for(const auto &secret:{QByteArray("unit-summary.pdf"),QByteArray("UNIT_ANSWER"),QByteArray("UNSENT_UNIT_QUESTION")})QVERIFY(!auditBytes.contains(secret));
        window->resize(700,600);QTest::qWait(80);const auto output=qEnvironmentVariable("LYRA_READER_SUMMARY_UNIT_EVIDENCE");if(!output.isEmpty())QVERIFY(window->grabWindow().save(output+"-"+theme+".png"));
        reader->clearSummaryUnit();QVERIFY(reader->summaryUnitContext().isEmpty());QVERIFY(!reader->aiState().contains("plan"));QVERIFY(target->property("visible").toBool());QVERIFY(!reader->hasUnsavedChanges());QVERIFY(original.open(QIODevice::ReadOnly));QCOMPARE(original.readAll(),originalBytes);QCOMPARE(warnings.size(),0);
    }

void ReaderChecks::summaryUnitAndOrdinaryPreviewsRejectReentrantAndStaleIntent() {
        MockChatServer server;QVERIFY(server.listen());QTemporaryDir scratch;const auto path=scratch.filePath("reentrant-unit.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_COMPARE(reader->pageCount(),1);QTRY_COMPARE(reader->pendingCommands(),0);readerSurfaceForTest(view.window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic-unit"}});auto *panel=view.window->findChild<QObject *>("aiPanel");QVERIFY(panel);reader->loadSummaryCatalog("Page");QTRY_COMPARE(reader->pendingCommands(),0);
        QVariant request;QVERIFY(QMetaObject::invokeMethod(panel,"baseRequest",Q_RETURN_ARG(QVariant,request),Q_ARG(QVariant,"SummarizePage")));bool replaced=false;
        const auto connection=connect(reader,&ReaderController::aiStateChanged,this,[&]{if(!replaced && reader->aiState().value("status").toString()==QStringLiteral("Preparing request locally…")){replaced=true;reader->prepareSummaryUnit("page:1",request.toMap());}});reader->prepareAi(request.toMap());QVERIFY(replaced);QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(reader->aiState().value("plan").toMap().value("action").toString(),QString("SummarizePageLine"));disconnect(connection);
        bool invalidated=false;const auto invalidation=connect(reader,&ReaderController::aiStateChanged,this,[&]{if(!invalidated && reader->aiState().value("status").toString()==QStringLiteral("Preparing request locally…")){invalidated=true;reader->invalidateAiPlan();}});reader->prepareSummaryUnit("page:1",request.toMap());QVERIFY(invalidated);QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(!reader->aiState().contains("plan"));disconnect(invalidation);
        reader->prepareSummaryUnit("page:1",request.toMap());reader->prepareAi(request.toMap());QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(reader->aiState().value("plan").toMap().value("action").toString(),QString("SummarizePage"));QVERIFY(reader->summaryUnitContext().isEmpty());reader->loadSummaryCatalog("Page");QTRY_COMPARE(reader->pendingCommands(),0);reader->prepareSummaryUnit("page:1",request.toMap());reader->openFile(QUrl::fromLocalFile(path));QTRY_COMPARE(reader->pageCount(),1);QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(reader->summaryUnitContext().isEmpty());QVERIFY(!reader->aiState().contains("plan"));QCOMPARE(server.requests.size(),0);
        auto *temporary=new ReaderController;temporary->openFile(QUrl::fromLocalFile(path));QTRY_COMPARE(temporary->pageCount(),1);QTRY_COMPARE(temporary->pendingCommands(),0);QPointer<ReaderController> alive(temporary);connect(temporary,&ReaderController::aiStateChanged,this,[&]{if(alive && temporary->aiState().value("status").toString()==QStringLiteral("Preparing request locally…"))delete temporary;});temporary->prepareAi(request.toMap());QVERIFY(alive.isNull());
        temporary=new ReaderController;temporary->openFile(QUrl::fromLocalFile(path));QTRY_COMPARE(temporary->pageCount(),1);QTRY_COMPARE(temporary->pendingCommands(),0);alive=temporary;connect(temporary,&ReaderController::commandsChanged,this,[&]{if(alive && temporary->pendingCommands()>0)delete temporary;});temporary->prepareAi(request.toMap());QVERIFY(alive.isNull());
    }

void ReaderChecks::layeredSummaryCatalogUsesLocalCoverageAndPreservesThePreparedRequest_data() {
        QTest::addColumn<QString>("theme");QTest::newRow("light")<<QString("light");QTest::newRow("dark")<<QString("dark");
    }

void ReaderChecks::layeredSummaryCatalogUsesLocalCoverageAndPreservesThePreparedRequest() {
        QFETCH(QString,theme);MockChatServer sentinel;QVERIFY(sentinel.listen());QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("local-layered-summary.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/index-past-120.pdf",path));QFile original(path);QVERIFY(original.open(QIODevice::ReadOnly));const auto originalBytes=original.readAll();original.close();
        NativeCorpus::Viewer view;QVERIFY(view.window);QSignalSpy warnings(&view.engine,&QQmlEngine::warnings);auto *window=view.window;readerSurfaceForTest(window)->setProperty("appearance",theme);auto *palette=readerSurfaceForTest(window)->property("colors").value<QObject *>();QVERIFY(palette);QCOMPARE(palette->property("dark").toBool(),theme==QStringLiteral("dark"));view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),130,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(reader->summaryCatalog().isEmpty());
        readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",sentinel.baseUrl()},{"model","synthetic-local-catalog"}});QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showAiPanel",Q_ARG(QVariant,true)));auto *panel=window->findChild<QObject *>("aiPanel");QVERIFY(panel);reader->setAiInput("action",0);QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(reader->aiState().contains("plan"));const auto beforeAi=reader->aiState();QVERIFY(settleReaderViewport(window));QVERIFY(settleRasterWork(reader));const auto rasterCount=RasterJobs::statistics().value("completed");const auto anchor=readerSurfaceForTest(window)->property("currentPage");
        auto *entry=qobject_cast<QQuickItem *>(window->findChild<QObject *>("openSummaryCatalog"));QVERIFY(entry);window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);entry->forceActiveFocus();QTest::keyClick(window,Qt::Key_Space);auto *dialog=window->findChild<QObject *>("summaryCatalogDialog");QVERIFY(dialog);QTRY_VERIFY(dialog->property("visible").toBool());QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QCOMPARE(reader->summaryCatalog().value("total").toInt(),1);QCOMPARE(reader->summaryCatalog().value("layer").toString(),QString("Abstract"));QVERIFY(reader->summaryCatalog().value("coverage").toMap().isEmpty());
        auto *content=dialog->property("contentItem").value<QQuickItem *>();QVERIFY(content);QQuickItem *check=nullptr;QTRY_VERIFY((check=visualItem(content,"inspectSummaryCatalogRow")));check->forceActiveFocus();QTest::keyClick(window,Qt::Key_Space);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);auto coverage=reader->summaryCatalog().value("coverage").toMap().value("abstract").toMap().value("fingerprint").toMap();QCOMPARE(coverage.value("pages").toList().size(),24);QCOMPARE(coverage.value("pages").toList().at(12).toInt(),119);QVERIFY(coverage.value("truncated").toBool());QCOMPARE(reader->aiState(),beforeAi);QCOMPARE(sentinel.requests.size(),0);
        auto *layer=qobject_cast<QQuickItem *>(window->findChild<QObject *>("summaryCatalogLayer"));QVERIFY(layer);layer->forceActiveFocus();QTest::keyClick(window,Qt::Key_End);QTRY_COMPARE(reader->summaryCatalog().value("layer").toString(),QString("Page"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QCOMPARE(reader->summaryCatalog().value("rows").toList().size(),24);QVERIFY(reader->summaryCatalog().value("coverage").toMap().isEmpty());
        auto *next=qobject_cast<QQuickItem *>(window->findChild<QObject *>("summaryCatalogNext"));QVERIFY(next);next->forceActiveFocus();QTest::keyClick(window,Qt::Key_Space);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QCOMPARE(reader->summaryCatalog().value("offset").toInt(),24);QCOMPARE(reader->summaryCatalog().value("rows").toList().first().toMap().value("id").toString(),QString("page:25"));
        QCOMPARE(RasterJobs::statistics().value("completed"),rasterCount);
        window->resize(700,600);QTest::qWait(100);QVERIFY(dialog->property("width").toDouble()<=window->width()-20);QVERIFY(dialog->property("height").toDouble()<=window->height()-24);auto *title=visualItem(content,"summaryCatalogRowTitle");QVERIFY(title);QCOMPARE(title->property("textFormat").toInt(),int(Qt::PlainText));
        const auto output=qEnvironmentVariable("LYRA_READER_SUMMARY_CATALOG_EVIDENCE");if(!output.isEmpty())QVERIFY(window->grabWindow().save(output+"-"+theme+".png"));
        QCOMPARE(readerSurfaceForTest(window)->property("currentPage"),anchor);
        QQuickItem *source=nullptr;QTRY_VERIFY((source=visualItem(content,"openSummaryCatalogSource")));QCOMPARE(source->property("sourcePage").toInt(),24);source->forceActiveFocus();QTest::keyClick(window,Qt::Key_Space);QTRY_VERIFY(!dialog->property("visible").toBool());QTRY_COMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),24);QCOMPARE(reader->aiState(),beforeAi);QCOMPARE(sentinel.requests.size(),0);QVERIFY(!reader->hasUnsavedChanges());QVERIFY(original.open(QIODevice::ReadOnly));QCOMPARE(original.readAll(),originalBytes);original.close();
        entry->forceActiveFocus();QTest::keyClick(window,Qt::Key_Space);QTRY_VERIFY(dialog->property("visible").toBool());QTest::keyClick(window,Qt::Key_Escape);QTRY_VERIFY(!dialog->property("visible").toBool());QVERIFY(!reader->summaryCatalog().value("expanded").toBool());
        entry->forceActiveFocus();QTest::keyClick(window,Qt::Key_Space);QTRY_VERIFY(dialog->property("visible").toBool());view.workspace.newTab();auto *blank=view.workspace.activeReader();QVERIFY(blank!=reader);QTRY_VERIFY(!dialog->property("visible").toBool());QVERIFY(!reader->summaryCatalog().value("expanded").toBool());QVERIFY(blank->summaryCatalog().isEmpty());QCOMPARE(sentinel.requests.size(),0);QCOMPARE(warnings.size(),0);
    }

void ReaderChecks::summaryCatalogKeepsPerTabDataAndRejectsLateInspectionsAfterReopenOrRevision() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto first=scratch.filePath("catalog-first.pdf"),second=scratch.filePath("catalog-second.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/index-past-120.pdf",first));QVERIFY(QFile::copy(root+"/tests/fixtures/thin-lines.pdf",second));WorkspaceController workspace;workspace.openFile(QUrl::fromLocalFile(first));auto *reader=workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),130,10000);QTRY_COMPARE(reader->pendingCommands(),0);
        reader->loadSummaryCatalog("Abstract");reader->loadSummaryCatalog("Page",0);reader->loadSummaryCatalog("Page",24);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QCOMPARE(reader->summaryCatalog().value("layer").toString(),QString("Page"));QCOMPARE(reader->summaryCatalog().value("offset").toInt(),24);reader->inspectSummaryUnit("page:25");reader->loadSummaryCatalog("Abstract");QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(reader->summaryCatalog().value("layer").toString(),QString("Abstract"));QVERIFY(reader->summaryCatalog().value("coverage").toMap().isEmpty());
        reader->inspectSummaryUnit("abstract");QTRY_COMPARE(reader->pendingCommands(),0);const auto saved=reader->summaryCatalog();workspace.newTab();auto *other=workspace.activeReader();QVERIFY(other!=reader);QVERIFY(other->summaryCatalog().isEmpty());other->openFile(QUrl::fromLocalFile(second));QTRY_COMPARE(other->pageCount(),1);QTRY_COMPARE(other->pendingCommands(),0);other->loadSummaryCatalog("Page");QTRY_COMPARE(other->pendingCommands(),0);other->inspectSummaryUnit("page:1");QTRY_COMPARE(other->pendingCommands(),0);QCOMPARE(other->summaryCatalog().value("coverage").toMap().value("page:1").toMap().value("fingerprint").toMap().value("characters").toInt(),0);QCOMPARE(reader->summaryCatalog(),saved);workspace.selectTab(0);QCOMPARE(workspace.activeReader(),reader);QCOMPARE(reader->summaryCatalog(),saved);
        const auto generation=reader->documentGeneration();reader->submit("page_stage",{{"operation",QVariantMap{{"Rotate",QVariantMap{{"pages",QVariantList{0}},{"quarter_turns",1}}}}}});QTRY_VERIFY_WITH_TIMEOUT(reader->documentGeneration()!=generation && !reader->pendingCommands(),15000);QVERIFY(reader->summaryCatalog().isEmpty());reader->submit("document_discard");QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);QVERIFY(!reader->hasUnsavedChanges());reader->loadSummaryCatalog("Page",0);reader->inspectSummaryUnit("page:1");reader->openFile(QUrl::fromLocalFile(second));QTRY_COMPARE(reader->pageCount(),1);QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(reader->summaryCatalog().isEmpty());
    }

void ReaderChecks::summaryCatalogRevalidatesReentrantDocumentChangesAndDestructionBeforeQuerying() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto first=scratch.filePath("reentrant-catalog.pdf"),second=scratch.filePath("new-catalog.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",first));QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",second));ReaderController reader;reader.openFile(QUrl::fromLocalFile(first));QTRY_COMPARE(reader.pageCount(),3);QTRY_COMPARE(reader.pendingCommands(),0);QSignalSpy commands(&reader,&ReaderController::commandFinished);bool reopened=false;
        const auto connection=connect(&reader,&ReaderController::summaryCatalogChanged,this,[&]{if(!reopened && reader.summaryCatalog().value("loading").toBool()){reopened=true;reader.openFile(QUrl::fromLocalFile(second));}});reader.loadSummaryCatalog("Abstract");QVERIFY(reopened);QTRY_COMPARE(reader.pageCount(),1);QTRY_COMPARE(reader.pendingCommands(),0);QVERIFY(reader.summaryCatalog().isEmpty());for(const auto &call:commands)QVERIFY(call.at(1).toString()!="ai_summary_catalog");disconnect(connection);
        reader.loadSummaryCatalog("Page");QTRY_COMPARE(reader.pendingCommands(),0);bool replaced=false;commands.clear();const auto inspectConnection=connect(&reader,&ReaderController::summaryCatalogChanged,this,[&]{if(!replaced && !reader.summaryCatalog().value("inspecting").toString().isEmpty()){replaced=true;reader.loadSummaryCatalog("Abstract");}});reader.inspectSummaryUnit("page:1");QVERIFY(replaced);QTRY_COMPARE(reader.pendingCommands(),0);QCOMPARE(reader.summaryCatalog().value("layer").toString(),QString("Abstract"));QVERIFY(reader.summaryCatalog().value("coverage").toMap().isEmpty());for(const auto &call:commands)QVERIFY(call.at(1).toString()!="ai_summary_inspect");disconnect(inspectConnection);
        QPointer<ReaderController> doomed(new ReaderController);doomed->openFile(QUrl::fromLocalFile(first));QTRY_COMPARE(doomed->pageCount(),3);QTRY_COMPARE(doomed->pendingCommands(),0);connect(doomed,&ReaderController::summaryCatalogChanged,this,[&]{if(doomed && doomed->summaryCatalog().value("loading").toBool())delete doomed.data();});doomed->loadSummaryCatalog("Abstract");QVERIFY(doomed.isNull());
    }

void ReaderChecks::aiWorkspacesKeepIndependentDraftsResultsAndExactPreviews() {
        MockChatServer server;QVERIFY(server.listen());
        for(const auto &answer:{"Synthetic summary", "Synthetic translation [p.2]", "Synthetic selected text [p.1] [p.2]", "Synthetic chat [p.1]"})server.responses.append({{MockChatServer::delta({{"content",answer}}),QByteArray("data: [DONE]\n\n")},30,200});
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/workspaces.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),3,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        const auto seededInput=reader->aiState().value("input").toMap();readerSurfaceForTest(view.window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","fixture"}});QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"showAiPanel",Q_ARG(QVariant,true)));auto *panel=view.window->findChild<QObject *>("aiPanel");QVERIFY(panel);
        QCOMPARE(panel->property("action").toInt(),1); // Document summary is the normal summary target.
        reader->setAiInput("action",0);QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_VERIFY(reader->aiState().contains("plan"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        auto plan=reader->aiState().value("plan").toMap();QCOMPARE(plan.value("action").toString(),QString("SummarizePage"));QVERIFY(reader->startAi("local",plan));
        reader->setAiInput("view","translation");reader->setAiInput("language","Spanish");QVERIFY(QMetaObject::invokeMethod(panel,"prepare")); // No second job while another view streams.
        QTRY_VERIFY(!reader->aiState().value("running").toBool());QCOMPARE(server.requests.size(),1);QCOMPARE(panel->property("result").toMap().value("output").toString(),QString());
        reader->setAiInput("view","summary");QVERIFY(panel->property("result").toMap().value("output").toString().contains("Synthetic summary"));auto saved=reader->aiState().value("results").toMap().value("summary").toMap();QVERIFY(!saved.isEmpty());
        reader->setAiInput("action",2);reader->setAiInput("question","Selection-only draft");reader->setAiInput("view","chat");reader->setAiInput("question","Which page contains body text and caching?");reader->setAiInput("view","summary");QCOMPARE(reader->aiState().value("input").toMap().value("question").toString(),QString("Selection-only draft"));
        reader->setAiInput("view","translation");reader->setAiInput("translationScope","selection");QCOMPARE(reader->aiState().value("input").toMap().value("language").toString(),QString("Spanish"));readerSurfaceForTest(view.window)->setProperty("selection",QVariantMap{{"page",0},{"start",0},{"end",3}});
        QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_VERIFY(reader->aiState().contains("plan"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);plan=reader->aiState().value("plan").toMap();QCOMPARE(plan.value("action").toString(),QString("TranslateSelection"));const auto body=plan.value("parts").toList().first().toMap().value("wire_body").toString().toUtf8();QVERIFY(body.contains("Spanish"));
        reader->setAiInput("view","chat");QVERIFY(panel->property("plan").toMap().isEmpty());QCOMPARE(reader->aiState().value("input").toMap().value("question").toString(),QString("Which page contains body text and caching?"));reader->setAiInput("view","translation");QCOMPARE(panel->property("plan").toMap(),plan);QCOMPARE(server.requests.size(),1);
        QVERIFY(reader->startAi("local",plan));QTRY_VERIFY(!reader->aiState().value("running").toBool());QCOMPARE(server.requests.size(),2);QCOMPARE(server.requests[1].mid(server.requests[1].indexOf("\r\n\r\n")+4),body);QVERIFY(panel->property("result").toMap().value("output").toString().contains("Synthetic translation"));QQuickItem *translationAnswer=nullptr;QTRY_VERIFY((translationAnswer=visualItem(view.window->contentItem(),"aiTranslationAnswer0")));QTRY_VERIFY(translationAnswer->property("text").toString().contains("Synthetic translation"));QVERIFY(!translationAnswer->property("text").toString().contains("href="));
        reader->setAiInput("view","summary");QCOMPARE(reader->aiState().value("results").toMap().value("summary").toMap(),saved);QVERIFY(panel->property("result").toMap().value("output").toString().contains("Synthetic summary"));
        // Selected-text summary is a real shared action, not a shell-side prompt.
        reader->setAiInput("action",5);QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_VERIFY(reader->aiState().contains("plan"));QCOMPARE(reader->aiState().value("plan").toMap().value("action").toString(),QString("SummarizeSelection"));QCOMPARE(server.requests.size(),2);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);plan=reader->aiState().value("plan").toMap();QCOMPARE(plan.value("source_pages").toList(),QVariantList{1});QVERIFY(reader->startAi("local",plan));QTRY_VERIFY(!reader->aiState().value("running").toBool());QCOMPARE(server.requests.size(),3);QQuickItem *selectedAnswer=nullptr;QTRY_VERIFY((selectedAnswer=visualItem(view.window->contentItem(),"aiAnswerText")));QTRY_VERIFY(selectedAnswer->property("text").toString().contains("Synthetic selected text"));QVERIFY(!selectedAnswer->property("text").toString().contains("href=\"p.2"));const auto oldPage=readerSurfaceForTest(view.window)->property("currentPage").toInt();QVERIFY(QMetaObject::invokeMethod(panel,"followLink",Q_ARG(QVariant,"p.2")));QCOMPARE(readerSurfaceForTest(view.window)->property("currentPage").toInt(),oldPage);QVERIFY(readerSurfaceForTest(view.window)->property("operationStatus").toString().contains("cannot be verified"));saved=reader->aiState().value("results").toMap().value("summary").toMap();
        reader->setAiInput("view","chat");QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_VERIFY(reader->aiState().value("plan").toMap().value("action").toString()=="DocumentChat");QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);plan=reader->aiState().value("plan").toMap();QVERIFY(reader->startAi("local",plan));QTRY_VERIFY(!reader->aiState().value("running").toBool());QCOMPARE(server.requests.size(),4);
        QQuickItem *sources=nullptr;QTRY_VERIFY((sources=visualItem(view.window->contentItem(),"aiHistoryAnswer0Sources")));QVERIFY(!sources->property("checked").toBool());QVERIFY(sources->property("visible").toBool());
        view.window->resize(700,600);QTest::qWait(100);auto *composer=visualItem(view.window->contentItem(),"aiQuestion"),*preview=visualItem(view.window->contentItem(),"prepareAiRequest");auto *panelItem=qobject_cast<QQuickItem *>(panel);QVERIFY(composer && preview && panelItem);QVERIFY(composer->isVisible());QVERIFY(preview->mapRectToItem(panelItem,preview->boundingRect()).bottom()<=panelItem->height());QVERIFY(composer->mapRectToItem(panelItem,composer->boundingRect()).bottom()<=panelItem->height());
        auto *conversation=visualItem(view.window->contentItem(),"aiConversationHistory");QVERIFY(conversation);auto *flick=conversation->property("contentItem").value<QObject *>();QVERIFY(flick);QTRY_VERIFY(flick->property("atYEnd").toBool());
        const auto capture=qEnvironmentVariable("LYRA_READER_AI_VIEWS_SNAPSHOT");if(!capture.isEmpty())QVERIFY(view.window->grabWindow().save(capture));
        reader->clearAiChat();QTRY_VERIFY(reader->aiState().value("chatTurns").toList().isEmpty());QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(panel->property("result").toMap().value("output").toString().isEmpty());QCOMPARE(reader->aiState().value("results").toMap().value("summary").toMap(),saved);QVERIFY(reader->aiState().value("results").toMap().contains("translation"));QCOMPARE(server.requests.size(),4);
        view.workspace.newTab();QCOMPARE(view.workspace.activeReader()->aiState(),QVariantMap({{"input",seededInput}}));QVERIFY(!view.workspace.activeReader()->hasAiUserState());view.workspace.selectTab(0);QCOMPARE(reader->aiState().value("input").toMap().value("chatQuestion").toString(),QString());
    }

void ReaderChecks::documentChatStopsFollowingWhenTheReaderScrollsUp() {
        MockChatServer server;QVERIFY(server.listen());MockChatServer::Response stream;stream.holdLast=true;stream.delay=1800;QString longAnswer;for(int i=0;i<100;++i)longAnswer+=QString("Synthetic paragraph %1 with enough text to scroll.\n\n").arg(i);stream.chunks={MockChatServer::delta({{"content",longAnswer}}),MockChatServer::delta({{"content","Later streaming chunk"}}),QByteArray("data: [DONE]\n\n")};server.responses.append(stream);
        NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/multipage.pdf"));auto *reader=view.workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),3,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);readerSurfaceForTest(view.window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","fixture"}});QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"openAiWorkspace",Q_ARG(QVariant,"chat")));
        auto *conversation=visualItem(view.window->contentItem(),"aiConversationHistory");QVERIFY(conversation);
        auto *bar=visualItem(conversation,"aiReadingScrollBar");QVERIFY(bar);
        QTRY_VERIFY(conversation->width()>100);QTRY_VERIFY(!bar->isVisible());
        const auto gutter=conversation->property("gutterWidth").toDouble();QVERIFY(gutter>0);
        const auto available=conversation->property("availableWidth").toDouble();
        QCOMPARE(available,conversation->width()-gutter);
        reader->setAiInput("question","Which page contains body text and caching?");auto *panel=view.window->findChild<QObject *>("aiPanel");QVERIFY(panel);QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_VERIFY(reader->aiState().contains("plan"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(reader->startAi("local",reader->aiState().value("plan").toMap()));QTRY_VERIFY(reader->aiState().value("output").toString().contains("paragraph 99"));
        auto *flick=conversation->property("contentItem").value<QQuickItem *>();QVERIFY(flick);QTRY_VERIFY(flick->property("contentHeight").toDouble()>flick->height()+100);QTRY_VERIFY(flick->property("atYEnd").toBool());QVERIFY(conversation->property("followTail").toBool());
        QTRY_VERIFY(bar->isVisible());QCOMPARE(conversation->property("availableWidth").toDouble(),available);
        QVERIFY(bar->x()>=available);
        const auto bottom=flick->property("contentY").toDouble();const auto point=conversation->mapToScene(QPointF(conversation->width()/2,conversation->height()/2));QWheelEvent wheel(point,view.window->mapToGlobal(point.toPoint()),QPoint(),QPoint(0,240),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);QGuiApplication::sendEvent(view.window,&wheel);QTRY_VERIFY(!conversation->property("followTail").toBool());QTRY_VERIFY(qAbs(bottom-flick->property("contentY").toDouble()-QGuiApplication::styleHints()->wheelScrollLines()*50)<1.01);QTRY_VERIFY(!flick->property("moving").toBool());const auto y=flick->property("contentY").toDouble();QTRY_VERIFY(reader->aiState().value("output").toString().contains("Later streaming chunk"));QCOMPARE(flick->property("contentY").toDouble(),y);
        flick->setProperty("contentY",flick->property("contentHeight").toDouble()-flick->height());QTRY_VERIFY(conversation->property("followTail").toBool());reader->cancelAi();QTRY_VERIFY(!reader->aiState().value("running").toBool());QCOMPARE(server.requests.size(),1);
    }

void ReaderChecks::aiDrawerLeavesOverviewWithoutForcingAToolRowOrLosingTheViewport() {
        NativeCorpus::Viewer view;QVERIFY(view.window);QTemporaryDir scratch;const auto path=scratch.path()+"/drawer.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",path));view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),3,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        readerSurfaceForTest(view.window)->setProperty("fitting",false);readerSurfaceForTest(view.window)->setProperty("zoom",1.2);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"navigate",Q_ARG(QVariant,1),Q_ARG(QVariant,140)));QTest::qWait(100);auto *list=visualItem(view.window->contentItem(),"pageList");QVERIFY(list);const auto y=list->property("contentY").toDouble();
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"showAiPanel",Q_ARG(QVariant,true)));QCOMPARE(readerSurfaceForTest(view.window)->property("secondaryRow").toString(),QString());QTRY_VERIFY(qAbs(list->property("contentY").toDouble()-y)<2);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"showAiPanel",Q_ARG(QVariant,false)));QTRY_VERIFY(qAbs(list->property("contentY").toDouble()-y)<2);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"showOverview",Q_ARG(QVariant,false)));QTRY_VERIFY(readerSurfaceForTest(view.window)->property("overviewVisible").toBool());QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"showAiPanel",Q_ARG(QVariant,true)));QVERIFY(!readerSurfaceForTest(view.window)->property("overviewVisible").toBool());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"setSecondaryRow",Q_ARG(QVariant,"fill"),Q_ARG(QVariant,false)));QVERIFY(!readerSurfaceForTest(view.window)->property("aiPanelVisible").toBool());QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"openAiWorkspace",Q_ARG(QVariant,"translation")));QCOMPARE(readerSurfaceForTest(view.window)->property("secondaryRow").toString(),QString());QVERIFY(!readerSurfaceForTest(view.window)->property("fillInspectorVisible").toBool());QVERIFY(readerSurfaceForTest(view.window)->property("aiPanelVisible").toBool());QCOMPARE(reader->aiState().value("input").toMap().value("view").toString(),QString("translation"));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"setSecondaryRow",Q_ARG(QVariant,"annotate"),Q_ARG(QVariant,false)));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"showAiPanel",Q_ARG(QVariant,true)));QCOMPARE(readerSurfaceForTest(view.window)->property("secondaryRow").toString(),QString("annotate"));
    }

void ReaderChecks::aiDrawerDefersToTheContentDraftAndDoesNotDismissAFailedEdit() {
        QTemporaryDir scratch;const auto path=scratch.path()+"/drawer-edit.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"setSecondaryRow",Q_ARG(QVariant,"edit"),Q_ARG(QVariant,false)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);auto *editor=view.window->findChild<QObject *>("contentEditing");QVERIFY(editor);QVariantMap item;for(const auto &value:reader->data().value("content_objects").toMap().value("items").toList())if(value.toMap().value("can_edit_text").toBool()){item=value.toMap();break;}QVERIFY(!item.isEmpty());QVERIFY(QMetaObject::invokeMethod(editor,"editText",Q_ARG(QVariant,item),Q_ARG(QVariant,0)));QVERIFY(QMetaObject::invokeMethod(editor,"changeText",Q_ARG(QVariant,"AI draft")));
        auto failed=reader->editDrafts().value("content").toMap();failed.insert("error","Synthetic preserved edit error");reader->setEditDraft("content",failed);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"openAiWorkspace",Q_ARG(QVariant,"chat")));QVERIFY(!readerSurfaceForTest(view.window)->property("aiPanelVisible").toBool());QCOMPARE(readerSurfaceForTest(view.window)->property("secondaryRow").toString(),QString("edit"));QCOMPARE(reader->editDrafts().value("content").toMap(),failed);
        failed.remove("error");reader->setEditDraft("content",failed);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"openRegionNotes"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);QTRY_VERIFY(readerSurfaceForTest(view.window)->property("aiPanelVisible").toBool());QCOMPARE(readerSurfaceForTest(view.window)->property("aiPanelMode").toString(),QString("regions"));QCOMPARE(readerSurfaceForTest(view.window)->property("secondaryRow").toString(),QString());QVERIFY(!reader->hasEditDrafts());QVERIFY(reader->hasUnsavedChanges());reader->requestText(0);QTRY_VERIFY2(reader->textPages().value("0").toMap().value("text").toString().contains("AI draft"),qPrintable(reader->textPages().value("0").toMap().value("text").toString()));
    }

void ReaderChecks::longAiQuestionsKeepTheirCaretAndTextInsideTheComposer() {
        NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));auto *reader=view.workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"openAiWorkspace",Q_ARG(QVariant,"chat")));view.window->resize(700,600);QTest::qWait(80);
        auto *composer=visualItem(view.window->contentItem(),"aiQuestion");QVERIFY(composer);auto *viewport=visualItem(view.window->contentItem(),"aiComposerScroll");QVERIFY(viewport && viewport->clip());QVERIFY(composer->height()>=viewport->property("availableHeight").toDouble());composer->forceActiveFocus();QString draft;for(int i=0;i<30;++i)draft+=QString("Synthetic question line %1 with wrapped text.\n").arg(i);composer->setProperty("text",draft);QTest::keyClick(view.window,Qt::Key_End,Qt::ControlModifier);QTest::qWait(80);QCOMPARE(reader->aiState().value("input").toMap().value("chatQuestion").toString(),draft);
        auto *flick=viewport->property("contentItem").value<QQuickItem *>();QVERIFY(flick);QVERIFY(flick->property("contentHeight").toDouble()>viewport->height());const auto cursor=composer->mapRectToItem(viewport,composer->property("cursorRectangle").toRectF());const auto image=qEnvironmentVariable("LYRA_READER_AI_COMPOSER_SNAPSHOT");if(!image.isEmpty())QVERIFY(view.window->grabWindow().save(image));QVERIFY2(cursor.top()>=0 && cursor.bottom()<=viewport->height(),qPrintable(QString("Caret %1..%2; viewport height %3").arg(cursor.top()).arg(cursor.bottom()).arg(viewport->height())));
        QTest::keyClick(view.window,Qt::Key_Home,Qt::ControlModifier);QTRY_VERIFY(composer->mapRectToItem(viewport,composer->property("cursorRectangle").toRectF()).top()>=0);QVERIFY(composer->mapRectToItem(viewport,composer->property("cursorRectangle").toRectF()).bottom()<=viewport->height());QCOMPARE(reader->aiState().value("input").toMap().value("chatQuestion").toString(),draft);
    }

void ReaderChecks::aiComposerExternalTextStaysUnchangedUntilARealEdit_data() {
        QTest::addColumn<QString>("value");
        QTest::newRow("crlf")<<QStringLiteral("first\r\nsecond");
        QTest::newRow("cr")<<QStringLiteral("first\rsecond");
        QTest::newRow("paragraph")<<QStringLiteral("first\u2029second");
        QTest::newRow("unicode-spaces")<<QString::fromUtf8("  合成问题 e\u0301\t  ");
        QTest::newRow("nul")<<(QStringLiteral("before")+QChar(0)+QStringLiteral("after"));
    }

void ReaderChecks::aiComposerExternalTextStaysUnchangedUntilARealEdit() {
        QFETCH(QString,value);QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("external-question.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());
        QSignalSpy warnings(&view.engine,&QQmlEngine::warnings);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"openAiWorkspace",Q_ARG(QVariant,"chat")));auto *composer=visualItem(view.window->contentItem(),"aiQuestion");QVERIFY(composer);composer->forceActiveFocus();QTRY_VERIFY(composer->hasActiveFocus());
        {
            // Draft saves also notify aiStateChanged. Only count the synchronous edit,
            // then verify the input at every notification through the asynchronous save.
            QSignalSpy changed(reader, &ReaderController::aiStateChanged);
            bool rewritten = false;
            QObject watch;
            connect(reader, &ReaderController::aiStateChanged, &watch, [&] {
                const auto input = reader->aiState().value("input").toMap();
                if (input.value("question").toString() != value || input.value("chatQuestion").toString() != value)
                    rewritten = true;
            });
            reader->setAiInput("question", value);
            QCOMPARE(changed.size(), 1);
            QVERIFY(reader->chatDraftPending());
            reader->flushAiChatDraft();
            QTRY_VERIFY_WITH_TIMEOUT(!reader->pendingCommands() && !reader->chatDraftPending(), 10000);
            QVERIFY(!rewritten);
            const auto input = reader->aiState().value("input").toMap();
            QCOMPARE(input.value("question").toString(), value);
            QCOMPARE(input.value("chatQuestion").toString(), value);
        }
        const auto beforeTyping=composer->property("text").toString();composer->setProperty("cursorPosition",composer->property("length"));QTest::keyClick(view.window,Qt::Key_X);QTest::qWait(10);
        const auto edited=composer->property("text").toString();QVERIFY(edited.endsWith('x'));QCOMPARE(reader->aiState().value("input").toMap().value("question").toString(),edited);
        QTest::keyClick(view.window,Qt::Key_Z,Qt::ControlModifier);QCOMPARE(composer->property("text").toString(),beforeTyping);QCOMPARE(reader->aiState().value("input").toMap().value("question").toString(),beforeTyping);
        const auto loops=qmlBindingLoops(warnings);QVERIFY2(loops.isEmpty(),qPrintable(loops.join("\n")));QVERIFY(!reader->hasUnsavedChanges());
    }

void ReaderChecks::closingAiWithAComposerFocusedReturnsKeyboardUndoToTheDocument() {
        QTemporaryDir scratch;const auto path=scratch.path()+"/ai-focus.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));NativeCorpus::Viewer view;QVERIFY(view.window);QSignalSpy qmlWarnings(&view.engine,&QQmlEngine::warnings);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        // Item focus alone does not route shortcuts to a window on X11.
        view.window->requestActivate();
        QTRY_COMPARE(QGuiApplication::focusWindow(), view.window);
        const auto seededInput=reader->aiState().value("input").toMap();reader->submit("mark_create",{{"entry",QVariantMap{{"kind","square"},{"page",0},{"version",1},{"rect",QVariantMap{{"x",60},{"y",120},{"width",60},{"height",40}}},{"color","#90B79AFF"},{"note","Synthetic document undo"},{"strokeWidth",2}}}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));QCOMPARE(reader->data().value("marks").toMap().value("annotations").toList().size(),1);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"openAiWorkspace",Q_ARG(QVariant,"chat")));auto *composer=visualItem(view.window->contentItem(),"aiQuestion");QVERIFY(composer);composer->forceActiveFocus();QTRY_VERIFY(composer->hasActiveFocus());for(const auto ch:QByteArray("Draft retained"))QTest::keyClick(view.window,ch);QCOMPARE(reader->aiState().value("input").toMap().value("chatQuestion").toString(),QString("Draft retained"));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"showAiPanel",Q_ARG(QVariant,false)));QVERIFY(!composer->hasActiveFocus());auto *canvas=visualItem(view.window->contentItem(),"pageList");QVERIFY(canvas && canvas->hasActiveFocus());
        QCOMPARE(QGuiApplication::focusWindow(), view.window);
        QTRY_VERIFY(readerSurfaceForTest(view.window)->property("documentKeysEnabled").toBool());
        QTest::keyClick(view.window,Qt::Key_Z,Qt::ControlModifier);QTRY_COMPARE_WITH_TIMEOUT(reader->data().value("marks").toMap().value("annotations").toList().size(),0,10000);QCOMPARE(reader->aiState().value("input").toMap().value("chatQuestion").toString(),QString("Draft retained"));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"showAiPanel",Q_ARG(QVariant,true)));composer->forceActiveFocus();readerSurfaceForTest(view.window)->setProperty("aiPanelVisible",false);QVERIFY(!composer->hasActiveFocus());QVERIFY(canvas->hasActiveFocus());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"showAiPanel",Q_ARG(QVariant,true)));readerSurfaceForTest(view.window)->setProperty("textViewVisible",true);auto *text=visualItem(view.window->contentItem(),"accessiblePageText");QVERIFY(text);QTRY_VERIFY(text->isVisible());QTest::qWait(30);composer->forceActiveFocus();readerSurfaceForTest(view.window)->setProperty("aiPanelVisible",false);QTRY_VERIFY(text->hasActiveFocus());QVERIFY(!canvas->hasActiveFocus());
        readerSurfaceForTest(view.window)->setProperty("textViewVisible",false);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"showAiPanel",Q_ARG(QVariant,true)));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"showOverview",Q_ARG(QVariant,false)));auto *grid=visualItem(view.window->contentItem(),"pageOverview");QVERIFY(grid && grid->isVisible());composer->forceActiveFocus();readerSurfaceForTest(view.window)->setProperty("aiPanelVisible",false);QTRY_VERIFY(grid->hasActiveFocus());QVERIFY(!canvas->hasActiveFocus());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"showAiPanel",Q_ARG(QVariant,true)));composer->forceActiveFocus();view.workspace.newTab();QTRY_VERIFY(!composer->hasActiveFocus());QVERIFY(view.workspace.activeReader()->aiState().value("input").toMap().value("chatQuestion").toString().isEmpty());QCOMPARE(reader->aiState().value("input").toMap().value("chatQuestion").toString(),QString("Draft retained"));
        const auto loops=qmlBindingLoops(qmlWarnings);QVERIFY2(loops.isEmpty(),qPrintable(loops.join("\n")));
        QCOMPARE(view.workspace.activeReader()->aiState().value("input").toMap(),seededInput);QVERIFY(!view.workspace.activeReader()->hasAiUserState());
    }

void ReaderChecks::auditViewerWorksWithoutAPdfAndClearsOnlyTheReviewedLocalSnapshot() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto previous=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",previous);});const auto cache=scratch.path()+"/cache";qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",cache.toUtf8());
        MockChatServer sentinel;QVERIFY(sentinel.listen());NativeCorpus::Viewer view;QVERIFY(view.window);auto *main=view.window;readerSurfaceForTest(main)->setProperty("aiSettings",QVariantMap{{"baseUrl",sentinel.baseUrl()},{"model","audit-no-send-synthetic-model"}});
        auto *settings=main->findChild<QQuickWindow *>("settingsWindow");QVERIFY(settings);QVERIFY(QMetaObject::invokeMethod(settings,"open"));QTRY_VERIFY(settings->isVisible());
        // Window-scoped Escape shortcuts need the native activation acknowledgement.
        settings->requestActivate();QVERIFY(QTest::qWaitForWindowActive(settings,5000));QTRY_VERIFY(QGuiApplication::focusWindow()==settings);
        auto *button=settings->findChild<QObject *>("openAuditTrail");QVERIFY(button);QVERIFY(QMetaObject::invokeMethod(button,"clicked"));auto *dialog=settings->findChild<QObject *>("auditDialog");auto *controller=settings->findChild<AuditController *>("auditController");QVERIFY(dialog && controller);QTRY_VERIFY(dialog->property("visible").toBool());QTRY_VERIFY_WITH_TIMEOUT(!controller->busy(),10000);
        QCOMPARE(view.workspace.activeReader()->pageCount(),0);QCOMPARE(controller->state().value("records").toList().size(),0);QVERIFY2(controller->error().isEmpty(),qPrintable(controller->error()));QVERIFY(!QDir(cache+"/Audit").exists());QCOMPARE(sentinel.requests.size(),0);
        QVERIFY(QDir().mkpath(cache+"/Audit"));const auto path=cache+"/Audit/ai-requests.jsonl";
        QJsonObject first{{"version",1},{"id","00000001-1111-4222-8333-000000000001"},{"at_unix_ms",qint64(1793800000000)},{"action","region_question"},{"local",true},{"outcome","sent"},{"code",QJsonValue::Null},{"http_status",QJsonValue::Null},{"duration_ms",31}};
        auto second=first;second["id"]="00000002-1111-4222-8333-000000000002";second["action"]="document_chat";second["outcome"]="failed";second["code"]="http_error";second["http_status"]=400;second["local"]=false;
        const auto rows=(QJsonDocument(first).toJson(QJsonDocument::Compact)+"\n"+QJsonDocument(second).toJson(QJsonDocument::Compact)+"\n").replace("\"duration_ms\":31","\"duration_ms\":18446744073709551615");
        QSaveFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));QCOMPARE(file.write(rows),rows.size());QVERIFY(file.commit());controller->reload();QTRY_VERIFY_WITH_TIMEOUT(!controller->busy(),10000);QVERIFY(controller->error().isEmpty());QCOMPARE(controller->state().value("records").toList().size(),2);QCOMPARE(controller->state().value("records").toList()[0].toMap().value("http_status").toInt(),400);QVERIFY(controller->metadata().contains("18446744073709551615"));
        auto *clear=settings->findChild<QObject *>("clearAuditTrail");auto *confirm=settings->findChild<QObject *>("clearAuditConfirmation");QVERIFY(clear && confirm);QVERIFY(clear->property("enabled").toBool());QVERIFY(QMetaObject::invokeMethod(clear,"clicked"));QTRY_VERIFY(confirm->property("opened").toBool());
        auto *description=settings->findChild<QQuickItem *>("clearAuditDescription");QVERIFY(description);
        auto *accessibleDescription=QAccessible::queryAccessibleInterface(description);QVERIFY(accessibleDescription);
        QCOMPARE(accessibleDescription->role(),QAccessible::StaticText);
        QCOMPARE(accessibleDescription->text(QAccessible::Name),description->property("text").toString());
        QVERIFY(accessibleDescription->text(QAccessible::Name).contains(QStringLiteral("2 local metadata entries")));
        auto *auditContent=qvariant_cast<QQuickItem *>(dialog->property("contentItem"));auto *confirmContent=qvariant_cast<QQuickItem *>(confirm->property("contentItem"));QVERIFY(auditContent && confirmContent);
        const auto diagnostic=qEnvironmentVariable("LYRA_READER_AUDIT_SNAPSHOT");if(!diagnostic.isEmpty())QVERIFY(settings->grabWindow().save(diagnostic+"-confirm.png"));
        QCOMPARE(auditContent->window(),settings);QCOMPARE(confirmContent->window(),settings);
        qInfo()<<"Audit Escape preflight"<<"active"<<settings->isActive()<<"exposed"<<settings->isExposed()<<"confirmationOpened"<<confirm->property("opened");
        QVERIFY(settings->isActive());
        QTest::keyClick(settings,Qt::Key_Escape);
        QTRY_VERIFY(!confirm->property("visible").toBool());QVERIFY(dialog->property("visible").toBool());QVERIFY(settings->isVisible());
        QFile unchanged(path);QVERIFY(unchanged.open(QIODevice::ReadOnly));QCOMPARE(unchanged.readAll(),rows);unchanged.close();
        if(qEnvironmentVariableIsSet("LYRA_READER_AUDIT_DARK_NARROW")){readerSurfaceForTest(main)->setProperty("appearance","dark");settings->resize(380,600);}
        const auto snapshot=qEnvironmentVariable("LYRA_READER_AUDIT_SNAPSHOT");if(!snapshot.isEmpty()){QTest::qWait(100);QVERIFY(settings->grabWindow().save(snapshot));}
        QVERIFY(QMetaObject::invokeMethod(clear,"clicked"));QTRY_VERIFY(confirm->property("opened").toBool());auto third=first;third["id"]="00000003-1111-4222-8333-000000000003";const auto newer=rows+QJsonDocument(third).toJson(QJsonDocument::Compact)+"\n";
        QSaveFile concurrent(path);QVERIFY(concurrent.open(QIODevice::WriteOnly));QCOMPARE(concurrent.write(newer),newer.size());QVERIFY(concurrent.commit());QVERIFY(QMetaObject::invokeMethod(confirm,"accept"));QTRY_VERIFY_WITH_TIMEOUT(!controller->busy(),10000);QVERIFY(controller->error().contains("changed"));QVERIFY(unchanged.open(QIODevice::ReadOnly));QCOMPARE(unchanged.readAll(),newer);unchanged.close();QCOMPARE(sentinel.requests.size(),0);
        controller->reload();QTRY_VERIFY_WITH_TIMEOUT(!controller->busy(),10000);QVERIFY(controller->error().isEmpty());QCOMPARE(controller->state().value("records").toList().size(),3);QVERIFY(QMetaObject::invokeMethod(clear,"clicked"));QTRY_VERIFY(confirm->property("opened").toBool());QVERIFY(QMetaObject::invokeMethod(confirm,"accept"));QTRY_VERIFY_WITH_TIMEOUT(!controller->busy(),10000);QVERIFY(controller->error().isEmpty());QCOMPARE(controller->state().value("records").toList().size(),0);
        QVERIFY(unchanged.open(QIODevice::ReadOnly));QVERIFY(unchanged.readAll().isEmpty());unchanged.close();
        auto bad=first;bad["question"]="synthetic content that must never enter an audit snapshot";const auto damaged=QJsonDocument(bad).toJson(QJsonDocument::Compact)+"\n";QSaveFile corrupt(path);QVERIFY(corrupt.open(QIODevice::WriteOnly));QCOMPARE(corrupt.write(damaged),damaged.size());QVERIFY(corrupt.commit());controller->reload();QTRY_VERIFY_WITH_TIMEOUT(!controller->busy(),10000);QVERIFY(!controller->error().isEmpty());QVERIFY(!controller->metadata().contains("synthetic content"));QVERIFY(!clear->property("enabled").toBool());auto *empty=settings->findChild<QObject *>("auditEmpty");QVERIFY(empty);QVERIFY(!empty->property("visible").toBool());
        QVERIFY(unchanged.open(QIODevice::ReadOnly));QCOMPARE(unchanged.readAll(),damaged);QCOMPARE(sentinel.requests.size(),0);QVERIFY(QMetaObject::invokeMethod(dialog,"close"));QVERIFY(settings->isVisible());QVERIFY(settings->close());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(main),"showAuditTrail"));QTRY_VERIFY(settings->isVisible());QTRY_VERIFY(dialog->property("visible").toBool());QTRY_VERIFY_WITH_TIMEOUT(!controller->busy(),10000);QCOMPARE(sentinel.requests.size(),0);QVERIFY(QMetaObject::invokeMethod(dialog,"close"));QVERIFY(settings->close());
    }

void ReaderChecks::regionPaperGrowsWithStreamWithoutReplanningEachChunk() {
        QTest::failOnWarning(QRegularExpression(QStringLiteral(".*(TypeError:|Binding loop|ReferenceError:).*")));
        MockChatServer server;QVERIFY(server.listen());
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("synthetic-stream-paper.pdf");
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        QFile pdf(path);QVERIFY(pdf.open(QIODevice::ReadOnly));const auto original=pdf.readAll();pdf.close();
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);window->resize(1280,960);
        view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_COMPARE(reader->pageCount(),1);QTRY_COMPARE(reader->pendingCommands(),0);
        const QVariantMap settings{{"baseUrl",server.baseUrl()},{"model","synthetic-interleaf"}};
        readerSurfaceForTest(window)->setProperty("aiSettings",settings);
        QVERIFY(reader->captureAiRegion(0,{{"x",60},{"y",55},{"width",210},{"height",40}},1));
        QTRY_VERIFY(!reader->aiRegion().value("image_png").toString().isEmpty());
        auto *card=window->findChild<QQuickItem *>("aiRegionCard");QVERIFY(card);
        QVERIFY(QMetaObject::invokeMethod(card,"open"));
        QTRY_VERIFY(!card->property("motionActive").toBool() && card->height()>0 && reader->aiRegionPaper().contains("rows"));
        auto *pane=card->findChild<QQuickItem *>("aiRegionBody"),*canvas=card->parentItem();
        auto *page=qobject_cast<PageItem *>(visualItem(window->contentItem(),"pdfPage0"));
        QVERIFY(pane && canvas && page);
        reader->setAiRegionQuestion("Describe the synthetic observations.");
        QVERIFY(QMetaObject::invokeMethod(card,"prepare"));
        const auto plan=[&]{return reader->aiState().value("plan").toMap();};
        QTRY_VERIFY(!plan().isEmpty());QTRY_COMPARE(reader->pendingCommands(),0);
        QTRY_COMPARE(reader->pendingRasters(),0);
        const auto initial=card->height(),limit=card->property("heightLimit").toDouble();
        QVERIFY2(initial+64<limit,qPrintable(QString("Sheet height %1, limit %2").arg(initial).arg(limit)));
        MockChatServer::Response response;
        for(int i=0;i<17;++i)response.chunks.append(MockChatServer::delta({{"content",
            // Explicit paragraphs exercise the height cap. Markdown soft line
            // breaks join into a single paragraph on both native platforms.
            QString("Synthetic observation %1. [p.1]\n\n").arg(i+1)}}));
        response.chunks.append(QByteArray("data: [DONE]\n\n"));response.delay=160;
        server.responses.append(response);
        const auto wire=plan().value("parts").toList().first().toMap().value("wire_body").toString().toUtf8();
        const auto pages=reader->pages(),rows=reader->layoutRows();
        QVERIFY(reader->startAi("local",plan()));QTRY_COMPARE(server.requests.size(),1);
        const auto sent=server.requests.first();QCOMPARE(sent.mid(sent.indexOf("\r\n\r\n")+4),wire);
        QTRY_VERIFY(card->property("streamKeepsDemand").toBool());
        QTRY_VERIFY(!reader->aiRegionPaper().value("loading").toBool()
            && qAbs(reader->aiRegionPaper().value("card").toMap().value("gap_pt").toDouble()
                *readerSurfaceForTest(window)->property("zoom").toDouble()-limit)<.01);
        const auto basePlan=reader->aiRegionPaper();
        const auto tilePlans=reader->tilePlanBatches();
        QTRY_VERIFY(card->height()>initial+20 && card->height()<limit);
        const auto intermediate=card->height();
        QTRY_VERIFY2_WITH_TIMEOUT(card->height()>intermediate+10,
            qPrintable(QString("Initial %1, intermediate %2, final %3, cap %4")
                .arg(initial).arg(intermediate).arg(card->height()).arg(limit)),5000);
        QVERIFY(reader->aiState().value("running").toBool());
        QCOMPARE(reader->aiRegionPaper(),basePlan);QCOMPARE(reader->tilePlanBatches(),tilePlans);
        QCOMPARE(pane->y(),0);
        const double nativePage=reader->pages().first().toMap().value("height").toDouble()*readerSurfaceForTest(window)->property("zoom").toDouble();
        QTRY_VERIFY(qAbs(page->height()-nativePage-card->height())<.75);
        QTRY_VERIFY(!reader->aiState().value("running").toBool());QTRY_COMPARE(card->height(),limit);
        QTRY_VERIFY(qAbs(page->height()-nativePage-card->height())<.75);
        QCOMPARE(reader->pages(),pages);QCOMPARE(reader->layoutRows(),rows);
        QTest::qWait(160);QCOMPARE(card->height(),limit);QCOMPARE(pane->y(),0);
        QVERIFY(pdf.open(QIODevice::ReadOnly));QCOMPARE(pdf.readAll(),original);
    }

void ReaderChecks::regionQuestionsCaptureOnceAndSendOnlyTheExplicitPreview() {
        MockChatServer server;QVERIFY(server.listen());
        server.responses.append({{QByteArray("{\"error\":{\"message\":\"Unsupported parameter: stream_options\"}}")},0,400});
        server.responses.append({{MockChatServer::delta({{"content",
            "Synthetic area answer. The **loss** combines fit and regularization. [p.1] and [p.99].\n\n"
            "$$L = L_{\\text{fit}} + \\lambda L_{\\text{reg}}$$\n\n"
            "- The fit term compares the estimate with the observations.\n"
            "- The regularization term limits sensitivity to noise."}}),QByteArray("data: [DONE]\n\n")},20,200});
        server.responses.append({{MockChatServer::delta({{"content","partial area answer"}}),QByteArray("data: [DONE]\n\n")},20,200,true});
        const auto auditPath=qEnvironmentVariable("LYRA_READER_DOCUMENT_CACHE_DIR")+"/Audit/ai-requests.jsonl";
        const auto auditRows=[&]{QList<QJsonObject> rows;QFile audit(auditPath);if(audit.open(QIODevice::ReadOnly))for(const auto &line:audit.readAll().split('\n'))if(!line.isEmpty())rows.append(QJsonDocument::fromJson(line).object());return rows;};
        const int initialAuditCount=auditRows().size();
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/area.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        QFile file(path);QVERIFY(file.open(QIODevice::ReadOnly));const auto original=file.readAll();file.close();
        WorkspaceController workspace;QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);
        engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);workspace.openFile(QUrl::fromLocalFile(path));auto *reader=workspace.activeReader();
        QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QTRY_VERIFY(!readerSurfaceForTest(window)->property("positionRestoring").toBool());
        QVERIFY(settleReaderViewport(window));
        readerSurfaceForTest(window)->setProperty("fitting",false);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"changeZoom",Q_ARG(QVariant,1.0),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));
        readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","region-audit-synthetic-model"},{"imageInput",false}});
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"armRegion",Q_ARG(QVariant,false)));QTRY_VERIFY(readerSurfaceForTest(window)->property("regionSelecting").toBool());QVERIFY(settleReaderViewport(window));
        reader->requestText(0);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        const auto sourcePages=reader->pages(),sourceRows=reader->layoutRows();
        auto *page=visualItem(window->contentItem(),"pdfPage0");QVERIFY(page);
        const auto start=page->mapToScene(QPointF(60,55)*readerSurfaceForTest(window)->property("zoom").toDouble()).toPoint(),end=page->mapToScene(QPointF(480,235)*readerSurfaceForTest(window)->property("zoom").toDouble()).toPoint();
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,start);QTest::mouseMove(window,end,30);QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,end);
        QTRY_VERIFY_WITH_TIMEOUT(!reader->aiRegion().value("image_png").toString().isEmpty(),15000);
        QVERIFY2(reader->aiRegion().value("error").toString().isEmpty(),qPrintable(reader->aiRegion().value("error").toString()));QVERIFY(!readerSurfaceForTest(window)->property("regionSelecting").toBool());
        const auto attachment=reader->aiRegion();QCOMPARE(attachment.value("capture_scale").toDouble(),2.0);QVERIFY(attachment.value("text").toString().contains("quick brown fox"));
        const auto paperPlan=attachment.value("paper_plan").toMap();QVERIFY(paperPlan.contains("split_pt"));QVERIFY(paperPlan.contains("fallback"));QVERIFY(paperPlan.value("warning").isNull());
        const auto png=QByteArray::fromBase64(attachment.value("image_png").toByteArray());const auto picture=QImage::fromData(png);QVERIFY(!picture.isNull());QCOMPARE(picture.size(),QSize(attachment.value("image_width_px").toInt(),attachment.value("image_height_px").toInt()));
        const double pointerTolerance=1.01/readerSurfaceForTest(window)->property("zoom").toDouble();
        QVERIFY(std::abs(attachment.value("width_pt").toDouble()-420)<pointerTolerance);QVERIFY(std::abs(attachment.value("height_pt").toDouble()-180)<pointerTolerance);
        QVERIFY(std::abs(picture.width()-840)<=std::ceil(pointerTolerance*2));QVERIFY(std::abs(picture.height()-360)<=std::ceil(pointerTolerance*2));
        if(qEnvironmentVariableIsSet("LYRA_READER_REGION_DARK_NARROW")){readerSurfaceForTest(window)->setProperty("appearance","dark");window->resize(700,600);QTest::qWait(100);}
        auto *card=window->findChild<QObject *>("aiRegionCard");QVERIFY(card);QTRY_VERIFY(card->property("visible").toBool());
        QTRY_VERIFY_WITH_TIMEOUT(reader->aiRegionPaper().contains("rows") && !reader->aiRegionPaper().value("loading").toBool(),10000);
        auto *paperCard=qobject_cast<QQuickItem *>(card);QVERIFY(paperCard);QCOMPARE(paperCard->parentItem()->objectName(),QString("documentCanvas"));
        QCOMPARE(reader->pages(),sourcePages);QCOMPARE(reader->layoutRows(),sourceRows);QCOMPARE(visualItem(window->contentItem(),"pdfPage0"),page);
        QTRY_VERIFY(!card->property("motionActive").toBool() && paperCard->y()>=-1 && paperCard->y()+paperCard->height()<=paperCard->parentItem()->height()+1);
        auto *canvas=paperCard->parentItem();auto *anchorList=window->findChild<QQuickItem *>("pageList");QVERIFY(anchorList);
        // A tall tiled native window can fit this entire one-page fixture and its
        // Interleaf at 100%. Make the gap scrollable before testing its saved anchor.
        const double anchorZoom=std::max(2.0,2*anchorList->height()/reader->documentHeight());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"changeZoom",Q_ARG(QVariant,anchorZoom),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));
        QVERIFY(settleReaderViewport(window));
        const auto gapTop=reader->aiRegionPaper().value("gap_top").toDouble();
        const auto scrollZoom=readerSurfaceForTest(window)->property("zoom").toDouble();
        QVERIFY(QMetaObject::invokeMethod(canvas,"positionAnchor",Q_ARG(QVariant,QVariantMap({{"page",0},{"y",gapTop+80/scrollZoom}})),Q_ARG(QVariant,0)));
        QTRY_VERIFY(paperCard->y()<0 && paperCard->y()+paperCard->height()>0);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"saveReadingPosition"));
        const auto saved=workspace.viewState(reader);QCOMPARE(saved.value("viewportAnchor").toMap().value("y").toDouble(),gapTop);
        QCOMPARE(saved.value("offset").toDouble()/readerSurfaceForTest(window)->property("zoom").toDouble(),gapTop);
        QVERIFY(QMetaObject::invokeMethod(card,"close"));QVERIFY(reader->aiRegionPaper().isEmpty());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"saveReadingPosition"));
        const auto list=window->findChild<QQuickItem *>("pageList");QVERIFY(list);
        const double edge=reader->zoomPresetInset(),zoom=readerSurfaceForTest(window)->property("zoom").toDouble();
        const auto expectedClosed=std::max(0.0,reader->clampScroll(gapTop*zoom+edge,reader->documentHeight()*zoom+2*edge,list->height())-edge);
        QVERIFY(qAbs(workspace.viewState(reader).value("offset").toDouble()-expectedClosed)<.01);
        QVERIFY(QMetaObject::invokeMethod(card,"open"));QTRY_VERIFY_WITH_TIMEOUT(reader->aiRegionPaper().contains("rows") && !reader->aiRegionPaper().value("loading").toBool(),10000);
        QTRY_VERIFY(!card->property("motionActive").toBool() && paperCard->y()>=-1 && paperCard->y()+paperCard->height()<=canvas->height()+1);
        const auto paperSnapshot=qEnvironmentVariable("LYRA_READER_REGION_PAPER_SNAPSHOT");if(!paperSnapshot.isEmpty()){QTest::qWait(100);QVERIFY(window->grabWindow().save(paperSnapshot));}
        auto *crop=window->findChild<QObject *>("aiRegionImage"),*popup=window->findChild<QObject *>("aiRegionCapturePreview"),*captureButton=window->findChild<QObject *>("viewAiRegionCapture");
        QVERIFY(crop && popup && captureButton);
        QVERIFY(QMetaObject::invokeMethod(captureButton,"clicked"));QTRY_VERIFY(popup->property("visible").toBool());
        QTRY_COMPARE_WITH_TIMEOUT(crop->property("status").toInt(),1,10000);
        QVERIFY2(qAbs(crop->property("width").toDouble()/crop->property("height").toDouble()-double(picture.width())/picture.height())<.001,"The captured area must keep its pixel aspect ratio in the bounded preview");
        readerSurfaceForTest(window)->setProperty("paperAppearance","night");QCOMPARE(reader->aiRegion().value("image_png"),attachment.value("image_png"));QCOMPARE(readerSurfaceForTest(crop)->property("paperAppearance").toString(),QString("original"));
        QQmlExpression capturedToggle(QQmlEngine::contextForObject(crop),crop,"showText");auto *toggle=qobject_cast<QQuickItem *>(capturedToggle.evaluate().value<QObject *>());QVERIFY(!capturedToggle.hasError() && toggle);toggle->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(window,Qt::Key_Space);auto *capturedText=window->findChild<QQuickItem *>("aiRegionText");QVERIFY(capturedText);QTRY_VERIFY(capturedText->isVisible());verifyReadOnlyKeyboard(window,capturedText);QVERIFY(!QTest::currentTestFailed());QCOMPARE(server.requests.size(),0);
        QVERIFY(QMetaObject::invokeMethod(popup,"close"));QTRY_VERIFY(!popup->property("visible").toBool());
        QSignalSpy imageChanges(reader,&ReaderController::aiRegionImageChanged);const auto imageUrl=reader->aiRegionImage();
        reader->setAiRegionQuestion("What is shown in this synthetic area?");QCOMPARE(imageChanges.size(),0);QCOMPARE(reader->aiRegionImage(),imageUrl);QVERIFY(QMetaObject::invokeMethod(card,"prepare"));
        QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("plan").toMap().isEmpty(),10000);QCOMPARE(server.requests.size(),0);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        const auto textPlan=reader->aiState().value("plan").toMap();const auto textBody=textPlan.value("parts").toList().first().toMap().value("wire_body").toString();QVERIFY(!textBody.contains("data:image/png"));QVERIFY(textBody.contains("quick brown fox"));
        readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","region-audit-synthetic-model"},{"imageInput",true}});QVERIFY(!reader->startAi("local",textPlan));
        QVERIFY(QMetaObject::invokeMethod(card,"prepare"));QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("plan").toMap().isEmpty(),10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        const auto plan=reader->aiState().value("plan").toMap();const auto body=plan.value("parts").toList().first().toMap().value("wire_body").toString();QVERIFY(body.contains("data:image/png;base64,"+attachment.value("image_png").toString()));QVERIFY(!body.contains("paper_plan"));QCOMPARE(server.requests.size(),0);
        auto *payload=window->findChild<QObject *>("aiRegionPayload"),*displayedPayload=window->findChild<QObject *>("aiRegionDisplayedPayload");QVERIFY(payload && displayedPayload);QVERIFY(displayedPayload->property("text").toString().isEmpty());
        QVERIFY(QMetaObject::invokeMethod(payload,"open"));QTRY_VERIFY(payload->property("visible").toBool());QVERIFY(displayedPayload->property("text").toString().contains("Captured PNG bytes"));QVERIFY(!displayedPayload->property("text").toString().contains(attachment.value("image_png").toString()));QCOMPARE(payload->property("snapshot").toMap().value("parts").toList().first().toMap().value("wire_body").toString(),body);
        verifyReadOnlyKeyboard(window,qobject_cast<QQuickItem *>(displayedPayload));QVERIFY(!QTest::currentTestFailed());QCOMPARE(server.requests.size(),0);QCOMPARE(reader->aiState().value("plan").toMap(),plan);
        QVERIFY(QMetaObject::invokeMethod(payload,"close"));QTRY_VERIFY(!payload->property("visible").toBool());QVERIFY(displayedPayload->property("text").toString().isEmpty());
        const auto snapshots=qEnvironmentVariable("LYRA_READER_REGION_SNAPSHOT");if(!snapshots.isEmpty()){QTest::qWait(100);QVERIFY(window->grabWindow().save(snapshots));}
        auto *send=window->findChild<QQuickItem *>("sendAiRegion");QVERIFY(send && send->isEnabled());QVERIFY(settleRegionControl(window,paperCard,send,reader));QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,send->mapToScene(QPointF(send->width()/2,send->height()/2)).toPoint());
        auto *taskReview=window->findChild<QQuickWindow *>("aiTaskReviewWindow");QVERIFY(taskReview);QTRY_VERIFY(taskReview->isVisible());QCOMPARE(server.requests.size(),0);QVERIFY(QMetaObject::invokeMethod(taskReview,"send"));
        QTRY_COMPARE_WITH_TIMEOUT(server.requests.size(),1,10000);const auto raw=server.requests.first();QCOMPARE(raw.mid(raw.indexOf("\r\n\r\n")+4),body.toUtf8());
        QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("running").toBool(),10000);
        QVERIFY(reader->aiState().value("status").toString().contains("Preview the request again"));
        QTRY_VERIFY_WITH_TIMEOUT(!reader->regionPersistencePending() && reader->pendingCommands()==0,10000);
        QCOMPARE(server.requests.size(),1);
        QVERIFY(QMetaObject::invokeMethod(card,"prepare"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        const auto reviewed=reader->aiState().value("plan").toMap();QVERIFY(!reviewed.isEmpty() && reviewed!=plan);
        const auto reviewedBody=reviewed.value("parts").toList().first().toMap().value("wire_body").toString().toUtf8();
        auto fallback=QJsonDocument::fromJson(body.toUtf8()).object();QVERIFY(fallback.contains("stream_options"));fallback.remove("stream_options");
        QCOMPARE(QJsonDocument::fromJson(reviewedBody).object(),fallback);QCOMPARE(server.requests.size(),1);
        QVERIFY(settleRegionControl(window,paperCard,send,reader));QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,send->mapToScene(QPointF(send->width()/2,send->height()/2)).toPoint());
        QTRY_VERIFY(taskReview->isVisible());QCOMPARE(server.requests.size(),1);QVERIFY(QMetaObject::invokeMethod(taskReview,"send"));
        QTRY_COMPARE_WITH_TIMEOUT(server.requests.size(),2,10000);const auto retry=server.requests[1];QCOMPARE(retry.mid(retry.indexOf("\r\n\r\n")+4),reviewedBody);
        QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("running").toBool(),10000);QVERIFY(reader->aiState().value("output").toString().contains("Synthetic area answer"));
        QVERIFY(reader->aiState().value("output").toString().startsWith("Synthetic area answer."));
        auto *answer=visualItem(paperCard,"aiRegionAnswer");QVERIFY(answer);
        auto *questionBubble=visualItem(paperCard,"aiRegionAnswerQuestion");QVERIFY(questionBubble);
        QTRY_COMPARE(questionBubble->property("text").toString(),QString("What is shown in this synthetic area?"));
        QTRY_COMPARE(window->findChild<QQuickItem *>("aiRegionQuestion")->property("text").toString(),QString{});
        QTRY_VERIFY(questionBubble->x()>answer->x() && qAbs(questionBubble->x()+questionBubble->width()-answer->width())<1);
        QVERIFY(questionBubble->width()>180 && questionBubble->height()<45);
        QVERIFY(answer->property("text").toString().contains("href=\"p.1\""));
        QVERIFY(!answer->property("text").toString().contains("href=\"p.99\""));
        QCOMPARE(readerSurfaceForTest(window)->property("secondaryRow").toString(),QString("lyra"));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setSecondaryRow",Q_ARG(QVariant,QString{}),Q_ARG(QVariant,true)));
        QTRY_VERIFY(!readerSurfaceForTest(window)->property("regionSelecting").toBool() && card->property("opened").toBool());
        const auto completedSnapshot=qEnvironmentVariable("LYRA_READER_COMPLETED_REGION_SNAPSHOT");
        if(!completedSnapshot.isEmpty()) {
            readerSurfaceForTest(window)->setProperty("paperAppearance","original");
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showSidebar",Q_ARG(QVariant,"thumbnails")));
            QTRY_VERIFY(visualItem(window->contentItem(),"thumbnailPaper0"));
            auto *transcript=visualItem(paperCard,"aiRegionTranscript");QVERIFY(transcript);
            auto *scroll=transcript->property("contentItem").value<QQuickItem *>();QVERIFY(scroll);
            auto *contents=scroll->property("contentItem").value<QQuickItem *>();QVERIFY(contents);
            QVERIFY(QMetaObject::invokeMethod(canvas,"showRegionCard",Q_ARG(QVariant,QVariant::fromValue(reader))));
            card->setProperty("followTail",false);
            scroll->setProperty("contentY",std::clamp(questionBubble->mapToItem(contents,QPointF(0,0)).y(),0.,
                std::max(0.,scroll->property("contentHeight").toDouble()-scroll->height())));
            QVERIFY(settleRegionControl(window,paperCard,questionBubble,reader));
            QVERIFY(window->grabWindow().save(completedSnapshot));
        }
        QVERIFY(reader->saveAiRegionNote());QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        const auto savedRegionId=reader->aiRegion().value("history_id").toString();QSignalSpy regionReads(reader,&ReaderController::commandFinished);
        const auto firstRead=reader->submit("region_get",{{"id",savedRegionId}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVariantMap firstEntry;
        for(const auto &row:regionReads)if(row[0].toULongLong()==firstRead){QVERIFY(row[3].toString().isEmpty());firstEntry=row[2].toMap();}
        QVERIFY(!firstEntry.isEmpty());const auto firstTurns=firstEntry.value("turns").toList();QCOMPARE(firstTurns.size(),2);
        QCOMPARE(firstTurns.first().toMap().value("state").toString(),QString("failed"));
        QCOMPARE(firstTurns.last().toMap().value("state").toString(),QString("finished"));
        QCOMPARE(firstTurns.last().toMap().value("sourcePages").toList(),reviewed.value("source_pages").toList());

        const auto pageBefore=readerSurfaceForTest(window)->property("currentPage");const QVariant sentSource=QVariantMap{{"source_pages",plan.value("source_pages")},{"generation",reader->documentGeneration()}};QVERIFY(QMetaObject::invokeMethod(card,"follow",Q_ARG(QVariant,"p.99"),Q_ARG(QVariant,sentSource)));QCOMPARE(readerSurfaceForTest(window)->property("currentPage"),pageBefore);
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QCOMPARE(auditRows().size(),initialAuditCount+2);
        QCOMPARE(auditRows().at(initialAuditCount).value("code").toString(),QString("http_error"));QCOMPARE(auditRows().at(initialAuditCount).value("outcome").toString(),QString("failed"));QCOMPARE(auditRows().last().value("outcome").toString(),QString("sent"));
        reader->setAiRegionQuestion("Second synthetic area question never logged");QVERIFY(QMetaObject::invokeMethod(card,"prepare"));QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("plan").toMap().isEmpty(),10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        const auto secondBody=reader->aiState().value("plan").toMap().value("parts").toList().first().toMap().value("wire_body").toString().toUtf8();QVERIFY(secondBody.contains("Synthetic area answer"));
        QVERIFY(settleRegionControl(window,paperCard,send,reader));QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,send->mapToScene(QPointF(send->width()/2,send->height()/2)).toPoint());QTRY_VERIFY(taskReview->isVisible());QCOMPARE(server.requests.size(),2);QVERIFY(QMetaObject::invokeMethod(taskReview,"send"));QTRY_COMPARE_WITH_TIMEOUT(server.requests.size(),3,10000);const auto secondRequest=server.requests.last();QCOMPARE(secondRequest.mid(secondRequest.indexOf("\r\n\r\n")+4),secondBody);QTRY_VERIFY(reader->aiState().value("output").toString().contains("partial area answer"));
        auto *stop=window->findChild<QQuickItem *>("stopAiRegion");QVERIFY(stop && stop->isVisible());
        const auto projectedGap=[&]{return reader->aiRegionPaper().value("card").toMap().value("gap_pt").toDouble()*readerSurfaceForTest(window)->property("zoom").toDouble()*canvas->property("paperProgress").toDouble();};
        QTRY_VERIFY_WITH_TIMEOUT(qAbs(projectedGap()-paperCard->height())<.01,10000);
        QTRY_VERIFY(paperCard->parentItem()->contains(stop->mapToItem(paperCard->parentItem(),QPointF(0,0))) && paperCard->parentItem()->contains(stop->mapToItem(paperCard->parentItem(),QPointF(stop->width(),stop->height()))));QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,stop->mapToScene(QPointF(stop->width()/2,stop->height()/2)).toPoint());QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("running").toBool(),10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QCOMPARE(reader->aiRegion().value("question").toString(),QString("Second synthetic area question never logged"));
        QTRY_COMPARE(reader->aiRegionPreviousTurns().size(),2);
        auto *previousAnswer=visualItem(paperCard,"aiRegionEarlierAnswer1");QVERIFY(previousAnswer);
        QVERIFY(previousAnswer->property("text").toString().contains("Synthetic area answer"));
        QVERIFY(previousAnswer->property("text").toString().contains("href=\"p.1\""));
        QVERIFY(!previousAnswer->property("text").toString().contains("href=\"p.99\""));
        QCOMPARE(auditRows().size(),initialAuditCount+3);QCOMPARE(auditRows().last().value("outcome").toString(),QString("cancelled"));
        QFile audit(auditPath);QVERIFY(audit.open(QIODevice::ReadOnly));const auto auditBytes=audit.readAll();QVERIFY(!auditBytes.contains("quick brown fox"));QVERIFY(!auditBytes.contains("Second synthetic"));QVERIFY(!auditBytes.contains(attachment.value("image_png").toByteArray()));QVERIFY(!auditBytes.contains("area.pdf"));
        audit.close();const auto restoreAudit=qScopeGuard([&]{QSaveFile restored(auditPath);if(restored.open(QIODevice::WriteOnly)){restored.write(auditBytes);restored.commit();}});
        QSaveFile broken(auditPath);QVERIFY(broken.open(QIODevice::WriteOnly));QCOMPARE(broken.write("incomplete audit"),qint64(16));QVERIFY(broken.commit());
        reader->setAiRegionQuestion("An unavailable audit must block HTTP");QVERIFY(QMetaObject::invokeMethod(card,"prepare"));QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("plan").toMap().isEmpty(),10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        const auto afterStopBody=reader->aiState().value("plan").toMap().value("parts").toList().first().toMap().value("wire_body").toString();QVERIFY(afterStopBody.contains("Synthetic area answer"));QVERIFY(!afterStopBody.contains("partial area answer"));
        QVERIFY(reader->startAi("local",reader->aiState().value("plan").toMap()));QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("running").toBool(),10000);QVERIFY(reader->aiState().value("status").toString().contains("audit"));QCOMPARE(server.requests.size(),3);
        QFile unchangedAudit(auditPath);QVERIFY(unchangedAudit.open(QIODevice::ReadOnly));QCOMPARE(unchangedAudit.readAll(),QByteArray("incomplete audit"));
        QVERIFY(reader->saveAiRegionNote());QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);regionReads.clear();
        const auto blockedRead=reader->submit("region_get",{{"id",savedRegionId}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVariantMap blockedEntry;
        for(const auto &row:regionReads)if(row[0].toULongLong()==blockedRead){QVERIFY(row[3].toString().isEmpty());blockedEntry=row[2].toMap();}
        QCOMPARE(blockedEntry.value("turns").toList().size(),4);QCOMPARE(blockedEntry.value("turns").toList()[2].toMap().value("state").toString(),QString("cancelled"));QVERIFY(blockedEntry.value("turns").toList()[2].toMap().value("answer").toString().contains("partial area answer"));QVERIFY(!blockedEntry.value("turns").toList().last().toMap().contains("sourcePages"));QCOMPARE(server.requests.size(),3);

        QVERIFY(reader->captureAiRegion(0,{{"x",60},{"y",55},{"width",220},{"height",440}},1));QTRY_VERIFY_WITH_TIMEOUT(!reader->aiRegion().value("image_png").toString().isEmpty(),10000);
        QVERIFY(QMetaObject::invokeMethod(captureButton,"clicked"));QTRY_VERIFY(popup->property("visible").toBool());
        QTRY_COMPARE_WITH_TIMEOUT(crop->property("status").toInt(),1,10000);
        QTRY_VERIFY_WITH_TIMEOUT(qAbs(crop->property("width").toDouble()/crop->property("height").toDouble()-.5)<.001,10000);
        QVERIFY(QMetaObject::invokeMethod(popup,"close"));QTRY_VERIFY(!popup->property("visible").toBool());
        readerSurfaceForTest(window)->setProperty("textViewVisible",true);auto *readable=visualItem(window->contentItem(),"accessiblePageText");QVERIFY(readable);QTRY_VERIFY(readable->isVisible());
        QVERIFY(QMetaObject::invokeMethod(card,"close"));QTRY_VERIFY(readable->hasActiveFocus());QVERIFY(reader->aiRegionPaper().isEmpty());QVERIFY(!card->property("opened").toBool());QCOMPARE(server.requests.size(),3);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openRegionNotes"));auto *savedNotes=window->findChild<QObject *>("regionNotes");QVERIFY(savedNotes);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(QMetaObject::invokeMethod(savedNotes,"load",Q_ARG(QVariant,savedRegionId)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        savedNotes->setProperty("turnIndex",1);
        QTRY_VERIFY(visualItem(window->contentItem(),"regionNoteSource1"));auto *sentPage=visualItem(window->contentItem(),"regionNoteSource1");QTRY_VERIFY(sentPage->isVisible());QVERIFY(sentPage->isEnabled());
        const auto beforeSource=readerSurfaceForTest(window)->property("currentPage");QVERIFY(QMetaObject::invokeMethod(savedNotes,"followSource",Q_ARG(QVariant,99)));QCOMPARE(readerSurfaceForTest(window)->property("currentPage"),beforeSource);QVERIFY(readerSurfaceForTest(window)->property("operationStatus").toString().contains("unavailable"));
        readerSurfaceForTest(window)->setProperty("operationStatus",QString{});QVERIFY(QMetaObject::invokeMethod(sentPage,"clicked"));QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),0);QVERIFY(readerSurfaceForTest(window)->property("operationStatus").toString().isEmpty());
        const auto generation=savedNotes->property("ownerGeneration");savedNotes->setProperty("ownerGeneration",generation.toInt()-1);QVERIFY(QMetaObject::invokeMethod(savedNotes,"followSource",Q_ARG(QVariant,1)));QVERIFY(readerSurfaceForTest(window)->property("operationStatus").toString().contains("unavailable"));savedNotes->setProperty("ownerGeneration",generation);
        savedNotes->setProperty("turnIndex",3);QTRY_VERIFY(!visualItem(window->contentItem(),"regionNoteSource1"));QVERIFY(QMetaObject::invokeMethod(savedNotes,"followSource",Q_ARG(QVariant,1)));QVERIFY(readerSurfaceForTest(window)->property("operationStatus").toString().contains("unavailable"));
        QVERIFY(QMetaObject::invokeMethod(savedNotes,"close"));QCOMPARE(server.requests.size(),3);
        reader->clearAiRegion();
        QVERIFY(reader->reopenAiRegion(savedRegionId,reader->regionHistory().value("revision").toString()));
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        const auto earlier=reader->aiRegionPreviousTurns();
        QCOMPARE(earlier.size(),3);
        QCOMPARE(earlier[1].toMap().value("responsePlan").toMap().value("source_pages").toList(),reviewed.value("source_pages").toList());
        QCOMPARE(earlier.last().toMap().value("state").toString(),QString("cancelled"));
        QVERIFY(file.open(QIODevice::ReadOnly));QCOMPARE(file.readAll(),original);
    }

void ReaderChecks::regionPaperUnfoldClipsNativeTextAndHoldsRasterDemand_data() {
        QTest::addColumn<double>("zoom");QTest::newRow("page")<<1.0;QTest::newRow("tiles")<<3.0;
    }

void ReaderChecks::regionPaperUnfoldClipsNativeTextAndHoldsRasterDemand() {
        QFETCH(double,zoom);
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("paper-unfold.pdf");
        {QPdfWriter writer(path);writer.setResolution(72);writer.setPageSize(QPageSize(QSizeF(595,842),QPageSize::Point));writer.setPageMargins(QMarginsF(0,0,0,0),QPageLayout::Point);
            QPainter paint(&writer);QVERIFY(paint.isActive());paint.setPen(Qt::black);
            for(int i=0;i<3;++i){if(i)QVERIFY(writer.newPage());paint.drawText(QPointF(60,90),QString("PUBLIC_MOTION_PAGE_%1").arg(i+1));paint.drawText(QPointF(60,260),QString("PUBLIC_BELOW_CUT_%1").arg(i+1));}QVERIFY(paint.end());}
        QFile file(path);QVERIFY(file.open(QIODevice::ReadOnly));const auto original=file.readAll();file.close();
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;const auto previousMotion=readerSurfaceForTest(window)->property("reduceMotion");auto restoreMotion=qScopeGuard([&]{readerSurfaceForTest(window)->setProperty("reduceMotion",previousMotion);});readerSurfaceForTest(window)->setProperty("reduceMotion",false);
        view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_VERIFY(reader->pageCount()==3 && !reader->loading() && reader->pendingCommands()==0 && !readerSurfaceForTest(window)->property("positionRestoring").toBool());
        readerSurfaceForTest(window)->setProperty("secondaryRow","lyra");QVERIFY(settleReaderViewport(window));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"changeZoom",Q_ARG(QVariant,zoom),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));
        reader->requestText(0);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(reader->captureAiRegion(0,{{"x",60},{"y",55},{"width",420},{"height",180}},1));
        QTRY_VERIFY_WITH_TIMEOUT(reader->aiRegion().contains("image_png"),10000);
        auto *page=qobject_cast<PageItem *>(visualItem(window->contentItem(),"pdfPage0"));QVERIFY(page);
        QTRY_VERIFY_WITH_TIMEOUT(page->refined(),10000);QCOMPARE(page->rasterScale(),zoom);
        QVERIFY(settleRasterWork(reader));if(zoom>1)QVERIFY(page->loadedTileCount()>0);
        const auto enqueued=[] {const auto stats=RasterJobs::statistics();return stats.value("completed").toLongLong()+stats.value("running").toLongLong()+stats.value("queued").toLongLong();};
        auto *card=window->findChild<QQuickItem *>("aiRegionCard");auto *body=window->findChild<QQuickItem *>("aiRegionBody");auto *question=window->findChild<QQuickItem *>("aiRegionQuestion");QVERIFY(card && body && question);
        const auto font=question->property("font");
        readerSurfaceForTest(window)->setProperty("secondaryRow","lyra");QVERIFY(QMetaObject::invokeMethod(card,"open"));
        QTRY_VERIFY_WITH_TIMEOUT(reader->aiRegionPaper().contains("rows") && card->property("motionActive").toBool(),10000);
        QTRY_VERIFY_WITH_TIMEOUT(card->property("revealProgress").toDouble()>0,10000);
        auto *capturePreview=window->findChild<QObject *>("aiRegionCapturePreview");QVERIFY(capturePreview);
        QVERIFY(!capturePreview->property("visible").toBool());
        // The separate capture popover does not participate in the reveal geometry.
        auto *animation=window->findChild<QObject *>("paperRevealMotion");QVERIFY(animation);QCOMPARE(animation->property("duration").toInt(),220);
        QVERIFY(QMetaObject::invokeMethod(animation,"pause"));QVERIFY(card->property("motionActive").toBool());
        const auto before=enqueued();const auto plans=reader->tilePlanBatches();
        // Hold representative geometry frames longer than the normal demand debounce.
        // A stalled/slow animation must not accidentally schedule PDF work either.
        for(const double progress:{.25,.5,.75}) {
            card->setProperty("revealProgress",progress);QTest::qWait(60);
            QVERIFY(page->rasterDemandPaused());QCOMPARE(enqueued(),before);QCOMPARE(reader->tilePlanBatches(),plans);
            QCOMPARE(question->property("font"),font);QCOMPARE(body->height(),card->property("fullHeight").toDouble());
            QVERIFY(qAbs(card->height()-body->height()*progress)<.01);
            if(progress==.5) {
                QObject otherSurface;auto dropSurface=qScopeGuard([&]{RenderBudget::instance()->setClient(&otherSurface,0);});
                RenderBudget::instance()->setClient(&otherSurface,20);QTest::qWait(90);
                QCOMPARE(enqueued(),before);QCOMPARE(reader->tilePlanBatches(),plans);
                RenderBudget::instance()->setClient(&otherSurface,0);QTest::qWait(90);
                QCOMPARE(enqueued(),before);QCOMPARE(reader->tilePlanBatches(),plans);
            }
            QVERIFY2(card->y()>=-.01 && card->y()+card->height()<=card->parentItem()->height()+.01,"The revealed native card must remain inside the viewport.");
            const auto evidence=qEnvironmentVariable("LYRA_READER_REVEAL_EVIDENCE_DIR");
            if(!evidence.isEmpty()){QVERIFY(QDir().mkpath(evidence));QVERIFY(window->grabWindow().save(evidence+QString("/unfold-z%1-p%2.png").arg(int(zoom*100)).arg(int(progress*100))));}
        }
        QVERIFY(QMetaObject::invokeMethod(animation,"resume"));
        int openingFrames=0;const auto sourcePages=reader->pages();QElapsedTimer limit;limit.start();
        while(card->property("motionActive").toBool() && limit.elapsed()<3000) {
            const double progress=card->property("revealProgress").toDouble();
            if(progress>0 && progress<1) {
                ++openingFrames;QVERIFY(card->clip());QVERIFY(page->rasterDemandPaused());
                QVERIFY(qAbs(card->height()-body->height()*progress)<.01);QCOMPARE(question->property("font"),font);
                QCOMPARE(body->height(),card->property("fullHeight").toDouble());QCOMPARE(enqueued(),before);QCOMPARE(reader->tilePlanBatches(),plans);
                QVERIFY(page->paperLayout());QVERIFY(qAbs(page->paperLayout()->gap-reader->aiRegionPaper().value("card").toMap().value("gap_pt").toDouble()*progress)<.01);
            }
            QTest::qWait(16);
        }
        QVERIFY(openingFrames>=2);QVERIFY(!card->property("motionActive").toBool());QVERIFY(!page->rasterDemandPaused());
        QCOMPARE(card->height(),body->height());QCOMPARE(reader->pages(),sourcePages);
        QVERIFY(settleRasterWork(reader));
        const auto gapTop=reader->aiRegionPaper().value("gap_top").toDouble();
        QVERIFY(QMetaObject::invokeMethod(card->parentItem(),"positionAnchor",Q_ARG(QVariant,QVariantMap({{"page",0},{"y",gapTop+80/zoom}})),Q_ARG(QVariant,0)));
        QTRY_VERIFY(qAbs(card->y()+80)<1.01);QVERIFY(settleRasterWork(reader));
        const auto closingBottom=card->y()+card->height();const auto closingBefore=enqueued();const auto closingPlans=reader->tilePlanBatches();
        QVERIFY(QMetaObject::invokeMethod(card,"closeAnimated"));QVERIFY(QMetaObject::invokeMethod(animation,"pause"));
        // Read settled geometry rather than the interval between animation publication
        // and the queued scroll adjustment, which can span separate native callbacks.
        for(const double progress:{.99,.9,.75,.5,.25}) {
            card->setProperty("revealProgress",progress);QTest::qWait(60);
            const auto endBound=gapTop*zoom+card->parentItem()->height()-(reader->documentHeight()*zoom+card->height());
            const auto expectedY=qMax(qMin(0.0,closingBottom-card->height()),endBound);
            QVERIFY2(qAbs(card->y()-expectedY)<1.01,qPrintable(QString("Closing gap anchor moved %1 -> %2").arg(expectedY).arg(card->y())));
            QCOMPARE(enqueued(),closingBefore);QCOMPARE(reader->tilePlanBatches(),closingPlans);
        }
        QVERIFY(QMetaObject::invokeMethod(animation,"resume"));int closingFrames=0;limit.restart();
        while(card->property("opened").toBool() && limit.elapsed()<3000) {
            const double progress=card->property("revealProgress").toDouble();
            if(progress>0 && progress<1) {
                ++closingFrames;QVERIFY(page->rasterDemandPaused());QCOMPARE(enqueued(),closingBefore);QCOMPARE(reader->tilePlanBatches(),closingPlans);
                QCOMPARE(body->height(),card->property("fullHeight").toDouble());QCOMPARE(question->property("font"),font);
                QVERIFY(qAbs(card->height()-body->height()*progress)<.01);
            }
            QTest::qWait(16);
        }
        QVERIFY(closingFrames>=2);QVERIFY(!card->property("opened").toBool());QVERIFY(reader->aiRegionPaper().isEmpty());QVERIFY(!page->rasterDemandPaused());
        readerSurfaceForTest(window)->setProperty("reduceMotion",true);QVERIFY(QMetaObject::invokeMethod(card,"open"));
        QTRY_VERIFY_WITH_TIMEOUT(reader->aiRegionPaper().contains("rows") && !card->property("needsReveal").toBool(),10000);
        QCOMPARE(card->property("revealProgress").toDouble(),1.0);QVERIFY(!card->property("motionActive").toBool());QCOMPARE(card->height(),body->height());
        QVERIFY(QMetaObject::invokeMethod(card,"closeAnimated"));QVERIFY(!card->property("opened").toBool());QVERIFY(reader->aiRegionPaper().isEmpty());
        reader->clearAiRegion();QVERIFY(file.open(QIODevice::ReadOnly));QCOMPARE(file.readAll(),original);
    }

void ReaderChecks::regionPaperMotionsFinishOnReopenNavigationAndDocumentChanges() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("motion-cancel.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;const auto oldMotion=readerSurfaceForTest(window)->property("reduceMotion");auto restore=qScopeGuard([&]{readerSurfaceForTest(window)->setProperty("reduceMotion",oldMotion);});readerSurfaceForTest(window)->setProperty("reduceMotion",false);
        view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && reader->pendingCommands()==0 && !readerSurfaceForTest(window)->property("positionRestoring").toBool());
        readerSurfaceForTest(window)->setProperty("secondaryRow","lyra");QVERIFY(settleReaderViewport(window));
        reader->requestText(0);QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(reader->captureAiRegion(0,{{"x",60},{"y",55},{"width",420},{"height",180}},1));QTRY_VERIFY_WITH_TIMEOUT(reader->aiRegion().contains("image_png"),10000);
        auto *card=window->findChild<QQuickItem *>("aiRegionCard");QVERIFY(card);readerSurfaceForTest(window)->setProperty("secondaryRow","lyra");
        const auto openMoving=[&] {return QMetaObject::invokeMethod(card,"open");};
        QVERIFY(openMoving());QTRY_VERIFY(card->property("revealProgress").toDouble()>0 && card->property("revealProgress").toDouble()<1);
        view.workspace.newTab();QVERIFY(!card->property("opened").toBool());QVERIFY(reader->aiRegionPaper().isEmpty());QTest::qWait(260);QVERIFY(!card->property("opened").toBool());QVERIFY(view.workspace.activeReader()!=reader);
        view.workspace.selectTab(0);QTRY_COMPARE(readerSurfaceForTest(window)->property("currentReader").value<QObject *>(),reader);QVERIFY(openMoving());
        QTRY_VERIFY(card->property("revealProgress").toDouble()>0 && card->property("revealProgress").toDouble()<1);
        readerSurfaceForTest(window)->setProperty("reduceMotion",true);QVERIFY(!card->property("motionActive").toBool());QCOMPARE(card->property("revealProgress").toDouble(),1.0);
        QVERIFY(QMetaObject::invokeMethod(card,"close"));readerSurfaceForTest(window)->setProperty("reduceMotion",false);QVERIFY(openMoving());
        QTRY_VERIFY(card->property("revealProgress").toDouble()>0 && card->property("revealProgress").toDouble()<1);
        QVERIFY(QMetaObject::invokeMethod(card,"closeAnimated"));QVERIFY(card->property("closing").toBool());QVERIFY(openMoving());
        QTRY_VERIFY(!card->property("motionActive").toBool());QTest::qWait(260);QVERIFY(card->property("opened").toBool());QVERIFY(!card->property("closing").toBool());
        QVERIFY(QMetaObject::invokeMethod(card,"close"));QVERIFY(openMoving());QTRY_VERIFY(card->property("motionActive").toBool() && reader->aiRegionPaper().contains("rows"));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,0),Q_ARG(QVariant,100)));QVERIFY(!card->property("motionActive").toBool());QCOMPARE(card->property("revealProgress").toDouble(),1.0);
        QVERIFY(QMetaObject::invokeMethod(card,"close"));QVERIFY(openMoving());QTRY_VERIFY(card->property("motionActive").toBool() && reader->aiRegionPaper().contains("rows"));
        window->hide();QVERIFY(!card->property("motionActive").toBool());window->show();QVERIFY(QMetaObject::invokeMethod(card,"close"));QVERIFY(openMoving());
        QTRY_VERIFY(card->property("motionActive").toBool() && reader->aiRegionPaper().contains("rows"));reader->openFile(QUrl::fromLocalFile(path));
        QTRY_VERIFY(!reader->loading() && reader->pendingCommands()==0);QVERIFY(!card->property("opened").toBool());QVERIFY(reader->aiRegionPaper().isEmpty());QTest::qWait(260);QVERIFY(reader->aiRegionPaper().isEmpty());
        QTRY_COMPARE(reader->pendingRasters(),0);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"armRegion",Q_ARG(QVariant,false)));
        const auto used=RenderBudget::statistics().value("residentBytes").toLongLong();
        auto pressure=RenderBudget::reserve(RenderBudget::Kind::Resident,RenderBudget::residentLimit-used);QVERIFY(pressure);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"finishRegionSelection",Q_ARG(QVariant,0),Q_ARG(QVariant,QVariantMap({{"x",60},{"y",55},{"width",420},{"height",180}}))));
        QVERIFY(reader->aiRegion().contains("error"));QVERIFY(!reader->aiRegion().contains("image_png"));
        QTRY_VERIFY(card->property("opened").toBool() && card->height()>0 && !card->property("motionActive").toBool());
        QVERIFY(QMetaObject::invokeMethod(card,"close"));pressure.reset();reader->clearAiRegion();
    }

void ReaderChecks::regionPaperKeepsUnequalRowsDraftsAndDistantReadingAnchors_data() {
        QTest::addColumn<QString>("mode");QTest::addColumn<int>("ownerPage");QTest::addColumn<bool>("foot");
        QTest::newRow("continuous-tear")<<QString("Continuous")<<7<<false;
        QTest::newRow("facing-left-tear")<<QString("Facing")<<7<<false;
        QTest::newRow("facing-right-tear")<<QString("Facing")<<8<<false;
        QTest::newRow("facing-left-foot")<<QString("Facing")<<7<<true;
        QTest::newRow("facing-left-foot-late-layout")<<QString("Facing")<<7<<true;
        QTest::newRow("facing-right-foot")<<QString("Facing")<<8<<true;
        QTest::newRow("last-page-foot")<<QString("Continuous")<<11<<true;
        QTest::newRow("last-page-foot-tall")<<QString("Continuous")<<11<<true;
    }

void ReaderChecks::regionPaperKeepsUnequalRowsDraftsAndDistantReadingAnchors() {
        QFETCH(QString,mode);QFETCH(int,ownerPage);QFETCH(bool,foot);
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("paper-navigation.pdf");
        {QPdfWriter pdf(path);pdf.setResolution(72);pdf.setPageMargins(QMarginsF(0,0,0,0));
            QPainter painter;for(int page=0;page<12;++page){
                const auto height=page%3==0?640:page%3==1?760:900;
                pdf.setPageSize(QPageSize(QSizeF(400+50*(page%3),height),QPageSize::Point));
                if(page)QVERIFY(pdf.newPage());else QVERIFY(painter.begin(&pdf));
                painter.fillRect(QRectF(0,0,500,height),Qt::white);painter.setPen(Qt::black);painter.setFont(QFont("DejaVu Sans",13));
                painter.drawText(QPointF(40,90),QString("PUBLIC_PAPER_PAGE_%1").arg(page+1));
                painter.fillRect(QRectF(40,300,220,100),QColor("#88611B"));
                painter.drawText(QPointF(40,height-50),QString("PUBLIC_BOTTOM_%1").arg(page+1));
            }QVERIFY(painter.end());}
        QFile file(path);QVERIFY(file.open(QIODevice::ReadOnly));const auto original=file.readAll();file.close();
        MockChatServer server;QVERIFY(server.listen());NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;
        if(QByteArray(QTest::currentDataTag()).endsWith("-tall"))window->resize(1693,1385);
        view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_VERIFY(reader->pageCount()==12 && !reader->loading() && reader->pendingCommands()==0 && !readerSurfaceForTest(window)->property("positionRestoring").toBool());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setPageLayout",Q_ARG(QVariant,mode)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"changeZoom",Q_ARG(QVariant,1.0),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));
        const auto navigate=[&](int page,double y){return QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,page),Q_ARG(QVariant,y));};
        QVERIFY(navigate(ownerPage,0));QTRY_VERIFY(visualItem(window->contentItem(),"pdfPage"+QString::number(ownerPage)));
        reader->requestText(ownerPage);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        const auto sourcePages=reader->pages(),sourceRows=reader->layoutRows();QPointer<QQuickItem> originalPage=visualItem(window->contentItem(),"pdfPage"+QString::number(ownerPage));
        readerSurfaceForTest(window)->setProperty("secondaryRow","lyra");readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","public-paper-model"}});
        const QVariantMap rect{{"x",40},{"y",foot?300:70},{"width",220},{"height",foot?100:70}};
        QVERIFY(reader->captureAiRegion(ownerPage,rect,1));QTRY_VERIFY_WITH_TIMEOUT(reader->aiRegion().contains("image_png"),10000);
        auto *card=window->findChild<QObject *>("aiRegionCard");QVERIFY(card);QVERIFY(QMetaObject::invokeMethod(card,"open"));
        QTRY_VERIFY_WITH_TIMEOUT(reader->aiRegionPaper().contains("rows") && !reader->aiRegionPaper().value("loading").toBool() && !card->property("needsReveal").toBool(),10000);
        const auto plan=reader->aiRegionPaper();const auto geometry=plan.value("card").toMap();QCOMPARE(geometry.value("split_pt").isNull(),foot);
        QCOMPARE(reader->pages(),sourcePages);QCOMPARE(reader->layoutRows(),sourceRows);QVERIFY(originalPage);QCOMPARE(visualItem(window->contentItem(),"pdfPage"+QString::number(ownerPage)),originalPage.data());
        if(mode=="Facing") {
            const int mate=ownerPage%2?ownerPage+1:ownerPage-1;const auto source=sourcePages[mate].toMap();
            QVERIFY(source.value("height")!=sourcePages[ownerPage].toMap().value("height"));
            auto *item=visualItem(window->contentItem(),"pdfPage"+QString::number(mate));QVERIFY(item);
            QCOMPARE(item->height(),source.value("height").toDouble()*readerSurfaceForTest(window)->property("zoom").toDouble());
        }
        QPointer<QQuickItem> question=window->findChild<QQuickItem *>("aiRegionQuestion");QVERIFY(question);question->forceActiveFocus();for(const char letter:QByteArray("draft retained"))QTest::keyClick(window,letter);
        QTRY_COMPARE(reader->aiRegion().value("question").toString(),QString("draft retained"));const auto captureId=reader->aiRegion().value("history_id");
        QVERIFY(navigate(0,0));QTest::qWait(80);QVERIFY(card->property("opened").toBool());QVERIFY(question);QCOMPARE(question->property("text").toString(),QString("draft retained"));
        QVERIFY(navigate(ownerPage,0));QVERIFY(QMetaObject::invokeMethod(card,"open"));QTRY_VERIFY(!card->property("needsReveal").toBool());QVERIFY(question);QCOMPARE(reader->aiRegion().value("history_id"),captureId);
        auto *paperCard=qobject_cast<QQuickItem *>(card);QVERIFY(paperCard);auto *canvas=paperCard->parentItem();
        canvas->forceActiveFocus();QTRY_VERIFY(!question->hasActiveFocus());QTest::qWait(30);
        const auto currentPlan=reader->aiRegionPaper();const auto ownerRow=currentPlan.value("card_row").toInt();const auto gapLocal=currentPlan.value("gap_top").toDouble()-currentPlan.value("rows").toList()[ownerRow].toMap().value("top").toDouble();
        QVERIFY(QMetaObject::invokeMethod(canvas,"positionAnchor",Q_ARG(QVariant,QVariantMap({{"page",ownerPage},{"y",gapLocal+90}})),Q_ARG(QVariant,0)));
        // Aim inside the card at every zoom. Near the bottom of the compact
        // card a wrapping change can put the same pointer over PDF again.
        const double cardPoint=std::min(200.0,paperCard->height()*.66);
        QVERIFY(cardPoint>90);
        QTRY_VERIFY_WITH_TIMEOUT(paperCard->y()+cardPoint>0 && paperCard->y()+cardPoint<canvas->height(),3000);
        const double viewY=paperCard->y()+cardPoint;
        const bool lateLayout=QByteArray(QTest::currentDataTag()).endsWith("-late-layout");
        auto nudges=std::make_shared<int>(0);QPointer<QQuickItem> list=visualItem(window->contentItem(),"pageList");QVERIFY(list);
        if(lateLayout)connect(reader,&ReaderController::aiRegionPaperChanged,window,[reader,window,list,nudges]{
            if(*nudges || reader->aiRegionPaper().value("loading").toBool())return;
            *nudges=1;
            // Simulate a queued virtual-origin adjustment after the first plan restore.
            // Both callbacks are owned by this test window and never alter source rows.
            QTimer::singleShot(0,window,[window,list,nudges]{QTimer::singleShot(0,window,[list,nudges]{
                if(list){list->setProperty("contentY",list->property("contentY").toDouble()+2.375);*nudges=2;}
            });});
        });
        const auto fitting=reader->fitPresentation();
        const double expectedTail=foot && ownerPage==reader->pageCount()-1 ? fitting.value("inset").toDouble()*readerSurfaceForTest(window)->property("zoom").toDouble() : 0;
        for(const double zoom:{1.35,.9,1.0}) {
            if(zoom==.9){question->forceActiveFocus();QTRY_VERIFY(question->hasActiveFocus());}
            QVERIFY2(viewY>=paperCard->y() && viewY<paperCard->y()+paperCard->height(),
                qPrintable(QString("Pointer %1 outside card %2–%3 before zoom %4")
                    .arg(viewY).arg(paperCard->y()).arg(paperCard->y()+paperCard->height()).arg(zoom)));
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"changeZoom",Q_ARG(QVariant,zoom),Q_ARG(QVariant,paperCard->x()+paperCard->width()*.4),Q_ARG(QVariant,viewY)));
            QTRY_VERIFY_WITH_TIMEOUT(!reader->aiRegionPaper().value("loading").toBool() && qAbs(reader->aiRegionPaper().value("card").toMap().value("gap_pt").toDouble()*readerSurfaceForTest(window)->property("zoom").toDouble()-paperCard->height())<.01,10000);
            if(lateLayout)QTRY_COMPARE_WITH_TIMEOUT(*nudges,2,3000);
            QTRY_VERIFY2_WITH_TIMEOUT(qAbs(paperCard->y()+cardPoint-viewY)<.1,qPrintable(QString("zoom=%1 expectedY=%2 actualY=%3 height=%4 contentY=%5 originY=%6 pixelAligned=%7").arg(zoom).arg(viewY).arg(paperCard->y()+cardPoint).arg(paperCard->height()).arg(list->property("contentY").toDouble()).arg(list->property("originY").toDouble()).arg(list->property("pixelAligned").toBool())),3000);
            QVERIFY(question);QCOMPARE(question->property("text").toString(),QString("draft retained"));
            QVERIFY(canvas->property("paperTailPixels").toDouble()>=0 && canvas->property("paperTailPixels").toDouble()<=canvas->height());
            QVERIFY(std::abs(canvas->property("paperTailPixels").toDouble()-expectedTail)<.01);
        }
        const int destination=ownerPage<10?10:2;
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"changeZoom",Q_ARG(QVariant,1.15),Q_ARG(QVariant,paperCard->x()+paperCard->width()*.4),Q_ARG(QVariant,viewY)));
        QVERIFY(navigate(destination,80));QCOMPARE(canvas->property("paperTailPixels").toDouble(),0.0);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"saveReadingPosition"));const auto navigated=view.workspace.viewState(reader);
        QTRY_VERIFY_WITH_TIMEOUT(!reader->aiRegionPaper().value("loading").toBool() && qAbs(reader->aiRegionPaper().value("card").toMap().value("gap_pt").toDouble()*readerSurfaceForTest(window)->property("zoom").toDouble()-paperCard->height())<.01,10000);
        QTest::qWait(30);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"saveReadingPosition"));const auto before=view.workspace.viewState(reader);
        QCOMPARE(before.value("viewportAnchor").toMap().value("page"),navigated.value("viewportAnchor").toMap().value("page"));
        // ListView rounds recreated row origins to view pixels at fractional zoom.
        QVERIFY2(qAbs(before.value("viewportAnchor").toMap().value("y").toDouble()-navigated.value("viewportAnchor").toMap().value("y").toDouble())<1.01/readerSurfaceForTest(window)->property("zoom").toDouble(),qPrintable(QString("navigation anchor moved %1 -> %2").arg(navigated.value("viewportAnchor").toMap().value("y").toDouble()).arg(before.value("viewportAnchor").toMap().value("y").toDouble())));
        QVERIFY(QMetaObject::invokeMethod(card,"close"));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"saveReadingPosition"));const auto after=view.workspace.viewState(reader);
        QVERIFY2(qAbs(before.value("offset").toDouble()-after.value("offset").toDouble())<1.01,qPrintable(QString("source offset moved %1 -> %2").arg(before.value("offset").toDouble()).arg(after.value("offset").toDouble())));
        QCOMPARE(reader->pages(),sourcePages);QCOMPARE(reader->layoutRows(),sourceRows);QCOMPARE(server.requests.size(),0);
        reader->clearAiRegion();QVERIFY(file.open(QIODevice::ReadOnly));QCOMPARE(file.readAll(),original);
    }

void ReaderChecks::offscreenNoteBadgesReleaseTheirPaintObjects() {
        NativeCorpus::Viewer view;QVERIFY(view.window);QQmlComponent component(&view.engine);
        component.setData(R"(import QtQuick
            import LyraReader 1.0
            Item {
                width:700;height:700
                property alias notes:notes
                LyraReaderTheme { id:theme }
                QtObject {
                    id:reader
                    property var textPages:({})
                    property int documentGeneration:1
                    signal noteMarkersReady(double request,int page,var markers,string error)
                }
                QtObject {
                    id:fakeApp
                    property var currentReader:reader
                    property var placedTextEditor:null
                    property var selectedAnnotation:null
                    property var annotationDraft:null
                    property var erasePreview:[]
                    property var eraseDraft:[]
                    property real zoom:1
                    property string paperAppearance:"original"
                    property var colors:theme
                    property string annotationFont:"sans-serif"
                    property var annotations:[{id:"near",page:0,kind:"stickyNote",rect:{x:20,y:20,width:24,height:24},visible:true},
                        {id:"far",page:0,kind:"stickyNote",rect:{x:500,y:500,width:24,height:24},visible:true}]
                }
                AnnotationsLayer { id:notes;anchors.fill:parent;app:fakeApp;page:0;visibleRegion:Qt.rect(0,0,100,100) }
            })",QUrl("qrc:/qml/NoteVisibilityCheck.qml"));
        QScopedPointer<QObject> object(component.create());QVERIFY2(object,qPrintable(component.errorString()));auto *item=qobject_cast<QQuickItem *>(object.data());QVERIFY(item);item->setParentItem(view.window->contentItem());
        auto *notes=object->property("notes").value<QObject *>();QVERIFY(notes);
        QTRY_VERIFY(visualItem(item,"foldedNoteBadge_near"));QVERIFY(!visualItem(item,"foldedNoteBadge_far"));
        notes->setProperty("visibleRegion",QRectF(0,0,700,700));QTRY_VERIFY(visualItem(item,"foldedNoteBadge_far"));
        notes->setProperty("visibleRegion",QRectF(0,0,100,100));QTRY_VERIFY(!visualItem(item,"foldedNoteBadge_far"));QVERIFY(visualItem(item,"foldedNoteBadge_near"));
    }

void ReaderChecks::readingANoteAndEnteringEditPreserveRawTextUntilInput() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/raw-note.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());
        const auto raw=QString::fromUtf8("First\r\nSecond\rThird\u2029中文  ");
        reader->submit("mark_create",{{"entry",QVariantMap{{"kind","stickyNote"},{"page",0},{"version",1},{"rect",QVariantMap{{"x",80},{"y",90},{"width",22},{"height",22}}},{"fontSize",14},{"color","#88611Bff"},{"note",raw}}}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        const auto annotations=[&]{return reader->data().value("marks").toMap().value("annotations").toList();};QCOMPARE(annotations().size(),1);QCOMPARE(annotations()[0].toMap().value("note").toString(),raw);
        const auto annotation=readerSurfaceForTest(window)->property("annotations").value<QJSValue>().toVariant().toList().first();QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"selectAnnotation",Q_ARG(QVariant,annotation),Q_ARG(QVariant,false)));
        auto *body=window->findChild<QQuickItem *>("annotationNoteBody");auto *editor=window->findChild<QObject *>("placedTextEditing");QVERIFY(body && editor);QTRY_VERIFY(body->isVisible() && body->property("readOnly").toBool());body->forceActiveFocus();QTest::keyClick(window,Qt::Key_Return);
        QTRY_VERIFY_WITH_TIMEOUT(!body->property("readOnly").toBool(),10000);QTest::qWait(650);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QCOMPARE(annotations()[0].toMap().value("note").toString(),raw);QCOMPARE(editor->property("text").toString(),raw);
        QTest::keyClick(window,Qt::Key_Escape);QTRY_VERIFY_WITH_TIMEOUT(!editor->property("active").toBool(),10000);QCOMPARE(annotations()[0].toMap().value("note").toString(),raw);
    }

void ReaderChecks::inlineNoteLookupsWarmEvictedVisibleTextAndDropOldSources() {
        ReaderController reader;reader.openFile(QUrl::fromLocalFile(QCoreApplication::applicationDirPath()+"/fixtures/qt-nine-pages.pdf"));QTRY_VERIFY(reader.pageCount()==9 && !reader.loading() && !reader.pendingCommands());
        reader.requestText(0);QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);const auto chars=reader.textPages().value("0").toMap().value("chars").toList();
        QVariantMap first,last;for(const auto &v:chars){const auto c=v.toMap();if(c.value("width_pt").toDouble()<=0 || c.value("height_pt").toDouble()<=0)continue;if(first.isEmpty())first=c;else if(c.value("x_pt").toDouble()>first.value("x_pt").toDouble()+30 && qAbs(c.value("y_pt").toDouble()-first.value("y_pt").toDouble())<2){last=c;break;}}QVERIFY(!last.isEmpty());
        const QVariantMap box{{"x",last.value("x_pt")},{"y",last.value("y_pt")},{"width",last.value("width_pt")},{"height",last.value("height_pt")}};
        const QVariantList entries{QVariantMap{{"id","synthetic-comment"},{"boxes",QVariantList{box}}}};
        QSignalSpy ready(&reader,&ReaderController::noteMarkersReady);reader.requestNoteMarkers(0,entries);QTRY_COMPARE_WITH_TIMEOUT(ready.size(),1,10000);QVERIFY(ready[0][3].toString().isEmpty());const auto baseline=ready[0][2].toList();QVERIFY(!baseline.isEmpty());
        auto source=reader.renderSource();QString error;for(int page=1;page<9;++page)source->query({{"op","text"},{"page",page}},&error);QVERIFY(error.isEmpty());
        const auto cold=source->query({{"op","note_markers"},{"page",0},{"entries",entries}},&error).toMap();QVERIFY(error.isEmpty());QVERIFY(!cold.value("prepared").toBool());
        reader.requestNoteMarkers(0,entries);QTRY_COMPARE_WITH_TIMEOUT(ready.size(),2,10000);QVERIFY(ready[1][3].toString().isEmpty());QCOMPARE(ready[1][2].toList(),baseline);
        QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);QTRY_COMPARE_WITH_TIMEOUT(reader.findChildren<QFutureWatcherBase *>().size(),0,10000);ready.clear();
        auto *pool=QThreadPool::globalInstance();const auto oldLimit=pool->maxThreadCount();pool->setMaxThreadCount(1);
        QSemaphore entered,release;auto held=QtConcurrent::run([&]{entered.release();release.acquire();});auto restore=qScopeGuard([&]{release.release();pool->setMaxThreadCount(oldLimit);held.waitForFinished();});QVERIFY(entered.tryAcquire(1,3000));
        reader.requestNoteMarkers(0,entries);reader.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));
        release.release();pool->setMaxThreadCount(oldLimit);held.waitForFinished();restore.dismiss();
        QTRY_VERIFY_WITH_TIMEOUT(reader.pageCount()==1 && !reader.loading() && !reader.pendingCommands(),10000);QCOMPARE(ready.size(),0);
    }
