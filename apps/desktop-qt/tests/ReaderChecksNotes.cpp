#include "ReaderChecks.h"
#include "ReaderChecksSupport.h"

void ReaderChecks::sidebarMenuTargetsOneMarkAndNeverAReply() {
    QTemporaryDir scratch;
    QVERIFY(scratch.isValid());
    const auto path = scratch.filePath("sidebar-menu.pdf");
    QVERIFY(QFile::copy(root+"/tests/fixtures/annotated-replies.pdf", path));
    NativeCorpus::Viewer view;
    auto *window = view.window;
    QVERIFY(window);
    window->resize(1100, 920);
    view.workspace.openFile(QUrl::fromLocalFile(path));
    auto *reader = view.workspace.activeReader();
    QTRY_VERIFY(reader->pageCount()==2 && !reader->loading());
    QVERIFY(settleReaderViewport(window));
    auto *surface = readerSurfaceForTest(window);
    QVERIFY(QMetaObject::invokeMethod(surface, "showSidebar", Q_ARG(QVariant,"annotations")));
    auto *menu = window->findChild<QObject *>("sidebarAnnotationMenu");
    QVERIFY(menu);
    const auto visible = [&]{return menu->property("visible").toBool();};
    const auto row = [&](const QString &id) {
        return visualItem(window->contentItem(), "annotationThreadRow_"+id);
    };
    const QString parent = "nm:parent-highlight";
    const auto annotations = [&] {
        return reader->data().value("marks").toMap().value("annotations").toList();
    };
    QTRY_VERIFY(row(parent) && row("nm:reply-cross-page"));
    QTRY_VERIFY(!reader->pendingCommands());
    row("nm:reply-cross-page")->forceActiveFocus(Qt::TabFocusReason);
    QTest::keyClick(window,Qt::Key_Menu);
    QVERIFY(!visible());
    const auto open = [&] {
        QTRY_VERIFY(row(parent) && !reader->pendingCommands());
        auto *item = row(parent);
        QTest::mouseClick(window,Qt::RightButton,Qt::NoModifier,
                          item->mapToScene(QPointF(item->width()/2,10)).toPoint());
        QTRY_VERIFY(visible());
        QTRY_COMPARE(menu->property("count").toInt(),9);
        QTRY_COMPARE(menu->property("currentIndex").toInt(),0);
    };
    open();
    if (qEnvironmentVariableIsSet("LYRA_READER_QT_UI_CAPTURE")) {
        QTest::qWait(100);
        QVERIFY(window->grabWindow().save(qEnvironmentVariable("LYRA_READER_QT_UI_CAPTURE")+"/annotation-menu.png"));
    }
    QTest::keyClick(window,Qt::Key_Down);
    QTest::keyClick(window,Qt::Key_Down);
    QTRY_COMPARE(menu->property("currentIndex").toInt(),2);
    QTest::keyClick(window,Qt::Key_Return);
    QTRY_VERIFY(!visible() && annotations().size()==1 && !reader->pendingCommands());
    const auto mark = annotations().first().toMap();
    QCOMPARE(mark.value("fileIdentity").toString(),parent);
    QCOMPARE(mark.value("color").toString().toUpper(),QString("#70D06066"));
    const auto id = mark.value("id").toString();
    // Adopting the PDF mark replaces the model row. Wait for its visible
    // delegate, including any grouping changes from the passage query.
    QTRY_VERIFY(row(id) && row(id)->isVisible() && row(id)->property("hasMenu").toBool());
    QSignalSpy frames(window,&QQuickWindow::frameSwapped);
    window->update();
    QTRY_VERIFY(!frames.isEmpty());
    QTRY_VERIFY(row(id) && row(id)->isVisible() && row(id)->property("hasMenu").toBool() && !reader->pendingCommands());
    row(id)->forceActiveFocus(Qt::TabFocusReason);
    QTRY_VERIFY(row(id) && row(id)->hasActiveFocus());
    QTest::keyClick(window,Qt::Key_F10,Qt::ShiftModifier);
    QTRY_VERIFY(visible());
    QTRY_COMPARE(menu->property("currentIndex").toInt(),1);
    QTest::keyClick(window,Qt::Key_Up);
    QTRY_COMPARE(menu->property("currentIndex").toInt(),8);
    QTest::keyClick(window,Qt::Key_Return);
    QTRY_COMPARE(annotations().value(0).toMap().value("color").toString().toUpper(),QString("#9098A066"));
    reader->submit("marks_undo");
    QTRY_COMPARE(annotations().value(0).toMap().value("color").toString().toUpper(),QString("#70D06066"));
    reader->submit("marks_undo");
    QTRY_VERIFY(annotations().isEmpty());
    open();
    QTest::keyClick(window,Qt::Key_Escape);
    QTRY_VERIFY(!visible());
    QTRY_VERIFY(row(parent) && row(parent)->hasActiveFocus());
    open();
    QTest::keyClick(window,Qt::Key_Return);
    QTRY_VERIFY(!row(parent) && !reader->pendingCommands());
    reader->submit("marks_undo");
    open();
    QVERIFY(QMetaObject::invokeMethod(surface, "showSidebar", Q_ARG(QVariant,"bookmarks")));
    QTRY_VERIFY(!visible());
    QVERIFY(annotations().isEmpty());
}

void ReaderChecks::replySidebarRowsJumpToTheirRootAndRetainReplyIdentity() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/reply-roots.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/annotated-replies.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_VERIFY(reader->pageCount()==2 && !reader->loading());QVERIFY(settleReaderViewport(window));
        const auto rows=[&]{return readerSurfaceForTest(window)->property("annotationThreads").value<QJSValue>().toVariant().toMap().value("rows").toList();};
        const auto row=[&](const QString &id){for(const auto &v:rows())if(v.toMap().value("annotation").toMap().value("id")==id)return v.toMap();return QVariantMap{};};
        const auto cross=row("nm:reply-cross-page");QCOMPARE(cross.value("rootID").toString(),QString("nm:parent-highlight"));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,1),Q_ARG(QVariant,20)));QVERIFY(settleReaderViewport(window));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showSidebar",Q_ARG(QVariant,"annotations")));
        QTRY_VERIFY_WITH_TIMEOUT(visualItem(window->contentItem(),"annotationThreadRow_nm:reply-cross-page"),10000);auto *item=visualItem(window->contentItem(),"annotationThreadRow_nm:reply-cross-page");
        QVERIFY(QMetaObject::invokeMethod(item,"clicked"));QTRY_COMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),0);
        QCOMPARE(readerSurfaceForTest(window)->property("selectedSidebarAnnotationID").toString(),QString("nm:reply-cross-page"));QVERIFY(!readerSurfaceForTest(window)->property("selectedAnnotation").value<QJSValue>().toVariant().isValid());
        auto *paper=window->findChild<QObject *>("annotationNotePaperController");QVERIFY(paper);QVERIFY(!paper->property("opened").toBool());QVERIFY(item->property("highlighted").toBool());
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(reader->data().value("marks").toMap().value("annotations").toList().isEmpty());
        reader->submit("file_adopt",{{"id","nm:parent-highlight"}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        const auto adopted=reader->data().value("marks").toMap().value("annotations").toList().first().toMap();QCOMPARE(row("nm:reply-cross-page").value("rootID"),adopted.value("id"));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,1),Q_ARG(QVariant,20)));QVERIFY(settleReaderViewport(window));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"activateAnnotationThreadRow",Q_ARG(QVariant,cross)));QTRY_COMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),0);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"activateAnnotationThreadRow",Q_ARG(QVariant,row("nm:reply-two"))));QCOMPARE(readerSurfaceForTest(window)->property("selectedSidebarAnnotationID").toString(),QString("nm:reply-two"));QVERIFY(!paper->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"activateAnnotationThreadRow",Q_ARG(QVariant,row("nm:reply-to-hidden"))));QVERIFY(readerSurfaceForTest(window)->property("operationStatus").toString().contains("hidden"));
        reader->openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));
        QTRY_VERIFY(reader->pageCount()==1 && !reader->loading());QVERIFY(readerSurfaceForTest(window)->property("selectedSidebarAnnotationID").toString().isEmpty());
    }

void ReaderChecks::sameLayoutContentRevisionsKeepAWholePageUntilReplacementIsReady_data() {
        QTest::addColumn<QString>("layout");QTest::addColumn<QString>("edit");QTest::addColumn<bool>("checkPartial");
        for(const auto &layout:QStringList{"Continuous","Facing"})for(const auto &edit:QStringList{"delete","image","blackout","erase"}) {QTest::newRow(qPrintable(layout+"-"+edit))<<layout<<edit<<true;QTest::newRow(qPrintable(layout+"-"+edit+"-single-group"))<<layout<<edit<<false;}
    }

void ReaderChecks::sameLayoutContentRevisionsKeepAWholePageUntilReplacementIsReady() {
        QFETCH(QString,layout);QFETCH(QString,edit);QFETCH(bool,checkPartial);
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("revision-continuity.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        if(layout=="Facing") {QPdfWriter pdf(path);pdf.setResolution(72);pdf.setPageSize(QPageSize(QSizeF(500,600),QPageSize::Point));pdf.setPageMargins(QMarginsF(0,0,0,0));QPainter painter(&pdf);QVERIFY(painter.isActive());painter.setFont(QFont("DejaVu Sans",16));painter.drawText(QPointF(72,100),"LyraReader fixture title");QVERIFY(pdf.newPage());painter.drawText(QPointF(72,100),"Second facing page");QVERIFY(painter.end());}
        QFile originalFile(path);QVERIFY(originalFile.open(QIODevice::ReadOnly));const auto originalBytes=originalFile.readAll();originalFile.close();
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;window->resize(checkPartial?QSize(1800,1400):QSize(1100,850));if(qEnvironmentVariableIsSet("LYRA_READER_REVISION_DARK_NARROW")){readerSurfaceForTest(window)->setProperty("appearance","dark");readerSurfaceForTest(window)->setProperty("paperAppearance","night");}view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_VERIFY(reader->pageCount()==(layout=="Facing"?2:1) && !reader->loading() && !reader->pendingCommands());QVERIFY(settleReaderViewport(window));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setPageLayout",Q_ARG(QVariant,layout)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(settleReaderViewport(window));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"changeZoom",Q_ARG(QVariant,3.25),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,0),Q_ARG(QVariant,0)));QVERIFY(settleReaderViewport(window));
        QPointer<PageItem> page=qobject_cast<PageItem *>(visualItem(window->contentItem(),"pdfPage0"));QVERIFY(page);
        QTRY_VERIFY_WITH_TIMEOUT(page->refined() && page->texturesReady(),15000);QVERIFY(settleRasterWork(reader));QVERIFY(page->loadedTileCount()>(checkPartial?4:1));
        const auto capture=[&]{auto grab=page->grabToImage(QSize(300,400));if(!grab)return QImage{};QSignalSpy ready(grab.data(),&QQuickItemGrabResult::ready);if(ready.isEmpty() && !ready.wait(3000))return QImage{};return grab->image();};
        const auto saveImage=[&](const QImage &image,const QString &phase){const auto folder=qEnvironmentVariable("LYRA_READER_REVISION_SNAPSHOT_DIR");if(folder.isEmpty())return true;return QDir().mkpath(folder) && image.save(QDir(folder).filePath(layout.toLower()+"-"+edit+"-"+phase+".png"));};
        const auto before=capture();QVERIFY(!before.isNull());QVERIFY(saveImage(before,"before"));reader->submit("content_objects",{{"page",0}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        const auto objects=reader->data().value("content_objects").toMap();QVariantMap title;for(const auto &v:objects.value("items").toList())if((layout=="Facing" && v.toMap().value("kind")=="text") || v.toMap().value("text").toString().contains("LyraReader fixture")){title=v.toMap();break;}QVERIFY2(!title.isEmpty(),qPrintable(QString::fromUtf8(QJsonDocument::fromVariant(objects).toJson(QJsonDocument::Compact))));
        std::vector<std::unique_ptr<HeldRasterAdmission>> blocked;
        const auto hold=[&]{for(int i=0;i<RasterJobs::maximumQueued;++i){auto slot=std::make_unique<HeldRasterAdmission>();if(!slot->ticket)return false;blocked.push_back(std::move(slot));}return true;};
        QVERIFY(hold());const auto generation=reader->documentGeneration();const auto originalPages=reader->pages(),originalRows=reader->layoutRows();
        QVariantMap command{{"Delete",QVariantMap{{"revision",objects.value("revision")},{"target",title.value("id")}}}};
        if(edit=="image") {const auto image=scratch.filePath("continuity-colors.png");QImage pixels(8,8,QImage::Format_RGBA8888);pixels.fill(Qt::red);QVERIFY(pixels.save(image));command={{"InsertImage",QVariantMap{{"revision",objects.value("revision")},{"bounds",QVariantMap{{"x",72},{"y",65},{"width",220},{"height",80}}},{"image_path",image}}}};}
        else if(edit=="blackout" || edit=="erase")command={{"Redact",QVariantMap{{"revision",objects.value("revision")},{"bounds",title.value("bounds")},{"blackout",edit=="blackout"}}}};
        bool allowRaster=false;
        if(edit=="blackout" || edit=="erase") {reader->submit("content_redaction_preflight",{{"page",0},{"command",command}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));allowRaster=!reader->data().value("content_redaction_preflight").toList().isEmpty();}
        reader->submit("content_stage",{{"page",0},{"command",command},{"allow_raster",allowRaster}});
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));QVERIFY(reader->documentGeneration()!=generation);
        QCOMPARE(reader->pages(),originalPages);QCOMPARE(reader->layoutRows(),originalRows);QCOMPARE(qobject_cast<PageItem *>(visualItem(window->contentItem(),"pdfPage0")),page.data());QVERIFY(page->loaded());QVERIFY(page->revisionFallbackActive());QVERIFY(!page->refined());QVERIFY(!page->texturesReady());
        QCOMPARE(capture(),before);
        // Only a demand larger than one group has an observable partial phase.
        if(checkPartial) {
            bool heldPartial=false;
            const auto partial=[&]{if(!heldPartial){heldPartial=hold();}};
            const auto tile=connect(reader,&ReaderController::tileReady,window,[&](int p){if(p==0)partial();});const auto base=connect(reader,&ReaderController::pageReady,window,[&](int p,double){if(p==0)partial();});
            blocked.clear();QTRY_VERIFY_WITH_TIMEOUT(heldPartial,10000);QVERIFY(!page->refined());QCOMPARE(capture(),before);QVERIFY(saveImage(capture(),"partial"));
            disconnect(tile);disconnect(base);blocked.clear();
        }else blocked.clear();
        QTRY_VERIFY_WITH_TIMEOUT(page->refined() && page->texturesReady() && !page->revisionFallbackActive(),15000);
        // Exercise the actual row policy and shared transaction undo/redo.
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setSecondaryRow",Q_ARG(QVariant,"edit"),Q_ARG(QVariant,false)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        // Refined tiles can precede a late whole-page raster. Compare the fallback
        // against the last committed frame immediately before each transition.
        QVERIFY(settleRasterWork(reader));QVERIFY(hold());
        const auto after=capture();QVERIFY(!after.isNull());QVERIFY(after!=before);QVERIFY(saveImage(after,"after"));
        const auto editedGeneration=reader->documentGeneration();
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"undo"));QTRY_VERIFY_WITH_TIMEOUT(reader->documentGeneration()!=editedGeneration && !reader->pendingCommands(),15000);
        QVERIFY(page->revisionFallbackActive());QCOMPARE(capture(),after);blocked.clear();
        QTRY_VERIFY_WITH_TIMEOUT(page->refined() && page->texturesReady() && !page->revisionFallbackActive(),15000);
        QVERIFY(settleRasterWork(reader));QVERIFY(hold());
        const auto undone=capture();QVERIFY(!undone.isNull());QVERIFY(undone!=after);
        const auto undoneGeneration=reader->documentGeneration();
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"redo"));QTRY_VERIFY_WITH_TIMEOUT(reader->documentGeneration()!=undoneGeneration && !reader->pendingCommands(),15000);
        QVERIFY(page->revisionFallbackActive());QCOMPARE(capture(),undone);blocked.clear();
        QTRY_VERIFY_WITH_TIMEOUT(page->refined() && page->texturesReady() && !page->revisionFallbackActive(),15000);QVERIFY(capture()!=undone);
        QCOMPARE(readerSurfaceForTest(window)->property("layoutMode").toString(),layout);
        QVERIFY(originalFile.open(QIODevice::ReadOnly));QCOMPARE(originalFile.readAll(),originalBytes);originalFile.close();
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"saveDocument",Q_ARG(QVariant,false)));QTRY_VERIFY_WITH_TIMEOUT(!reader->pendingCommands() && !reader->hasUnsavedChanges(),15000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));
        QVERIFY(originalFile.open(QIODevice::ReadOnly));QVERIFY(originalFile.readAll()!=originalBytes);originalFile.close();reader->openFile(QUrl::fromLocalFile(path));QTRY_VERIFY_WITH_TIMEOUT(!reader->loading() && !reader->pendingCommands(),15000);QVERIFY(settleReaderViewport(window));
        page=qobject_cast<PageItem *>(visualItem(window->contentItem(),"pdfPage0"));QVERIFY(page);QTRY_VERIFY_WITH_TIMEOUT(page->refined() && page->texturesReady(),15000);QVERIFY(capture()!=before);
    }

void ReaderChecks::revisionFallbackRetiresForFailuresPressureAndIdentityChanges_data() {
        QTest::addColumn<QString>("action");
        for(const auto &a:QStringList{"failure","resident-pressure","texture-pressure","hide","replace-url","rotation","paper","policy","reprime","second-edit","undo-pending"})QTest::newRow(qPrintable(a))<<a;
    }

void ReaderChecks::revisionFallbackRetiresForFailuresPressureAndIdentityChanges() {
        QFETCH(QString,action);QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("revision-lifetime.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;if(qEnvironmentVariableIsSet("LYRA_READER_REVISION_DARK_NARROW")){window->resize(700,600);readerSurfaceForTest(window)->setProperty("appearance","dark");readerSurfaceForTest(window)->setProperty("paperAppearance","night");}view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());QVERIFY(settleReaderViewport(window));
        QPointer<PageItem> page=qobject_cast<PageItem *>(visualItem(window->contentItem(),"pdfPage0"));QVERIFY(page);QTRY_VERIFY_WITH_TIMEOUT(page->refined() && page->texturesReady(),15000);QVERIFY(settleRasterWork(reader));
        const auto capture=[&]{auto grab=page->grabToImage(QSize(300,400));if(!grab)return QImage{};QSignalSpy ready(grab.data(),&QQuickItemGrabResult::ready);if(ready.isEmpty() && !ready.wait(3000))return QImage{};return grab->image();};
        if(action=="reprime"){emit reader->rasterPressure(0);page->update();QVERIFY(!capture().isNull());}
        const auto before=capture();QVERIFY(!before.isNull());reader->submit("content_objects",{{"page",0}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        const auto objects=reader->data().value("content_objects").toMap();QVariantMap title;for(const auto &v:objects.value("items").toList())if(v.toMap().value("text").toString().contains("LyraReader fixture")){title=v.toMap();break;}QVERIFY(!title.isEmpty());
        std::vector<std::unique_ptr<HeldRasterAdmission>> blocked;for(int i=0;i<RasterJobs::maximumQueued;++i){auto slot=std::make_unique<HeldRasterAdmission>();QVERIFY(slot->ticket);blocked.push_back(std::move(slot));}
        if(action=="policy")page->setRevisionContinuityAllowed(false);
        const auto generation=reader->documentGeneration();reader->submit("content_stage",{{"page",0},{"command",QVariantMap{{"Delete",QVariantMap{{"revision",objects.value("revision")},{"target",title.value("id")}}}}}});
        QTRY_VERIFY_WITH_TIMEOUT(reader->documentGeneration()!=generation && !reader->pendingCommands(),15000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));QVERIFY(page);
        if(action=="policy"){QVERIFY(!page->revisionFallbackActive());QVERIFY(!page->loaded());page->setRevisionContinuityAllowed(true);}
        else {
            QVERIFY(page->revisionFallbackActive());QCOMPARE(capture(),before);
            if(action=="failure") {
                // This injects the controller's page-specific failure notification, not a
                // physical driver failure. A different page must not retire this snapshot.
                emit reader->rasterFailed(1);QVERIFY(page->revisionFallbackActive());emit reader->rasterFailed(0);QVERIFY(!page->revisionFallbackActive());QVERIFY(!page->loaded());QVERIFY(capture()!=before);
            }else if(action=="resident-pressure" || action=="texture-pressure") {
                const bool texture=action=="texture-pressure";const auto stats=RenderBudget::statistics();const auto key=texture?QString("textureBytes"):QString("residentBytes");const auto limit=texture?RenderBudget::textureLimit:RenderBudget::residentLimit;
                auto reserve=RenderBudget::reserve(texture?RenderBudget::Kind::Texture:RenderBudget::Kind::Resident,limit-stats.value(key).toLongLong()-1);QVERIFY(reserve);QSignalSpy pressure(reader,&ReaderController::rasterPressure);
                blocked.clear();QTRY_VERIFY_WITH_TIMEOUT(!page->revisionFallbackActive(),15000);
                if(texture)QVERIFY(RenderBudget::statistics().value("textureDenied").toLongLong()>stats.value("textureDenied").toLongLong());else QVERIFY(!pressure.isEmpty());
                QVERIFY(RenderBudget::statistics().value(key).toLongLong()<=limit);QVERIFY(capture()!=before);reserve.reset();
            }else if(action=="hide") {page->setResourceActive(false);QVERIFY(!page->revisionFallbackActive());QVERIFY(!page->loaded());page->setResourceActive(true);}
            else if(action=="replace-url") {reader->openFile(QUrl::fromLocalFile(root+"/tests/fixtures/multipage.pdf"));QTRY_VERIFY(reader->pageCount()==3 && !reader->loading());QVERIFY(!page || !page->revisionFallbackActive());}
            else if(action=="rotation") {const auto g=reader->documentGeneration();reader->submit("page_stage",{{"operation",QVariantMap{{"Rotate",QVariantMap{{"pages",QVariantList{0}},{"quarter_turns",1}}}}}});QTRY_VERIFY_WITH_TIMEOUT(reader->documentGeneration()!=g && !reader->pendingCommands(),15000);QVERIFY(!page || !page->revisionFallbackActive());}
            else if(action=="paper") {QVERIFY(page->configurePaper(reader->pages().first().toMap().value("height").toDouble(),20,40));QVERIFY(!page->revisionFallbackActive());page->clearPaperGeometry();}
            else if(action=="second-edit" || action=="undo-pending") {
                const auto g=reader->documentGeneration();
                if(action=="second-edit") {
                    reader->submit("content_objects",{{"page",0}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);const auto next=reader->data().value("content_objects").toMap();const auto items=next.value("items").toList();QVERIFY(!items.isEmpty());
                    reader->submit("content_stage",{{"page",0},{"command",QVariantMap{{"Delete",QVariantMap{{"revision",next.value("revision")},{"target",items.first().toMap().value("id")}}}}}});
                }else reader->submit("page_undo",{{"current_page",0},{"preserve_viewport",true}});
                QTRY_VERIFY_WITH_TIMEOUT(reader->documentGeneration()!=g && !reader->pendingCommands(),15000);QVERIFY(page && page->revisionFallbackActive());QCOMPARE(capture(),before);
            }
        }
        blocked.clear();
        if(action=="replace-url") {
            // Reopening can restore a different page. Establish the page-zero
            // viewport before requiring its visible-only texture demand to finish.
            QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(settleReaderViewport(window));
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,0),Q_ARG(QVariant,0)));QVERIFY(settleReaderViewport(window));
        }
        auto *current=qobject_cast<PageItem *>(visualItem(window->contentItem(),"pdfPage0"));QVERIFY(current);QTRY_VERIFY_WITH_TIMEOUT(current->refined() && current->texturesReady() && !current->revisionFallbackActive(),15000);
        // Hiding the final surface must release every previous-revision lease as well.
        current->setResourceActive(false);QVERIFY(!current->loaded());QVERIFY(!current->revisionFallbackActive());
    }

void ReaderChecks::closingDuringARevisionReleasesTheOldSceneAndPixelLeases() {
        const auto resident=RenderBudget::statistics().value("residentBytes").toLongLong(),texture=RenderBudget::statistics().value("textureBytes").toLongLong();
        for(int round=0;round<3;++round) {
            {
                QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("close-revision.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
                NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());QVERIFY(settleReaderViewport(view.window));
                auto *page=qobject_cast<PageItem *>(visualItem(view.window->contentItem(),"pdfPage0"));QVERIFY(page);QTRY_VERIFY_WITH_TIMEOUT(page->refined() && page->texturesReady(),15000);QVERIFY(settleRasterWork(reader));reader->submit("content_objects",{{"page",0}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);const auto objects=reader->data().value("content_objects").toMap(),first=objects.value("items").toList().first().toMap();
                std::vector<std::unique_ptr<HeldRasterAdmission>> held;for(int i=0;i<RasterJobs::maximumQueued;++i){auto ticket=std::make_unique<HeldRasterAdmission>();QVERIFY(ticket->ticket);held.push_back(std::move(ticket));}
                const auto generation=reader->documentGeneration();reader->submit("content_stage",{{"page",0},{"command",QVariantMap{{"Delete",QVariantMap{{"revision",objects.value("revision")},{"target",first.value("id")}}}}}});QTRY_VERIFY_WITH_TIMEOUT(reader->documentGeneration()!=generation && !reader->pendingCommands(),15000);QVERIFY(page->revisionFallbackActive());
            }
            QTRY_VERIFY_WITH_TIMEOUT(RenderBudget::statistics().value("residentBytes").toLongLong()<=resident,10000);
            QTRY_VERIFY_WITH_TIMEOUT(RenderBudget::statistics().value("textureBytes").toLongLong()<=texture,10000);
        }
    }

void ReaderChecks::stickyNotePaletteUsesPaperTokensInEveryInteractionState_data() {
        QTest::addColumn<bool>("darkPaper");
        QTest::addColumn<bool>("darkWindow");
        QTest::addColumn<int>("state");
        for (bool paper : {false, true}) for (bool window : {false, true}) for (int state = 0; state < 3; ++state)
            QTest::newRow(qPrintable(QString("paper-%1-window-%2-state-%3").arg(paper).arg(window).arg(state))) << paper << window << state;
    }

void ReaderChecks::stickyNotePaletteUsesPaperTokensInEveryInteractionState() {
        QFETCH(bool,darkPaper); QFETCH(bool,darkWindow); QFETCH(int,state);
        QTest::failOnWarning(QRegularExpression(".*(ReferenceError:|TypeError:|Binding loop).*"));
        QQmlEngine engine; QQmlComponent component(&engine);
        component.setData(R"(import QtQuick
            QtObject {
                id: specimen
                property bool darkPaper: false
                property bool darkWindow: false
                property int state: 0
                property color highlight: Qt.rgba(.2,.4,1,.01)
                property QtObject theme: LyraReaderTheme { dark: specimen.darkWindow }
                property var colors: theme.noteIconColors(state, darkPaper, null)
                property var inlineColors: theme.noteIconColors(state, darkPaper, highlight)
            })", QUrl("qrc:/qml/NotePaletteCheck.qml"));
        QScopedPointer<QObject> object(component.create());
        QVERIFY2(object,qPrintable(component.errorString()));
        QVERIFY(object->setProperty("darkPaper",darkPaper));
        QVERIFY(object->setProperty("darkWindow",darkWindow));
        QVERIFY(object->setProperty("state",state));
        const auto colors=readerSurfaceForTest(object)->property("colors").value<QJSValue>().toVariant().toMap();
        const QColor base(darkPaper ? "#463126" : "#FFF0E6");
        const QColor ink(darkPaper ? "#F3BD94" : "#8A4C26");
        const double amount=QList<double>{0,.24,.36}[state];
        const auto mixed=QColor::fromRgbF(base.redF()*(1-amount)+ink.redF()*amount,
                                        base.greenF()*(1-amount)+ink.greenF()*amount,
                                        base.blueF()*(1-amount)+ink.blueF()*amount,1);
        const auto surface=colors.value("paper").value<QColor>();
        QVERIFY2(qAbs(surface.red()-mixed.red())<=1 && qAbs(surface.green()-mixed.green())<=1
                 && qAbs(surface.blue()-mixed.blue())<=1,qPrintable(surface.name()));
        QCOMPARE(surface.alpha(),255);
        QCOMPARE(colors.value("fold").value<QColor>(),surface);
        QCOMPARE(colors.value("ink").value<QColor>(),ink);
        // Frozen sRGB samples from the native hover/open feedback policy.
        const QStringList inlinePaper=darkPaper ? QStringList{"#3D4769","#656C85","#7C8093"}
                                               : QStringList{"#A7BCF9","#8697C9","#7483AF"};
        const QStringList inlineInk=darkPaper ? QStringList{"#C1AB7F","#D3BC8C","#E7C07B"}
                                             : QStringList{"#857252","#79613A","#735423"};
        const auto inlineValues=object->property("inlineColors").value<QJSValue>().toVariant().toMap();
        const auto inlineSurface=inlineValues.value("paper").value<QColor>();
        const QColor expectedInline(inlinePaper[state]);
        QVERIFY(qAbs(inlineSurface.red()-expectedInline.red())<=1 && qAbs(inlineSurface.green()-expectedInline.green())<=1
                && qAbs(inlineSurface.blue()-expectedInline.blue())<=1);
        QCOMPARE(inlineValues.value("ink").value<QColor>(),QColor(inlineInk[state]));
        QVERIFY(object->setProperty("highlight",QColor::fromRgbF(.2,.4,1,1)));
        QCOMPARE(object->property("inlineColors").value<QJSValue>().toVariant().toMap(),inlineValues);
    }

void ReaderChecks::foldedNoteGlyphsHaveCompleteOpaqueArtworkAndBoundedTextures() {
        NativeCorpus::Viewer view;QVERIFY(view.window);view.window->requestActivate();QTRY_VERIFY(view.window->isExposed());QTRY_COMPARE(QGuiApplication::focusWindow(),view.window);
        QSize previous;int stable=0;QElapsedTimer configuration;configuration.start();
        while(configuration.elapsed()<3000 && stable<4){QTest::qWait(30);const auto size=view.window->size();if(size==previous)++stable;else stable=0;previous=size;}
        QVERIFY(stable>=4);QQmlComponent component(&view.engine);
        component.setData(R"(import QtQuick
            Item {
                width:64;height:64
                property alias badge:badge
                property alias theme:theme
                LyraReaderTheme { id:theme }
                NoteBadge { id:badge;objectName:"testNoteBadge";anchors.fill:parent;colors:theme }
            })",QUrl("qrc:/qml/NoteGlyphCheck.qml"));
        QScopedPointer<QObject> object(component.create());QVERIFY2(object,qPrintable(component.errorString()));
        auto *item=qobject_cast<QQuickItem *>(object.data());QVERIFY(item);item->setParentItem(view.window->contentItem());item->setPosition(QPointF(200,150));
        QTest::mouseMove(view.window,QPoint(view.window->width()-20,view.window->height()-20));
        auto *badge=visualItem(item,"testNoteBadge");QVERIFY(badge);auto *canvas=visualItem(badge,"noteBadgeCanvas");QVERIFY(canvas);
        // A non-null image can precede the render thread's queued completion event.
        // Keep the result alive until ready(), then read it on the GUI thread.
        const auto capture=[&]{QTest::qWait(80);auto grab=badge->grabToImage();if(!grab)return QImage{};QSignalSpy ready(grab.data(),&QQuickItemGrabResult::ready);if(ready.isEmpty() && !ready.wait(3000))return QImage{};return grab->image();};
        const auto sample=[](const QImage &image,double x,double y){return image.pixelColor(qFloor(x/24*image.width()),qFloor(y/24*image.height()));};
        auto normal=capture();QVERIFY(!normal.isNull());QCOMPARE(sample(normal,2,2).alpha(),0);QCOMPARE(sample(normal,19,19).alpha(),0);
        const auto evidence=qEnvironmentVariable("LYRA_READER_NOTE_PALETTE_EVIDENCE");
        if(!evidence.isEmpty())QVERIFY(normal.save(evidence+"-normal.png"));
        const auto paper=sample(normal,6,14);QVERIFY2(qAbs(paper.red()-255)<2 && qAbs(paper.green()-240)<2 && qAbs(paper.blue()-230)<2,qPrintable(paper.name()));QCOMPARE(paper.alpha(),255);
        const auto ink=sample(normal,10,8.25);QVERIFY(ink.red()<paper.red()-30);
        QSignalSpy painted(canvas,SIGNAL(painted()));QVERIFY(painted.isValid());
        QTest::mouseMove(view.window,badge->mapToScene(QPointF(32,32)).toPoint());QTRY_VERIFY(badge->property("hovered").toBool());
        // Canvas painting and the grab's texture upload are separate queued work.
        // Require an actual hover repaint, not just the old pixels after 80 ms.
        QTRY_VERIFY_WITH_TIMEOUT(painted.count()>0 && badge->property("hovered").toBool(),3000);
        QImage hovered;const auto hoverFrame=[&]{hovered=capture();return !hovered.isNull() && badge->property("hovered").toBool() && sample(hovered,6,14)!=paper;};
        QTRY_VERIFY2_WITH_TIMEOUT(hoverFrame(),qPrintable(QString("hover=%1 paint=%2 actual=%3 normal=%4 window=%5").arg(badge->property("hovered").toBool()).arg(painted.count()).arg(hovered.isNull()?QString("no image"):sample(hovered,6,14).name(QColor::HexArgb)).arg(paper.name(QColor::HexArgb)).arg(view.window->isExposed())),3000);
        if(!evidence.isEmpty())QVERIFY(hovered.save(evidence+"-hovered.png"));
        qInfo()<<"Note hover frame"<<badge->property("hovered")<<"paints"<<painted.count()<<sample(hovered,6,14)<<"normal"<<paper;
        QTest::mouseMove(view.window,QPoint(view.window->width()-20,view.window->height()-20));QTRY_VERIFY(!badge->property("hovered").toBool());
        const auto windowRect=canvas->property("canvasWindow").toRectF();const auto canvasSize=canvas->property("canvasSize").toSizeF();QCOMPARE(windowRect.size(),canvasSize);
        auto *theme=object->property("theme").value<QObject *>();QVERIFY(theme);theme->setProperty("dark",true);QCOMPARE(capture(),normal);
        badge->setProperty("active",true);auto active=capture();QVERIFY(sample(active,6,14)!=paper);
        if(!evidence.isEmpty())QVERIFY(active.save(evidence+"-active.png"));
        badge->setProperty("active",false);badge->setProperty("nightPaper",true);
        const auto darkSticker=capture();QVERIFY(!darkSticker.isNull());QCOMPARE(sample(darkSticker,6,14),QColor("#463126"));
        QCOMPARE(darkSticker.size(),normal.size());
        for(int y=0;y<normal.height();++y)for(int x=0;x<normal.width();++x)
            QCOMPARE(darkSticker.pixelColor(x,y).alpha(),normal.pixelColor(x,y).alpha());
        if(!evidence.isEmpty())QVERIFY(darkSticker.save(evidence+"-night.png"));
        badge->setProperty("nightPaper",false);badge->setProperty("active",true);
        badge->setProperty("inlineComment",true);badge->setProperty("highlight",QColor::fromRgbF(.2,.4,1,.01));auto translucent=capture();QCOMPARE(sample(translucent,6,14).alpha(),255);
        badge->setProperty("highlight",QColor::fromRgbF(.2,.4,1,1));QCOMPARE(capture(),translucent);
        const auto luminance=[](const QColor &c){return c.red()*.2126+c.green()*.7152+c.blue()*.0722;};
        const auto dots=sample(translucent,8.375,9.875);QVERIFY(luminance(dots)<luminance(sample(translucent,6,14))-20);
        badge->setProperty("nightPaper",true);auto night=capture();QVERIFY(qAbs(sample(night,6,14).red()-124)<=1);QCOMPARE(sample(night,6,14).alpha(),255);
        item->setWidth(2400);item->setHeight(2400);QCoreApplication::processEvents();QCOMPARE(canvas->property("canvasSize").toSizeF(),QSizeF(192,192));
        item->setWidth(64);item->setHeight(64);
        QTest::mouseMove(view.window,QPoint(view.window->width()-20,view.window->height()-20));
        const QList<QColor> tints{QColor::fromRgb(255,190,225,128),QColor::fromRgb(180,220,255,128),QColor::fromRgb(255,128,0,128)};
        const auto brightness=[&](const QImage &image){const auto c=sample(image,6,14);return c.red()*.2126+c.green()*.7152+c.blue()*.0722;};
        for(bool darkPaper:{false,true})for(int tint=-1;tint<tints.size();++tint) {
            badge->setProperty("nightPaper",darkPaper);badge->setProperty("inlineComment",tint>=0);if(tint>=0)badge->setProperty("highlight",tints[tint]);
            badge->setProperty("active",false);badge->setProperty("canvasHovered",false);const auto resting=capture();QVERIFY(!resting.isNull());
            badge->setProperty("canvasHovered",true);const auto over=capture();QVERIFY(!over.isNull());
            badge->setProperty("active",true);const auto opened=capture();QVERIFY(!opened.isNull());
            const double direction=darkPaper?1:-1;
            QVERIFY2(direction*(brightness(over)-brightness(resting))>=(darkPaper?25:30),"The small note marker must visibly change on hover in both paper appearances");
            QVERIFY2(direction*(brightness(opened)-brightness(over))>=12,"An open note needs a second visible feedback step");
            QCOMPARE(opened.size(),resting.size());QCOMPARE(over.size(),resting.size());
            for(int y=0;y<resting.height();++y)for(int x=0;x<resting.width();++x) {
                QCOMPARE(over.pixelColor(x,y).alpha(),resting.pixelColor(x,y).alpha());QCOMPARE(opened.pixelColor(x,y).alpha(),resting.pixelColor(x,y).alpha());
            }
        }
    }

void ReaderChecks::readingTargetsPrepareOnlyOnDemandAndHoverUsesNoEngineQueries_data() {
        QTest::addColumn<QString>("fixture");
        for(const auto &name:{QString("narrative-citation.pdf"),QString("cross-references.pdf"),QString("link-borders.pdf")})QTest::newRow(qPrintable(name))<<name;
    }

void ReaderChecks::readingTargetsPrepareOnlyOnDemandAndHoverUsesNoEngineQueries() {
        QFETCH(QString,fixture);QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath(fixture);QVERIFY(QFile::copy(root+"/tests/fixtures/"+fixture,path));
        ReaderController reader;reader.openFile(QUrl::fromLocalFile(path));QTRY_VERIFY(reader.pageCount()>0 && !reader.loading() && !reader.pendingCommands());
        const auto source=reader.renderSource();QVERIFY(source);const auto initial=source->indexStatistics();
        ReadingTargets targets;targets.setReader(&reader);targets.setPage(0);
        QVERIFY(!targets.busy());QVERIFY(!targets.contains(100,100));QCOMPARE(source->indexStatistics(),initial);
        targets.setActive(true);QTRY_VERIFY_WITH_TIMEOUT(!targets.busy(),15000);QVERIFY2(targets.error().isEmpty(),qPrintable(targets.error()));QVERIFY(targets.targetCount()>0);
        reader.submit("page_targets",{{"page",0}});QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);
        const auto model=reader.data().value("page_targets").toMap();bool found=false;
        for(const auto &kind:{QString("links"),QString("citations"),QString("mentions")})for(const auto &v:model.value(kind).toList()) {
            const auto r=v.toMap();const QPointF p(r.value("x_pt").toDouble()+r.value("width_pt").toDouble()/2,r.value("y_pt").toDouble()+r.value("height_pt").toDouble()/2);
            if(targets.contains(p.x(),p.y()))found=true;
        }
        if (fixture=="link-borders.pdf") {
            QCOMPARE(targets.linkAt(100,182).value("uri").toString(),QString("https://example.org/green"));
            QVERIFY(targets.linkAt(280,182).contains("uri"));
            QVERIFY(targets.linkAt(280,182).value("uri").toString().isEmpty());
            QVERIFY(targets.linkAt(5,182).isEmpty());
        }
        QVERIFY(found);const auto prepared=source->indexStatistics(),counts=targets.statistics();
        for(int i=0;i<4096;++i)(void)targets.contains(i%600,i%790);
        QVERIFY(!targets.contains(std::numeric_limits<double>::quiet_NaN(),0));QVERIFY(!targets.contains(0,std::numeric_limits<double>::infinity()));QVERIFY(!targets.contains(-10,-10));
        QCOMPARE(source->indexStatistics(),prepared);QCOMPARE(targets.statistics(),counts);QCOMPARE(counts.value("requests").toULongLong(),qulonglong(1));
        targets.setActive(false);QVERIFY(targets.linkAt(100,182).isEmpty());QCOMPARE(targets.targetCount(),0);QVERIFY(!targets.contains(100,100));QCOMPARE(source->indexStatistics(),prepared);
    }

void ReaderChecks::readingTargetWorkersBoundAdmissionCancelAndRetireWithoutTheirReader() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("cold.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/narrative-citation.pdf",path));
        auto *reader=new ReaderController;reader->openFile(QUrl::fromLocalFile(path));QTRY_VERIFY(reader->pageCount()==2 && !reader->loading() && !reader->pendingCommands());const auto source=reader->renderSource();
        HeldRasterAdmission held;QVERIFY(held.ticket);QList<ReadingTargets *> targets;ReadingTargets *retained=nullptr;
        const auto cleanup=qScopeGuard([&]{qDeleteAll(targets);delete retained;delete reader;});
        for(int i=0;i<24;++i){auto *t=new ReadingTargets;t->setReader(reader);t->setPage(0);t->setActive(true);targets.append(t);}
        retained=targets.takeLast();QTRY_VERIFY(retained->statistics().value("queuedPages").toInt()>0);const auto count=retained->statistics();QVERIFY(count.value("queuedPages").toInt()<=count.value("queueLimit").toInt());QVERIFY(count.value("queuedPages").toInt()>0);
        QTRY_VERIFY(source->indexStatistics().value("rasterDeferrals").toULongLong()>0);
        qDeleteAll(targets);targets.clear();
        delete reader;reader=nullptr;QVERIFY(!retained->reader());QVERIFY(!retained->busy());QCOMPARE(retained->targetCount(),0);
        QTRY_COMPARE_WITH_TIMEOUT(retained->statistics().value("queuedPages").toInt(),0,10000);QVERIFY(source->indexStatistics().value("cancelledQueries").toULongLong()>0);held.release();
        ReaderController replacement;replacement.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));QTRY_VERIFY(replacement.pageCount()==1 && !replacement.loading() && !replacement.pendingCommands());
        retained->setReader(&replacement);QTRY_VERIFY_WITH_TIMEOUT(!retained->busy(),10000);QVERIFY(retained->error().isEmpty());QCOMPARE(retained->targetCount(),0);delete retained;retained=nullptr;
    }

void ReaderChecks::readingTargetsInvalidateOnSameUrlReopenAndWorkingRevision() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("reopen.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/narrative-citation.pdf",path));
        ReaderController reader;reader.openFile(QUrl::fromLocalFile(path));QTRY_VERIFY(reader.pageCount()==2 && !reader.loading() && !reader.pendingCommands());
        ReadingTargets targets;targets.setReader(&reader);targets.setPage(0);targets.setActive(true);QTRY_VERIFY_WITH_TIMEOUT(!targets.busy(),15000);QVERIFY(targets.targetCount()>0);
        const auto first=targets.revision();reader.submit("page_stage",{{"operation",QVariantMap{{"Rotate",QVariantMap{{"pages",QVariantList{0}},{"quarter_turns",1}}}}}});QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,15000);
        QVERIFY2(reader.error().isEmpty(),qPrintable(reader.error()));QTRY_VERIFY_WITH_TIMEOUT(!targets.busy(),15000);QVERIFY(targets.revision()>first);
        reader.submit("document_discard");QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,15000);QTRY_VERIFY_WITH_TIMEOUT(!targets.busy(),15000);
        const auto previous=reader.renderSource();reader.openFile(QUrl::fromLocalFile(path));QCOMPARE(targets.targetCount(),0);QTRY_VERIFY(reader.pageCount()==2 && !reader.loading() && !reader.pendingCommands());
        QTRY_VERIFY_WITH_TIMEOUT(!targets.busy(),15000);QVERIFY(reader.renderSource()!=previous);QVERIFY(targets.error().isEmpty());QVERIFY(targets.targetCount()>0);
    }

void ReaderChecks::readerCursorUsesCachedTargetsAndExcludesArmedToolsAndPaperGaps() {
        QTest::failOnWarning(QRegularExpression(QStringLiteral(".*(TypeError:|Binding loop|ReferenceError:).*")));
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("cursor.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/narrative-citation.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;window->resize(1200,900);window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);
        view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==2 && !reader->loading() && !reader->pendingCommands());QVERIFY(settleReaderViewport(window));
        reader->submit("page_targets",{{"page",0}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        const auto citations=reader->data().value("page_targets").toMap().value("citations").toList();QVERIFY(!citations.isEmpty());const auto r=citations.first().toMap();
        const QRectF box(r.value("x_pt").toDouble(),r.value("y_pt").toDouble(),r.value("width_pt").toDouble(),r.value("height_pt").toDouble());QVERIFY(!box.isEmpty());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,0),Q_ARG(QVariant,qMax(0.0,box.y()-80))));QVERIFY(settleReaderViewport(window));
        auto *sheet=qobject_cast<PageItem *>(visualItem(window->contentItem(),"pdfPage0"));QVERIFY(sheet);auto *pointer=visualItem(sheet->parentItem(),"pdfPointer");QVERIFY(pointer);
        auto *targets=pointer->parentItem()->findChild<ReadingTargets *>("readingTargets0");QVERIFY(targets);QTRY_VERIFY_WITH_TIMEOUT(!targets->busy() && targets->targetCount()>0,15000);
        const auto z=readerSurfaceForTest(window)->property("zoom").toDouble();const auto point=[&](double extra=0){return pointer->mapToScene(QPointF(box.center().x()*z,(box.center().y()+extra)*z)).toPoint();};
        QTest::mouseMove(window,point());QTRY_COMPARE(pointer->property("cursorShape").toInt(),int(Qt::PointingHandCursor));QTRY_COMPARE(window->cursor().shape(),Qt::PointingHandCursor);
        const auto stats=reader->renderSource()->indexStatistics(),requests=targets->statistics();
        QTest::mouseMove(window,point()+QPoint(2,0));QTest::qWait(30);QCOMPARE(reader->renderSource()->indexStatistics(),stats);QCOMPARE(targets->statistics(),requests);QVERIFY(!view.workspace.preview()->visible());
        for(const auto &tool:{QString("ink"),QString("highlight")}){readerSurfaceForTest(window)->setProperty("annotationTool",tool);QTRY_VERIFY(pointer->property("cursorShape").toInt()!=int(Qt::PointingHandCursor));readerSurfaceForTest(window)->setProperty("annotationTool","select");QTRY_COMPARE(pointer->property("cursorShape").toInt(),int(Qt::PointingHandCursor));}
        readerSurfaceForTest(window)->setProperty("regionSelecting",true);QTRY_COMPARE(pointer->property("cursorShape").toInt(),int(Qt::CrossCursor));readerSurfaceForTest(window)->setProperty("regionSelecting",false);
        readerSurfaceForTest(window)->setProperty("secondaryRow","edit");QTRY_VERIFY(pointer->property("cursorShape").toInt()!=int(Qt::PointingHandCursor));readerSurfaceForTest(window)->setProperty("secondaryRow","");
        readerSurfaceForTest(window)->setProperty("secondaryRow","fill");readerSurfaceForTest(window)->setProperty("fillTool","check");QTRY_COMPARE(pointer->property("cursorShape").toInt(),int(Qt::CrossCursor));readerSurfaceForTest(window)->setProperty("fillTool","");readerSurfaceForTest(window)->setProperty("secondaryRow","");
        const double split=qMax(1.0,box.top()-20);QVERIFY(sheet->configurePaper(reader->pages().first().toMap().value("height").toDouble(),split,80));
        const auto gap=pointer->mapToScene(QPointF(box.center().x()*z,(split+40)*z)).toPoint();QTest::mouseMove(window,gap);QTRY_VERIFY(pointer->property("cursorShape").toInt()!=int(Qt::PointingHandCursor));
        QTest::mouseMove(window,point(80));QTRY_COMPARE(pointer->property("cursorShape").toInt(),int(Qt::PointingHandCursor));sheet->clearPaperGeometry();
        QVERIFY(QQmlProperty::write(targets,"active",false));QTest::mouseMove(window,point());QTRY_VERIFY(pointer->property("cursorShape").toInt()!=int(Qt::PointingHandCursor));
        targets->setActive(true);QTRY_COMPARE_WITH_TIMEOUT(pointer->property("cursorShape").toInt(),int(Qt::PointingHandCursor),15000);
        const auto before=targets->statistics();QTest::qWait(100);QCOMPARE(targets->statistics(),before);QVERIFY(!view.workspace.preview()->visible());QCOMPARE(reader->pendingCommands(),0);
    }

void ReaderChecks::passivePointingHandsKeepReadingControlsEnabledAndKeyboardOperable_data() {
        QTest::addColumn<QString>("kind");
        for(const auto &kind:{QString("primary"),QString("translation-toggle"),QString("translation-disclosure"),QString("translation-cancel")})QTest::newRow(qPrintable(kind))<<kind;
    }

void ReaderChecks::passivePointingHandsKeepReadingControlsEnabledAndKeyboardOperable() {
        QFETCH(QString,kind);NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);
        const bool primary=kind=="primary";QQmlComponent component(&view.engine,QUrl(primary?"qrc:/qml/ReadingPrimaryButton.qml":"qrc:/qml/TranslationChip.qml"));
        QScopedPointer<QObject> object(component.createWithInitialProperties({{"app",QVariant::fromValue(readerSurfaceForTest(window))}}));QVERIFY2(object,qPrintable(component.errorString()));
        auto *host=qobject_cast<QQuickItem *>(object.data());QVERIFY(host);host->setParentItem(window->contentItem());host->setPosition({80,250});host->setZ(1000);
        QQuickItem *button=host;QByteArray signal="clicked()";
        if(primary){host->setWidth(140);host->setHeight(32);host->setProperty("text","A native primary action");}
        else {
            if(kind=="translation-cancel"){host->setProperty("phase","translating");button=visualItem(host,"translationCancel");signal="cancelRequested()";}
            else if(kind=="translation-disclosure"){host->setProperty("clipped",true);button=visualItem(host,"translationDisclosure");signal="disclosureRequested()";}
            else{button=visualItem(host,"translationPrimary");signal="toggleRequested()";}
        }
        QVERIFY(button && button->isVisible() && button->isEnabled());const auto point=button->mapToScene(button->boundingRect().center()).toPoint();QSignalSpy clicks(object.data(),QByteArray("2")+signal);QVERIFY(clicks.isValid());
        QTest::mouseMove(window,QPoint(5,5));QTest::mouseMove(window,point);QTRY_COMPARE(window->cursor().shape(),Qt::PointingHandCursor);
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,point);QCOMPARE(clicks.count(),1);
        button->setEnabled(false);QTRY_COMPARE(window->cursor().shape(),Qt::ArrowCursor);QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,point);QCOMPARE(clicks.count(),1);
        button->setEnabled(true);QTest::mouseMove(window,QPoint(5,5));QTest::mouseMove(window,point);QTRY_COMPARE(window->cursor().shape(),Qt::PointingHandCursor);
        button->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(window,Qt::Key_Space);QCOMPARE(clicks.count(),2);QTest::mouseMove(window,QPoint(5,5));QTRY_COMPARE(window->cursor().shape(),Qt::ArrowCursor);
    }

void ReaderChecks::commonToolbarButtonsUseAnEnabledOnlyPointingHandWithoutConsumingClicks() {
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);
        auto *button=visualItem(window->contentItem(),"openPdfTabButton");QVERIFY(button);const auto center=button->mapToScene(QPointF(button->width()/2,button->height()/2)).toPoint();
        QTest::mouseMove(window,QPoint(5,5));QTest::mouseMove(window,center);QTRY_VERIFY(button->property("hovered").toBool());QTRY_COMPARE(window->cursor().shape(),Qt::PointingHandCursor);
        QSignalSpy clicks(button,SIGNAL(clicked()));QVERIFY(clicks.isValid());QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,center);QCOMPARE(clicks.count(),1);
        button->setEnabled(false);QTRY_COMPARE(window->cursor().shape(),Qt::ArrowCursor);QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,center);QCOMPARE(clicks.count(),1);
        button->setEnabled(true);QTest::mouseMove(window,QPoint(5,5));QTest::mouseMove(window,center);QTRY_COMPARE(window->cursor().shape(),Qt::PointingHandCursor);
        QTest::mouseMove(window,QPoint(5,5));QTRY_COMPARE(window->cursor().shape(),Qt::ArrowCursor);
    }

void ReaderChecks::noteBadgesFollowTheReaderCanvasPointer_data() {
        QTest::addColumn<QString>("fixture");
        QTest::addColumn<int>("pages");
        QTest::addColumn<QString>("badgeName");
        QTest::newRow("sticky") << QString("annotated-notes.pdf") << 1 << QString();
        QTest::newRow("inline") << QString("annotated-replies.pdf") << 2
                                 << QString("inlineNoteBadge_nm:parent-highlight");
    }

void ReaderChecks::noteBadgesFollowTheReaderCanvasPointer() {
        QFETCH(QString, fixture);
        QFETCH(int, pages);
        QFETCH(QString, badgeName);
        QTemporaryDir scratch;
        QVERIFY(scratch.isValid());
        const auto path = scratch.filePath(fixture);
        QVERIFY(QFile::copy(root + "/tests/fixtures/" + fixture, path));
        NativeCorpus::Viewer view;
        auto *window = view.window;
        QVERIFY(window);
        window->resize(1200, 820);
        window->requestActivate();
        QTRY_COMPARE(QGuiApplication::focusWindow(), window);
        view.workspace.openFile(QUrl::fromLocalFile(path));
        auto *reader = view.workspace.activeReader();
        QTRY_VERIFY(!reader->loading() && reader->pageCount() == pages && !reader->pendingCommands());
        QVERIFY(settleReaderViewport(window));
        if (badgeName.isEmpty()) {
            const auto records = readerSurfaceForTest(window)->property("annotations").value<QJSValue>().toVariant().toList();
            const auto sticky = std::find_if(records.cbegin(), records.cend(), [](const QVariant &value) {
                const auto mark = value.toMap();
                return mark.value("kind") == "stickyNote" && mark.value("visible").toBool();
            });
            QVERIFY(sticky != records.cend());
            badgeName = "foldedNoteBadge_" + sticky->toMap().value("id").toString();
            // This is a hover check, independent of a previously restored offset.
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,sticky->toMap().value("page")),
                    Q_ARG(QVariant,sticky->toMap().value("rect").toMap().value("y"))));
            QVERIFY(settleReaderViewport(window));
        }
        QQuickItem *badge = nullptr;
        // The sidebar can contain the same owned note in a hidden thumbnail.
        // Hover input belongs to the full-size reader, never that duplicate.
        auto *canvas=visualItem(window->contentItem(),"documentCanvas");QVERIFY(canvas);
        const auto visibleBadge=[&](auto &&find,QQuickItem *item)->QQuickItem * {
            if(item->objectName()==badgeName && item->isVisible())return item;
            for(auto *child:item->childItems())if(auto *found=find(find,child))return found;
            return nullptr;
        };
        QTRY_VERIFY2((badge=visibleBadge(visibleBadge,canvas)),qPrintable(QString("Missing visible reader badge %1, zoom %2, page %3")
            .arg(badgeName).arg(readerSurfaceForTest(window)->property("zoom").toDouble()).arg(readerSurfaceForTest(window)->property("currentPage").toInt())));
        const auto center = badge->mapToScene(QPointF(badge->width() / 2, badge->height() / 2)).toPoint();
        QVERIFY(QRect(QPoint(), window->size()).contains(center));
        QTest::mouseMove(window, QPoint(5, 5));
        QTRY_VERIFY(!badge->property("hovered").toBool());
        QTest::mouseMove(window, center);
        QTRY_VERIFY_WITH_TIMEOUT(badge->property("hovered").toBool(), 2000);
        QTRY_COMPARE(window->cursor().shape(),Qt::PointingHandCursor);
        QTest::mouseMove(window, QPoint(5, 5));
        QTRY_VERIFY(!badge->property("hovered").toBool());
        const QVariant selection = readerSurfaceForTest(window)->property("selectedAnnotation");
        QVERIFY(selection.isNull() || selection.value<QJSValue>().isNull());
    }

void ReaderChecks::inlineCommentsReuseFullLineAnchorsWithoutAdoptingOrMovingPdfBytes() {
        QTest::failOnWarning(QRegularExpression(QStringLiteral(".*(TypeError:|Binding loop|ReferenceError:).*")));
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/inline-comments.pdf";
        QVERIFY(QFile::copy(root+"/tests/fixtures/annotated-replies.pdf",path));QFile pdf(path);QVERIFY(pdf.open(QIODevice::ReadOnly));const auto original=pdf.readAll();pdf.close();
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_VERIFY(reader->pageCount()==2 && !reader->loading());QVERIFY(settleReaderViewport(window));reader->requestText(0);
        const auto markers=[&]{return readerSurfaceForTest(window)->property("noteMarkerLayouts").value<QJSValue>().toVariant().toMap().value("0").toMap().value("markers").toList();};
        const auto marker=[&](const QString &id){for(const auto &m:markers())if(m.toMap().value("id").toString()==id)return m.toMap().value("rect").toMap();return QVariantMap{};};
        QTRY_VERIFY_WITH_TIMEOUT(!marker("nm:parent-highlight").isEmpty(),10000);const auto before=marker("nm:parent-highlight");
        QCOMPARE(before.value("width").toDouble(),24.0);QVERIFY(visualItem(window->contentItem(),"inlineNoteBadge_nm:parent-highlight"));
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        auto *sheet=qobject_cast<PageItem *>(visualItem(window->contentItem(),"pdfPage0"));QVERIFY(sheet);
        QTRY_VERIFY_WITH_TIMEOUT(sheet->refined() && sheet->texturesReady(),10000);
        // Native mapping can still settle the first viewport and thumbnail demand.
        // Fence that work, then count only this reader, not other provider instances.
        QTest::qWait(250);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingRasters(),0,10000);
        QTRY_VERIFY_WITH_TIMEOUT(sheet->refined() && sheet->texturesReady(),10000);
        const auto jobs=reader->completedRasters();const auto globalJobs=RasterJobs::statistics().value("completed");
        const double x=before.value("x").toDouble()+12,y=before.value("y").toDouble()+12;
        QVariant hit;QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"annotationAt",Q_RETURN_ARG(QVariant,hit),Q_ARG(QVariant,0),Q_ARG(QVariant,x),Q_ARG(QVariant,y),Q_ARG(QVariant,false)));QCOMPARE(hit.toMap().value("id").toString(),QString("nm:parent-highlight"));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"pageClicked",Q_ARG(QVariant,0),Q_ARG(QVariant,x),Q_ARG(QVariant,y),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));
        auto *paper=window->findChild<QObject *>("annotationNotePaperController");auto *body=window->findChild<QQuickItem *>("annotationNoteBody");QVERIFY(paper && body);
        QTRY_VERIFY(body->isVisible());QVERIFY(body->property("readOnly").toBool());QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(reader->data().value("marks").toMap().value("annotations").toList().isEmpty());QTest::qWait(80);qInfo()<<"Note read raster counters"<<jobs<<reader->completedRasters()<<"global"<<globalJobs<<RasterJobs::statistics().value("completed");QCOMPARE(reader->completedRasters(),jobs);
        const auto anchor=paper->property("anchor").toRectF();QVERIFY(qAbs(anchor.width()-24*readerSurfaceForTest(window)->property("zoom").toDouble())<.01);
        const auto openShot=qEnvironmentVariable("LYRA_READER_INLINE_NOTE_OPEN_SNAPSHOT");if(!openShot.isEmpty())QVERIFY(window->grabWindow().save(openShot));
        QVERIFY(QMetaObject::invokeMethod(paper,"close"));
        auto *layer=readerSurfaceForTest(window)->property("noteMarkerLayouts").value<QJSValue>().toVariant().toMap().value("0").toMap().value("layer").value<QObject *>();QVERIFY(layer);
        QVERIFY(QQmlProperty::write(layer,"page",1));QVERIFY(markers().isEmpty());
        QVERIFY(QQmlProperty::write(layer,"page",0));QTRY_VERIFY_WITH_TIMEOUT(!marker("nm:parent-highlight").isEmpty(),10000);
        reader->submit("file_adopt",{{"id","nm:parent-highlight"}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        const auto owned=reader->data().value("marks").toMap().value("annotations").toList().first().toMap();const auto id=owned.value("id").toString();
        QTRY_VERIFY_WITH_TIMEOUT(!marker(id).isEmpty(),10000);QCOMPARE(marker(id),before);
        QVERIFY(pdf.open(QIODevice::ReadOnly));QCOMPARE(pdf.readAll(),original);
        const auto shot=qEnvironmentVariable("LYRA_READER_INLINE_NOTES_SNAPSHOT");if(!shot.isEmpty())QVERIFY(window->grabWindow().save(shot));
    }

void ReaderChecks::noteReadingDoesNotWriteAndInlineEditorsKeepTheirOwnText() {
        QTest::failOnWarning(QRegularExpression(QStringLiteral(".*TypeError:.*")));
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/note-paper.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));QFile pdf(path);QVERIFY(pdf.open(QIODevice::ReadOnly));const auto original=pdf.readAll();pdf.close();
        QStringList ids;const QStringList texts{"FIRST_NOTE_ISOLATED","SECOND_NOTE_ISOLATED\n"+QString("A long separate note line.\n").repeated(32)};
        {ReaderController setup;setup.openFile(QUrl::fromLocalFile(path));QTRY_VERIFY(setup.pageCount()==1 && !setup.loading() && !setup.pendingCommands());for(int i=0;i<2;++i){setup.submit("mark_create",{{"entry",QVariantMap{{"kind","stickyNote"},{"page",0},{"version",1},{"rect",QVariantMap{{"x",70+i*120},{"y",80+i*60},{"width",22},{"height",22}}},{"fontSize",14},{"color","#88611Bff"},{"note",texts[i]}}}});QTRY_COMPARE_WITH_TIMEOUT(setup.pendingCommands(),0,10000);}for(const auto &v:setup.data().value("marks").toMap().value("annotations").toList())ids.append(v.toMap().value("id").toString());}QCOMPARE(ids.size(),2);
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;if(qEnvironmentVariableIsSet("LYRA_READER_NOTE_PAPER_DARK_NARROW")){readerSurfaceForTest(window)->setProperty("appearance","dark");window->resize(700,600);}view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());QVERIFY(settleReaderViewport(window));
        const auto values=[&]{return reader->data().value("marks").toMap().value("annotations").toList();};const auto initial=values();QString cache;QDirIterator files(qEnvironmentVariable("LYRA_READER_DOCUMENT_CACHE_DIR"),{"annotations.json"},QDir::Files,QDirIterator::Subdirectories);while(files.hasNext()){const auto candidate=files.next();QFile f(candidate);if(f.open(QIODevice::ReadOnly) && f.readAll().contains(ids[0].toUtf8())){cache=candidate;break;}}QVERIFY(!cache.isEmpty());QFile f(cache);QVERIFY(f.open(QIODevice::ReadOnly));const auto cached=f.readAll();f.close();
        auto *body=window->findChild<QQuickItem *>("annotationNoteBody"),*panel=window->findChild<QQuickItem *>("annotationNotePaper");auto *editing=window->findChild<QObject *>("placedTextEditing");auto *scroll=window->findChild<QQuickItem *>("annotationNoteScroll"),*bar=window->findChild<QQuickItem *>("annotationNoteScrollBar");QVERIFY(body && panel && editing && scroll && bar);QSignalSpy commands(reader,&ReaderController::commandFinished);
        for(int index:{0,1,0,1}){QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"selectAnnotation",Q_ARG(QVariant,initial[index]),Q_ARG(QVariant,true)));QTRY_VERIFY_WITH_TIMEOUT(panel->isVisible(),10000);QTRY_COMPARE(body->property("text").toString(),texts[index]);QVERIFY(body->property("readOnly").toBool());QVERIFY(!editing->property("active").toBool());}
        QTRY_VERIFY(qAbs(bar->height()-scroll->height())<1);QTRY_VERIFY(qAbs(bar->x()+bar->width()-scroll->width())<1);
        QCOMPARE(values(),initial);QVERIFY(f.open(QIODevice::ReadOnly));QCOMPARE(f.readAll(),cached);f.close();for(const auto &row:commands)QVERIFY2(!row[1].toString().startsWith("mark_") && row[1].toString()!="file_adopt",qPrintable(row[1].toString()));
        auto *close=window->findChild<QQuickItem *>("closeReadingNote"),*cancel=window->findChild<QQuickItem *>("cancelReadingNote"),*done=window->findChild<QQuickItem *>("doneReadingNote");QVERIFY(close && cancel && done);QVERIFY(!window->findChild<QObject *>("editReadingNote"));QVERIFY(close->isVisible());QVERIFY(!cancel->isVisible() && !done->isVisible());QCOMPARE(qvariant_cast<QFont>(body->property("font")).pixelSize(),13);
        // Native read-only cursor movement scrolls the note paper, not the PDF.
        const auto pageY=readerSurfaceForTest(window)->property("pageList").value<QQuickItem *>();QVERIFY(pageY);const auto originalY=pageY->property("contentY").toDouble();
        body->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(window,Qt::Key_End,Qt::ControlModifier);QTRY_COMPARE(body->property("cursorPosition").toInt(),texts[1].size());
        auto *noteViewport=scroll->property("contentItem").value<QQuickItem *>();QVERIFY(noteViewport);
        const auto caretVisible=[&]{const auto r=body->mapRectToItem(noteViewport,body->property("cursorRectangle").toRectF());return r.top()>=-1 && r.bottom()<=noteViewport->height()+1;};
        QTRY_VERIFY(caretVisible());QVERIFY(noteViewport->property("contentY").toDouble()>0);QCOMPARE(pageY->property("contentY").toDouble(),originalY);
        QTest::keyClick(window,Qt::Key_Home,Qt::ControlModifier);QTRY_COMPARE(body->property("cursorPosition").toInt(),0);QTRY_VERIFY(caretVisible());QCOMPARE(pageY->property("contentY").toDouble(),originalY);
        // The reading paper has only a corner Close. Editing exposes bottom actions,
        // and both actions return focus to the same unchanged reading body.
        body->forceActiveFocus();QTest::keyClick(window,Qt::Key_Return);QTRY_VERIFY_WITH_TIMEOUT(!body->property("readOnly").toBool() && body->hasActiveFocus(),10000);QVERIFY(cancel->isVisible() && done->isVisible() && !close->isVisible());QVERIFY(done->mapToItem(panel,QPointF()).y()>body->mapToItem(panel,QPointF()).y()+80);QVERIFY(cancel->mapToItem(panel,QPointF()).y()+cancel->height()<=panel->height()+.1);
        const auto editSnapshot=qEnvironmentVariable("LYRA_READER_NOTE_EDIT_SNAPSHOT");if(!editSnapshot.isEmpty())QVERIFY(window->grabWindow().save(editSnapshot));
        QTest::keyClick(window,Qt::Key_End,Qt::ControlModifier);for(const char typed:QByteArray(" BOTTOM_CANCEL"))QTest::keyClick(window,typed);QTest::qWait(650);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(QMetaObject::invokeMethod(cancel,"clicked"));QTRY_VERIFY_WITH_TIMEOUT(!editing->property("active").toBool() && body->property("readOnly").toBool() && body->hasActiveFocus(),10000);QCOMPARE(values(),initial);QVERIFY(close->isVisible());
        QTest::keyClick(window,Qt::Key_F2);QTRY_VERIFY_WITH_TIMEOUT(!body->property("readOnly").toBool() && body->hasActiveFocus(),10000);QTest::keyClick(window,Qt::Key_End,Qt::ControlModifier);for(const char typed:QByteArray(" BOTTOM_DONE"))QTest::keyClick(window,typed);QVERIFY(QMetaObject::invokeMethod(done,"clicked"));QTRY_VERIFY_WITH_TIMEOUT(!editing->property("active").toBool() && !reader->pendingCommands() && body->hasActiveFocus(),10000);QCOMPARE(values()[1].toMap().value("note").toString(),texts[1]+" BOTTOM_DONE");reader->submit("marks_undo");QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QCOMPARE(values(),initial);

        // The actual sidebar row reopens the first note in read mode without adopting it.
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showSidebar",Q_ARG(QVariant,"annotations")));QTRY_VERIFY_WITH_TIMEOUT(visualItem(window->contentItem(),"annotationThreadRow_"+ids[0]),10000);auto *row=visualItem(window->contentItem(),"annotationThreadRow_"+ids[0]);QVERIFY(row);QVERIFY(QMetaObject::invokeMethod(row,"clicked"));QTRY_COMPARE(body->property("text").toString(),texts[0]);QVERIFY(body->property("readOnly").toBool());QTRY_VERIFY_WITH_TIMEOUT(panel->isVisible(),10000);
        QCOMPARE(panel->width(),280.0);QCOMPARE(panel->height(),220.0);
        QVERIFY2(visualItem(window->contentItem(),"foldedNoteBadge_"+ids[0]),"Sticky notes use the shared folded-paper artwork");
        QTest::qWait(40);QTest::mouseMove(window,body->mapToScene(QPointF(12,12)).toPoint(),20);QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,body->mapToScene(QPointF(12,12)).toPoint());QTRY_VERIFY_WITH_TIMEOUT(!body->property("readOnly").toBool() && body->hasActiveFocus(),10000);QCOMPARE(body->property("text").toString(),texts[0]);QTest::keyClick(window,Qt::Key_End,Qt::ControlModifier);for(const char typed:QByteArray(" first-edit"))QTest::keyClick(window,typed);QTest::qWait(650);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);for(const char typed:QByteArray(" second-edit"))QTest::keyClick(window,typed);QTest::qWait(650);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QTest::keyClick(window,Qt::Key_Return,Qt::ControlModifier);QTRY_VERIFY_WITH_TIMEOUT(!editing->property("active").toBool(),10000);QCOMPARE(values()[0].toMap().value("note").toString(),texts[0]+" first-edit second-edit");QCOMPARE(values()[1],initial[1]);
        reader->submit("marks_undo");QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QCOMPARE(values(),initial);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"selectAnnotation",Q_ARG(QVariant,initial[1]),Q_ARG(QVariant,true)));body->forceActiveFocus();QTest::keyClick(window,Qt::Key_F2);QTRY_VERIFY_WITH_TIMEOUT(!body->property("readOnly").toBool() && body->hasActiveFocus(),10000);QTest::keyClick(window,Qt::Key_End,Qt::ControlModifier);for(const char typed:QByteArray(" CANCELLED_NOTE_DRAFT"))QTest::keyClick(window,typed);QTest::qWait(650);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QTest::keyClick(window,Qt::Key_Escape);QTRY_VERIFY_WITH_TIMEOUT(!editing->property("active").toBool(),10000);QCOMPARE(values(),initial);QCOMPARE(body->property("text").toString(),texts[1]);
        const auto font=body->property("font");QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"changeZoom",Q_ARG(QVariant,1.6),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));QCOMPARE(body->property("font"),font);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"selectAnnotation",Q_ARG(QVariant,initial[0]),Q_ARG(QVariant,true)));QTRY_COMPARE(body->property("text").toString(),texts[0]);body->forceActiveFocus();QTest::keyClick(window,Qt::Key_Return);QTRY_VERIFY_WITH_TIMEOUT(!body->property("readOnly").toBool(),10000);QTest::keyClick(window,Qt::Key_End,Qt::ControlModifier);for(const char typed:QByteArray(" SWITCHED_DRAFT"))QTest::keyClick(window,typed);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"selectAnnotation",Q_ARG(QVariant,initial[1]),Q_ARG(QVariant,true)));QTRY_VERIFY_WITH_TIMEOUT(body->property("readOnly").toBool() && body->property("text").toString()==texts[1],10000);QCOMPARE(values()[0].toMap().value("note").toString(),texts[0]+" SWITCHED_DRAFT");QCOMPARE(values()[1],initial[1]);
        const auto screenshot=qEnvironmentVariable("LYRA_READER_NOTE_PAPER_SNAPSHOT");if(!screenshot.isEmpty())QVERIFY(window->grabWindow().save(screenshot));QVERIFY(pdf.open(QIODevice::ReadOnly));QCOMPARE(pdf.readAll(),original);
    }

void ReaderChecks::fileNoteReadingOnlyAdoptsOnAnExplicitBodyEditAndSavesItsContents_data() {QTest::addColumn<QString>("theme");QTest::newRow("light")<<QString("light");QTest::newRow("dark")<<QString("dark");}

void ReaderChecks::fileNoteReadingOnlyAdoptsOnAnExplicitBodyEditAndSavesItsContents() {
        QFETCH(QString,theme);
        QTest::failOnWarning(QRegularExpression(QStringLiteral(".*TypeError:.*")));
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/file-note.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/annotated-notes.pdf",path));QFile file(path);QVERIFY(file.open(QIODevice::ReadOnly));const auto original=file.readAll();file.close();NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;readerSurfaceForTest(window)->setProperty("appearance",theme);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());QVERIFY(settleReaderViewport(window));
        const auto all=readerSurfaceForTest(window)->property("annotations").value<QJSValue>().toVariant().toList();QVariantMap note;for(const auto &v:all)if(v.toMap().value("kind")=="stickyNote"){note=v.toMap();break;}QVERIFY(!note.isEmpty());QVERIFY(note.value("foreign").toBool());const auto fileId=note.value("id").toString();auto *body=window->findChild<QQuickItem *>("annotationNoteBody");auto *editing=window->findChild<QObject *>("placedTextEditing");QVERIFY(body && editing);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"selectAnnotation",Q_ARG(QVariant,note),Q_ARG(QVariant,true)));QTRY_VERIFY_WITH_TIMEOUT(body->isVisible(),10000);QCOMPARE(body->property("text").toString(),note.value("note").toString());QVERIFY(body->property("readOnly").toBool());QVERIFY(!reader->hasUnsavedChanges());QCOMPARE(reader->data().value("marks").toMap().value("annotations").toList().size(),0);QVERIFY(!editing->property("active").toBool());
        QVERIFY2(body->property("selectByKeyboard").toBool(),"Read-only annotation notes must support native keyboard selection without adopting the source mark");
        const auto savedBody=body->property("text").toString();QSignalSpy readingCommands(reader,&ReaderController::commandFinished);
        window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);body->forceActiveFocus(Qt::TabFocusReason);
        QTest::keyClick(window,Qt::Key_End,Qt::ControlModifier);QTRY_COMPARE(body->property("cursorPosition").toInt(),savedBody.size());
        QTest::keyClick(window,Qt::Key_Home,Qt::ControlModifier|Qt::ShiftModifier);QCOMPARE(body->property("selectedText").toString(),savedBody);
        QTest::keyClick(window,Qt::Key_C,Qt::ControlModifier);QCOMPARE(QGuiApplication::clipboard()->text(),savedBody);
        QTest::keyClick(window,Qt::Key_X);QCOMPARE(body->property("text").toString(),savedBody);QVERIFY(!editing->property("active").toBool());QVERIFY(!reader->hasUnsavedChanges());
        QCOMPARE(reader->data().value("marks").toMap().value("annotations").toList().size(),0);
        for(const auto &command:readingCommands)QVERIFY(command[1].toString()!="file_adopt" && !command[1].toString().startsWith("mark_"));
        QTest::keyClick(window,Qt::Key_Escape);QTRY_VERIFY(!body->isVisible());QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"selectAnnotation",Q_ARG(QVariant,note),Q_ARG(QVariant,true)));QTRY_VERIFY(body->isVisible());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showAnnotationProperties"));auto *propertiesText=window->findChild<QQuickItem *>("annotationNoteText");QVERIFY(propertiesText);QTRY_VERIFY(propertiesText->isVisible());verifyReadOnlyKeyboard(window,propertiesText);QVERIFY(!QTest::currentTestFailed());QVERIFY(!reader->hasUnsavedChanges());QTest::keyClick(window,Qt::Key_Escape);QTRY_VERIFY(!propertiesText->isVisible());
        QTest::qWait(40);QTest::mouseMove(window,body->mapToScene(QPointF(12,12)).toPoint(),20);QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,body->mapToScene(QPointF(12,12)).toPoint());QTRY_VERIFY_WITH_TIMEOUT(!body->property("readOnly").toBool() && body->hasActiveFocus(),10000);const auto adopted=reader->data().value("marks").toMap().value("annotations").toList();QCOMPARE(adopted.size(),1);QCOMPARE(adopted.first().toMap().value("fileIdentity").toString(),fileId);QTest::keyClick(window,Qt::Key_A,Qt::ControlModifier);for(const char typed:QByteArray("SAVED_NOTE_AFTER_EXPLICIT_EDIT"))QTest::keyClick(window,typed);QTest::keyClick(window,Qt::Key_Return,Qt::ControlModifier);QTRY_VERIFY_WITH_TIMEOUT(!editing->property("active").toBool() && !reader->pendingCommands(),10000);QVERIFY(file.open(QIODevice::ReadOnly));QCOMPARE(file.readAll(),original);file.close();
        QVERIFY(reader->latestBackupUrl().isEmpty());
        reader->submit("document_save");QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));QVERIFY(!reader->hasUnsavedChanges());bool found=false;for(const auto &v:reader->data().value("marks").toMap().value("file_annotations").toList())if(v.toMap().value("contents").toString()=="SAVED_NOTE_AFTER_EXPLICIT_EDIT")found=true;QVERIFY(found);
        QFile backup(reader->latestBackupUrl().toLocalFile());QVERIFY(backup.open(QIODevice::ReadOnly));
        QCOMPARE(backup.readAll(),original);
    }

void ReaderChecks::newNotesMarkupAndRotatedVirtualPagesKeepOneAnchoredPaper() {
        QTest::failOnWarning(QRegularExpression(QStringLiteral(".*TypeError:.*")));
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/note-pages.pdf";
        {QPdfWriter writer(path);writer.setResolution(72);QPainter paint(&writer);for(int page=0;page<9;++page){if(page)QVERIFY(writer.newPage());paint.drawText(QPointF(60,80),QString("Public note page %1 with text for markup.").arg(page+1));}QVERIFY(paint.end());}
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==9 && !reader->loading() && !reader->pendingCommands());QVERIFY(settleReaderViewport(window));auto *body=window->findChild<QQuickItem *>("annotationNoteBody"),*panel=window->findChild<QQuickItem *>("annotationNotePaper");auto *editing=window->findChild<QObject *>("placedTextEditing");QVERIFY(body && panel && editing);
        const auto clickPage=[&]{readerSurfaceForTest(window)->setProperty("secondaryRow","annotate");readerSurfaceForTest(window)->setProperty("annotationTool","stickyNote");return QMetaObject::invokeMethod(readerSurfaceForTest(window),"pageClicked",Q_ARG(QVariant,0),Q_ARG(QVariant,80.0),Q_ARG(QVariant,110.0),Q_ARG(QVariant,0),Q_ARG(QVariant,0));};
        QVERIFY(clickPage());QTRY_VERIFY_WITH_TIMEOUT(panel->isVisible() && !body->property("readOnly").toBool() && body->hasActiveFocus(),10000);for(const char typed:QByteArray("CANCEL_NEW_NOTE"))QTest::keyClick(window,typed);QTest::qWait(650);QTest::keyClick(window,Qt::Key_Escape);QTRY_VERIFY_WITH_TIMEOUT(!editing->property("active").toBool() && !reader->pendingCommands(),10000);QVERIFY(reader->data().value("marks").toMap().value("annotations").toList().isEmpty());QVERIFY(!panel->isVisible());
        QVERIFY(clickPage());QTRY_VERIFY_WITH_TIMEOUT(!body->property("readOnly").toBool() && body->hasActiveFocus(),10000);for(const char typed:QByteArray("STICKY_KEPT_FOR_ROTATIONS"))QTest::keyClick(window,typed);QTest::keyClick(window,Qt::Key_Return,Qt::ControlModifier);QTRY_VERIFY_WITH_TIMEOUT(!editing->property("active").toBool() && !reader->pendingCommands(),10000);
        reader->submit("mark_create",{{"entry",QVariantMap{{"kind","highlight"},{"page",0},{"start",0},{"end",4},{"color","#E8BC5552"},{"note","MARKUP_COMMENT"}}}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVariantMap mark;for(const auto &v:reader->data().value("marks").toMap().value("annotations").toList())if(v.toMap().value("kind")=="highlight")mark=v.toMap();QVERIFY(!mark.isEmpty());QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"selectAnnotation",Q_ARG(QVariant,mark),Q_ARG(QVariant,true)));QTRY_VERIFY(panel->isVisible());QCOMPARE(body->property("text").toString(),QString("MARKUP_COMMENT"));body->forceActiveFocus();QTest::keyClick(window,Qt::Key_F2);QTRY_VERIFY_WITH_TIMEOUT(!body->property("readOnly").toBool() && body->hasActiveFocus(),10000);QTest::keyClick(window,Qt::Key_A,Qt::ControlModifier);for(const char typed:QByteArray("MARKUP_EDITED_WITHOUT_GEOMETRY"))QTest::keyClick(window,typed);QTest::keyClick(window,Qt::Key_Return,Qt::ControlModifier);QTRY_VERIFY_WITH_TIMEOUT(!editing->property("active").toBool() && !reader->pendingCommands(),10000);
        QVariantMap changed;for(const auto &v:reader->data().value("marks").toMap().value("annotations").toList())if(v.toMap().value("id")==mark.value("id"))changed=v.toMap();auto expected=mark;expected["note"]="MARKUP_EDITED_WITHOUT_GEOMETRY";QCOMPARE(changed,expected);
        auto *list=window->findChild<QQuickItem *>("pageList");QVERIFY(list);const auto before=list->property("contentY").toDouble();const auto point=body->mapToScene(QPointF(12,12));QWheelEvent wheel(point,window->mapToGlobal(point),QPoint{},QPoint(0,-120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);QCoreApplication::sendEvent(window,&wheel);QTest::qWait(80);QVERIFY(qAbs(list->property("contentY").toDouble()-before)<.01);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,8),Q_ARG(QVariant,0)));QTRY_VERIFY(!panel->isVisible());QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,0),Q_ARG(QVariant,0)));QTRY_VERIFY_WITH_TIMEOUT(panel->isVisible(),10000);QCOMPARE(body->property("text").toString(),QString("MARKUP_EDITED_WITHOUT_GEOMETRY"));
        QVERIFY(reader->captureAiRegion(0,{{"x",60},{"y",80},{"width",300},{"height",100}},1));QTRY_VERIFY2_WITH_TIMEOUT(reader->aiRegion().contains("image_png"),qPrintable(QJsonDocument::fromVariant(reader->aiRegion()).toJson(QJsonDocument::Compact)),10000);auto *card=window->findChild<QQuickItem *>("aiRegionCard");QVERIFY(card);QVERIFY(QMetaObject::invokeMethod(card,"open"));QTRY_VERIFY_WITH_TIMEOUT(reader->aiRegionPaper().contains("rows") && !reader->aiRegionPaper().value("loading").toBool(),10000);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"selectAnnotation",Q_ARG(QVariant,changed),Q_ARG(QVariant,true)));QTRY_VERIFY(panel->isVisible());QCOMPARE(body->property("text").toString(),QString("MARKUP_EDITED_WITHOUT_GEOMETRY"));QVERIFY(panel->parentItem()->z()>card->z());QVERIFY(QMetaObject::invokeMethod(card,"close"));QTRY_VERIFY_WITH_TIMEOUT(!reader->hasUnsavedReadingNotes() && !reader->pendingCommands(),10000);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setPageLayout",Q_ARG(QVariant,"Facing")));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        // The real restore callback navigates while positionRestoring is still true.
        // A sidebar jump queued during that interval must follow the completed restore.
        {QVariantMap note;for(const auto &v:readerSurfaceForTest(window)->property("annotations").value<QJSValue>().toVariant().toList())if(v.toMap().value("note")=="STICKY_KEPT_FOR_ROTATIONS")note=v.toMap();QVERIFY(!note.isEmpty());readerSurfaceForTest(window)->setProperty("positionRestoring",true);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"selectAnnotation",Q_ARG(QVariant,note),Q_ARG(QVariant,true)));QTest::qWait(25);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,8),Q_ARG(QVariant,0)));readerSurfaceForTest(window)->setProperty("positionRestoring",false);QTRY_COMPARE_WITH_TIMEOUT(readerSurfaceForTest(window)->property("currentPage").toInt(),0,3000);QTRY_VERIFY_WITH_TIMEOUT(panel->isVisible(),3000);
        readerSurfaceForTest(window)->setProperty("positionRestoring",true);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"selectAnnotation",Q_ARG(QVariant,note),Q_ARG(QVariant,true)));QTest::qWait(25);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,8),Q_ARG(QVariant,0)));readerSurfaceForTest(window)->setProperty("positionRestoring",false);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,7),Q_ARG(QVariant,0)));QTRY_VERIFY_WITH_TIMEOUT(!window->findChild<QObject *>("annotationNotePaperController")->property("revealPending").toBool(),3000);QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),7);QVERIFY(!panel->isVisible());QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,0),Q_ARG(QVariant,0)));}
        for(int turn=0;turn<4;++turn){reader->submit("page_stage",{{"operation",QVariantMap{{"Rotate",QVariantMap{{"pages",QVariantList{0}},{"quarter_turns",1}}}}}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);const auto all=readerSurfaceForTest(window)->property("annotations").value<QJSValue>().toVariant().toList();QVariantMap note;for(const auto &v:all)if(v.toMap().value("kind")=="stickyNote" && v.toMap().value("note")=="STICKY_KEPT_FOR_ROTATIONS"){note=v.toMap();break;}QVERIFY(!note.isEmpty());QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"selectAnnotation",Q_ARG(QVariant,note),Q_ARG(QVariant,true)));QTRY_VERIFY2_WITH_TIMEOUT(panel->isVisible(),qPrintable(QString("turn=%1 note=%2 pages=%3 zoom=%4 y=%5 status=%6").arg(turn).arg(QString::fromUtf8(QJsonDocument::fromVariant(note).toJson(QJsonDocument::Compact))).arg(QString::fromUtf8(QJsonDocument::fromVariant(reader->pages()).toJson(QJsonDocument::Compact))).arg(readerSurfaceForTest(window)->property("zoom").toDouble()).arg(list->property("contentY").toDouble()).arg(readerSurfaceForTest(window)->property("operationStatus").toString()+" paperOpen="+window->findChild<QObject *>("annotationNotePaperController")->property("opened").toString()+" current="+window->findChild<QObject *>("annotationNotePaperController")->property("current").toString()+" anchor="+window->findChild<QObject *>("annotationNotePaperController")->property("anchor").toString())),10000);QCOMPARE(body->property("text").toString(),QString("STICKY_KEPT_FOR_ROTATIONS"));QVERIFY(body->property("readOnly").toBool());QVERIFY(panel->x()>=0 && panel->y()>=0 && panel->x()+panel->width()<=panel->parentItem()->width()+.01 && panel->y()+panel->height()<=panel->parentItem()->height()+.01);}
    }

void ReaderChecks::regionAutosaveThrottlesDraftsAndKeepsPartialStreamsBeforeClose() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/autosave.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        QFile pdf(path);QVERIFY(pdf.open(QIODevice::ReadOnly));const auto original=pdf.readAll();pdf.close();
        MockChatServer server;QVERIFY(server.listen());server.responses.append({{MockChatServer::delta({{"content","DURABLE_PARTIAL"}}),MockChatServer::delta({{"content","_LATER"}}),QByteArray("data: [DONE]\n\n")},1400,200,true});
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;view.workspace.openFile(QUrl::fromLocalFile(path));QPointer<ReaderController> reader=view.workspace.activeReader();
        QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());
        QVERIFY(reader->captureAiRegion(0,{{"x",60},{"y",55},{"width",420},{"height",180}},1));QTRY_VERIFY_WITH_TIMEOUT(reader->aiRegion().contains("image_png"),10000);
        const auto id=reader->aiRegion().value("history_id").toString(),image=reader->aiRegion().value("image_png").toString();
        // Continuous changes outlast the throttle period. A debounce-only implementation
        // cannot publish even the first snapshot until this input sequence stops.
        for(int i=0;i<16;++i){reader->setAiRegionQuestion(QString("CONTINUOUS_%1").arg(i));QTest::qWait(80);}
        QVERIFY2(reader->aiRegion().value("persisted").toBool(),"Continuous typing must not postpone every autosave");
        reader->setAiRegionQuestion("EXACT_SENT_QUESTION");QTRY_VERIFY_WITH_TIMEOUT(!reader->hasUnsavedReadingNotes(),10000);
        QVERIFY(!reader->hasUnsavedChanges());const QVariantMap settings{{"baseUrl",server.baseUrl()},{"model","synthetic-autosave"},{"imageInput",false}};
        reader->prepareAiRegion(settings);QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("plan").toMap().isEmpty() && !reader->pendingCommands(),10000);const auto plan=reader->aiState().value("plan").toMap();
        QVERIFY(reader->startAi("local",plan));QTRY_VERIFY2_WITH_TIMEOUT(reader->aiState().value("output").toString().contains("DURABLE_PARTIAL"),qPrintable(QJsonDocument::fromVariant(reader->aiState()).toJson(QJsonDocument::Compact)),10000);
        QTRY_VERIFY_WITH_TIMEOUT(reader->aiRegion().value("saved").toBool() && reader->aiState().value("running").toBool() && !reader->pendingCommands(),10000);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openRegionTool"));auto *question=window->findChild<QQuickItem *>("aiRegionQuestion");QVERIFY(question);QTRY_VERIFY(question->isVisible() && question->property("readOnly").toBool());verifyReadOnlyKeyboard(window,question);QVERIFY(!QTest::currentTestFailed());QCOMPARE(reader->aiRegion().value("question").toString(),QString("EXACT_SENT_QUESTION"));QCOMPARE(server.requests.size(),1);
        QSignalSpy reads(reader,&ReaderController::commandFinished);const auto read=reader->submit("region_get",{{"id",id}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVariantMap partial;for(const auto &row:reads)if(row[0].toULongLong()==read)partial=row[2].toMap();
        QCOMPARE(partial.value("turns").toList().size(),1);const auto turn=partial.value("turns").toList().first().toMap();QCOMPARE(turn.value("state").toString(),QString("empty"));QVERIFY(turn.value("answer").toString().contains("DURABLE_PARTIAL"));const auto created=turn.value("createdAt");
        const auto wire=plan.value("parts").toList().first().toMap().value("wire_body").toString().toUtf8();QCOMPARE(server.requests.size(),1);QCOMPARE(server.requests.first().mid(server.requests.first().indexOf("\r\n\r\n")+4),wire);
        reader->setAiRegionQuestion("UNSENT_LOCAL_FOLLOWUP");QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"requestCloseTab",Q_ARG(QVariant,0)));
        QTRY_VERIFY_WITH_TIMEOUT(reader.isNull(),15000);QCOMPARE(server.requests.size(),1);
        view.workspace.openFile(QUrl::fromLocalFile(path));reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());
        QSignalSpy reopened(reader,&ReaderController::commandFinished);const auto get=reader->submit("region_get",{{"id",id}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVariantMap saved;for(const auto &row:reopened)if(row[0].toULongLong()==get)saved=row[2].toMap();
        QCOMPARE(saved.value("attachment").toMap().value("png").toString(),image);QCOMPARE(saved.value("draftQuestion").toString(),QString("UNSENT_LOCAL_FOLLOWUP"));QCOMPARE(saved.value("turns").toList().size(),1);
        const auto final=saved.value("turns").toList().first().toMap();QCOMPARE(final.value("state").toString(),QString("cancelled"));QCOMPARE(final.value("createdAt"),created);QCOMPARE(final.value("question").toString(),QString("EXACT_SENT_QUESTION"));QVERIFY(final.value("answer").toString().contains("DURABLE_PARTIAL"));
        QVERIFY(pdf.open(QIODevice::ReadOnly));QCOMPARE(pdf.readAll(),original);
    }

void ReaderChecks::regionAutosaveFailurePreservesDraftsAndDeferredClearKeepsLateInput() {
        QTest::failOnWarning(QRegularExpression(QStringLiteral(".*TypeError:.*")));
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/autosave-protection.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;view.workspace.openFile(QUrl::fromLocalFile(path));QPointer<ReaderController> reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());
        QVERIFY(reader->captureAiRegion(0,{{"x",60},{"y",55},{"width",420},{"height",180}},1));QTRY_VERIFY_WITH_TIMEOUT(reader->aiRegion().contains("image_png"),10000);QTRY_VERIFY_WITH_TIMEOUT(!reader->hasUnsavedReadingNotes(),10000);const auto id=reader->aiRegion().value("history_id").toString();
        QString cache;QDirIterator files(qEnvironmentVariable("LYRA_READER_DOCUMENT_CACHE_DIR"),{"region-conversations-v1.json"},QDir::Files,QDirIterator::Subdirectories);while(files.hasNext()){const auto candidate=files.next();QFile f(candidate);if(f.open(QIODevice::ReadOnly) && f.readAll().contains(id.toUtf8())){cache=candidate;break;}}QVERIFY(!cache.isEmpty());
        QFile f(cache);QVERIFY(f.open(QIODevice::ReadOnly));const auto baseline=f.readAll();f.close();const auto external=baseline+"\n ";{QSaveFile changed(cache);QVERIFY(changed.open(QIODevice::WriteOnly));QCOMPARE(changed.write(external),external.size());QVERIFY(changed.commit());}
        QSignalSpy commands(reader,&ReaderController::commandFinished);reader->setAiRegionQuestion("MUST_SURVIVE_WRITE_FAILURE");QTRY_VERIFY_WITH_TIMEOUT(reader->regionHistory().value("error").toString().contains("outside"),10000);QVERIFY(reader->hasUnsavedReadingNotes());QVERIFY(!reader->regionPersistencePending());const int count=commands.size();QTest::qWait(1000);QCOMPARE(commands.size(),count);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"requestCloseTab",Q_ARG(QVariant,0)));QTRY_COMPARE(readerSurfaceForTest(window)->property("closingTab").toInt(),-2);QVERIFY(reader && window->isVisible());reader->clearAiRegion();QVERIFY(reader->hasUnsavedReadingNotes());QCOMPARE(reader->aiRegion().value("question").toString(),QString("MUST_SURVIVE_WRITE_FAILURE"));QVERIFY(f.open(QIODevice::ReadOnly));QCOMPARE(f.readAll(),external);f.close();
        auto *card=window->findChild<QObject *>("aiRegionCard");QVERIFY(card);QVERIFY(QMetaObject::invokeMethod(card,"open"));auto *discard=window->findChild<QObject *>("discardFailedAiRegion"),*confirmation=window->findChild<QObject *>("discardAiRegionConfirmation");QVERIFY(discard && confirmation);
        QVERIFY(QMetaObject::invokeMethod(discard,"clicked"));QTRY_VERIFY(confirmation->property("opened").toBool());QVERIFY(QMetaObject::invokeMethod(confirmation,"reject"));QVERIFY(reader->hasUnsavedReadingNotes());
        const auto stale=reader->regionDiscardContext();QVERIFY(!stale.isEmpty());QVERIFY(QMetaObject::invokeMethod(discard,"clicked"));QTRY_VERIFY(confirmation->property("opened").toBool());reader->setAiRegionQuestion("LATE_INPUT_AFTER_REVIEW");QVERIFY(!reader->discardAiRegionChanges(stale));QVERIFY(clickDialogButton(window,confirmation,"Discard"));QVERIFY(reader->hasUnsavedReadingNotes());QCOMPARE(reader->aiRegion().value("question").toString(),QString("LATE_INPUT_AFTER_REVIEW"));
        QVERIFY(QMetaObject::invokeMethod(discard,"clicked"));QTRY_VERIFY(confirmation->property("opened").toBool());view.workspace.newTab();QTRY_VERIFY(!confirmation->property("opened").toBool());QVERIFY(reader->hasUnsavedReadingNotes());view.workspace.selectTab(0);QVERIFY(QMetaObject::invokeMethod(card,"open"));
        QVERIFY(QMetaObject::invokeMethod(discard,"clicked"));QTRY_VERIFY(confirmation->property("opened").toBool());QVERIFY(clickDialogButton(window,confirmation,"Discard"));QTRY_VERIFY(!reader->aiRegion().contains("image_png"));QVERIFY(!reader->hasUnsavedReadingNotes());QVERIFY(f.open(QIODevice::ReadOnly));QCOMPARE(f.readAll(),external);f.close();
        // Repair only this synthetic external edit. Explicit abandonment did not alter it.
        {QSaveFile repaired(cache);QVERIFY(repaired.open(QIODevice::WriteOnly));QCOMPARE(repaired.write(baseline),baseline.size());QVERIFY(repaired.commit());}QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(reader->captureAiRegion(0,{{"x",60},{"y",55},{"width",420},{"height",180}},1));QTRY_VERIFY_WITH_TIMEOUT(reader->aiRegion().contains("image_png"),10000);QTRY_VERIFY_WITH_TIMEOUT(!reader->hasUnsavedReadingNotes(),10000);

        reader->setAiRegionQuestion("CLEAR_SNAPSHOT");QVERIFY(reader->saveAiRegionNote());reader->clearAiRegion();reader->setAiRegionQuestion("LATE_TYPING_WINS");QTRY_VERIFY_WITH_TIMEOUT(!reader->hasUnsavedReadingNotes(),10000);QCOMPARE(reader->aiRegion().value("question").toString(),QString("LATE_TYPING_WINS"));QVERIFY(reader->aiRegion().contains("image_png"));reader->clearAiRegion();QTRY_VERIFY(!reader->aiRegion().contains("image_png"));
    }

void ReaderChecks::regionAutosaveFlushesHiddenTabsAndEveryWindowBeforeGlobalQuit() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto aPath=scratch.path()+"/hidden-tab.pdf",bPath=scratch.path()+"/active-tab.pdf",cPath=scratch.path()+"/other-window.pdf";for(const auto &path:{aPath,bPath,cPath})QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        NativeCorpus::Viewer first,second;QVERIFY(first.window && second.window);first.workspace.openFile(QUrl::fromLocalFile(aPath));auto *a=first.workspace.activeReader();QTRY_VERIFY(a->pageCount()==1 && !a->loading() && !a->pendingCommands());QVERIFY(a->captureAiRegion(0,{{"x",60},{"y",55},{"width",420},{"height",180}},1));QTRY_VERIFY_WITH_TIMEOUT(a->aiRegion().contains("image_png"),10000);a->setAiRegionQuestion("HIDDEN_TAB_LATEST");const auto aId=a->aiRegion().value("history_id").toString();
        first.workspace.newTab();QTRY_VERIFY_WITH_TIMEOUT(!a->hasUnsavedReadingNotes(),10000);QVERIFY(a!=first.workspace.activeReader());first.workspace.openFile(QUrl::fromLocalFile(bPath));auto *b=first.workspace.activeReader();second.workspace.openFile(QUrl::fromLocalFile(cPath));auto *c=second.workspace.activeReader();
        for(auto *reader:{b,c}){QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());QVERIFY(reader->captureAiRegion(0,{{"x",60},{"y",55},{"width",420},{"height",180}},1));QTRY_VERIFY_WITH_TIMEOUT(reader->aiRegion().contains("image_png"),10000);}
        b->setAiRegionQuestion("ACTIVE_TAB_QUIT_LATEST");c->setAiRegionQuestion("OTHER_WINDOW_QUIT_LATEST");const auto bId=b->aiRegion().value("history_id").toString(),cId=c->aiRegion().value("history_id").toString();
        first.window->hide();auto *quit=second.workspace.quitCoordinator();const auto cleanup=qScopeGuard([&]{quit->cancel();});QSignalSpy accepted(quit,&QuitCoordinator::accepted);second.workspace.requestQuit();QTRY_COMPARE_WITH_TIMEOUT(accepted.size(),1,15000);QVERIFY(!quit->busy());QVERIFY(!first.window->isVisible() && !second.window->isVisible());
        const QList<QString> paths{aPath,bPath,cPath},ids{aId,bId,cId},drafts{"HIDDEN_TAB_LATEST","ACTIVE_TAB_QUIT_LATEST","OTHER_WINDOW_QUIT_LATEST"};
        for(int i=0;i<paths.size();++i){ReaderController reopened;reopened.openFile(QUrl::fromLocalFile(paths[i]));QTRY_VERIFY(reopened.pageCount()==1 && !reopened.loading() && !reopened.pendingCommands());QSignalSpy reads(&reopened,&ReaderController::commandFinished);const auto get=reopened.submit("region_get",{{"id",ids[i]}});QTRY_COMPARE_WITH_TIMEOUT(reopened.pendingCommands(),0,10000);QVariantMap saved;for(const auto &row:reads)if(row[0].toULongLong()==get)saved=row[2].toMap();QCOMPARE(saved.value("draftQuestion").toString(),drafts[i]);QVERIFY(!saved.value("attachment").toMap().value("png").toString().isEmpty());QVERIFY(saved.value("turns").toList().isEmpty());}
    }

void ReaderChecks::regionAutosaveSurvivesAbruptProcessExitWithAnUnfinishedAnswer() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/abrupt-exit.pdf",cache=scratch.path()+"/cache";QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        QFile pdf(path);QVERIFY(pdf.open(QIODevice::ReadOnly));const auto original=pdf.readAll();pdf.close();
        QProcess child;auto env=QProcessEnvironment::systemEnvironment();env.insert("QT_QPA_PLATFORM","offscreen");env.insert("QT_QUICK_BACKEND","software");env.remove("LYRA_READER_REQUIRE_NATIVE_QT");child.setProcessEnvironment(env);child.start(QCoreApplication::applicationFilePath(),{"--region-autosave-crash-child",path,cache});QVERIFY(child.waitForStarted(5000));QVERIFY(child.waitForFinished(30000));QCOMPARE(child.exitStatus(),QProcess::NormalExit);QVERIFY2(child.exitCode()==9,child.readAllStandardError().constData());
        QFile receipt(cache+"/autosave-child-receipt.json");QVERIFY(receipt.open(QIODevice::ReadOnly));const auto proof=QJsonDocument::fromJson(receipt.readAll()).object();QCOMPARE(proof.value("requests").toInt(),1);const auto id=proof.value("id").toString();QVERIFY(!id.isEmpty());
        const auto previous=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",previous);});qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",cache.toUtf8());
        ReaderController reader;reader.openFile(QUrl::fromLocalFile(path));QTRY_VERIFY(reader.pageCount()==1 && !reader.loading() && !reader.pendingCommands());QSignalSpy reads(&reader,&ReaderController::commandFinished);const auto get=reader.submit("region_get",{{"id",id}});QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);QVariantMap saved;for(const auto &row:reads)if(row[0].toULongLong()==get)saved=row[2].toMap();
        QCOMPARE(saved.value("draftQuestion").toString(),QString("SENT_BEFORE_ABRUPT_EXIT"));QCOMPARE(QString::fromLatin1(QCryptographicHash::hash(QByteArray::fromBase64(saved.value("attachment").toMap().value("png").toByteArray()),QCryptographicHash::Sha256).toHex()),proof.value("png_sha256").toString());QCOMPARE(saved.value("turns").toList().size(),1);const auto turn=saved.value("turns").toList().first().toMap();QCOMPARE(turn.value("state").toString(),QString("empty"));QVERIFY(turn.value("answer").toString().contains("RECOVERED_PARTIAL"));QCOMPARE(turn.value("id").toString(),proof.value("turn").toString());
        reader.submit("region_list");QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);QVERIFY(reader.reopenAiRegion(id,reader.regionHistory().value("revision").toString()));QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);QVERIFY(reader.aiRegion().value("saved").toBool());QVERIFY(!reader.hasUnsavedReadingNotes());QVERIFY(!reader.aiState().value("running").toBool());QCOMPARE(reader.aiState().value("results").toMap().value("region").toMap().value("state").toString(),QString("empty"));
        const auto blocked=reader.submit("region_snapshot",{{"id",id},{"draft","FORGED_DRAFT"},{"turn",QVariantMap{{"id",proof.value("turn").toString()},{"question","SENT_BEFORE_ABRUPT_EXIT"},{"answer",turn.value("answer").toString()+" forged"},{"state","finished"}}}});QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);bool rejected=false;for(const auto &row:reads)if(row[0].toULongLong()==blocked)rejected=row[3].toString().contains("different contents");QVERIFY(rejected);
        QVERIFY(pdf.open(QIODevice::ReadOnly));QCOMPARE(pdf.readAll(),original);
    }

void ReaderChecks::regionContinuationReopensFrozenSnapshotsAndProtectsPendingPreviews() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("continue-region.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        QFile originalFile(path);QVERIFY(originalFile.open(QIODevice::ReadOnly));const auto original=originalFile.readAll();originalFile.close();
        const QString completedAnswer=QString::fromUtf8("COMPLETED_CONTEXT_ANSWER\nSecond line of the saved answer.\n")+QString("Long saved answer line.\n").repeated(60)+QString::fromUtf8("Final synthetic line 中文 🙂");
        MockChatServer server;QVERIFY(server.listen());server.responses.append({{MockChatServer::delta({{"content",completedAnswer}}),QByteArray("data: [DONE]\n\n")},20,200});
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        const QVariantMap settings{{"baseUrl",server.baseUrl()},{"model","synthetic-continuation"},{"imageInput",false}};readerSurfaceForTest(window)->setProperty("aiSettings",settings);
        QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());
        QVERIFY(reader->captureAiRegion(0,{{"x",60.125},{"y",55.0+1.0/3},{"width",420.75},{"height",180.5}},1));QTRY_VERIFY_WITH_TIMEOUT(!reader->aiRegion().value("image_png").toString().isEmpty(),10000);
        const auto png=reader->aiRegion().value("image_png");const auto id=reader->aiRegion().value("history_id").toString();reader->setAiRegionQuestion("COMPLETED_CONTEXT_QUESTION");reader->prepareAiRegion(settings);
        QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("plan").toMap().isEmpty(),10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);const auto firstPlan=reader->aiState().value("plan").toMap();const auto firstBody=firstPlan.value("parts").toList().first().toMap().value("wire_body").toString().toUtf8();
        QVERIFY(reader->startAi("local",firstPlan));QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("running").toBool(),10000);QCOMPARE(server.requests.size(),1);QCOMPARE(server.requests.first().mid(server.requests.first().indexOf("\r\n\r\n")+4),firstBody);QVERIFY(reader->aiState().value("output").toString().contains("COMPLETED_CONTEXT_ANSWER"));
        // Preparing a follow-up durably keeps the previous turn before constructing its body.
        reader->setAiRegionQuestion("FOLLOWUP_NOT_SENT");reader->prepareAiRegion(settings);QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("plan").toMap().isEmpty(),10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        auto body=reader->aiState().value("plan").toMap().value("parts").toList().first().toMap().value("wire_body").toString();QVERIFY(body.contains("COMPLETED_CONTEXT_ANSWER"));QVERIFY(body.contains("FOLLOWUP_NOT_SENT"));QCOMPARE(server.requests.size(),1);
        reader->setAiRegionQuestion("SNAPSHOT_DRAFT_QUERY");reader->prepareAiRegion(settings);reader->setAiRegionQuestion("LATEST_LOCAL_QUESTION");QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(reader->aiState().value("plan").toMap().isEmpty());QCOMPARE(reader->aiRegion().value("question").toString(),QString("LATEST_LOCAL_QUESTION"));QCOMPARE(server.requests.size(),1);
        reader->prepareAiRegion(settings);QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("plan").toMap().isEmpty(),10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);body=reader->aiState().value("plan").toMap().value("parts").toList().first().toMap().value("wire_body").toString();QVERIFY(body.contains("LATEST_LOCAL_QUESTION"));QVERIFY(!body.contains("SNAPSHOT_DRAFT_QUERY"));
        reader->setAiRegionQuestion("CANCELLED_PREVIEW_DRAFT");reader->prepareAiRegion(settings);reader->invalidateAiPlan();QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(reader->aiState().value("plan").toMap().isEmpty());QCOMPARE(server.requests.size(),1);
        QSignalSpy reads(reader,&ReaderController::commandFinished);const auto read=reader->submit("region_get",{{"id",id}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVariantMap stored;for(const auto &row:reads)if(row[0].toULongLong()==read)stored=row[2].toMap();QVERIFY(!stored.isEmpty());QCOMPARE(stored.value("turns").toList().size(),1);
        QString historyPath;QDirIterator historyFiles(qEnvironmentVariable("LYRA_READER_DOCUMENT_CACHE_DIR"),QStringList{"region-conversations-v1.json"},QDir::Files,QDirIterator::Subdirectories);while(historyFiles.hasNext()){const auto candidate=historyFiles.next();QFile record(candidate);if(record.open(QIODevice::ReadOnly) && record.readAll().contains(id.toUtf8())){historyPath=candidate;break;}}QVERIFY(!historyPath.isEmpty());QFile history(historyPath);QVERIFY(history.open(QIODevice::ReadOnly));const auto baseline=history.readAll();history.close();
        const auto external=baseline+"\n ";{QSaveFile changed(historyPath);QVERIFY(changed.open(QIODevice::WriteOnly));QCOMPARE(changed.write(external),external.size());QVERIFY(changed.commit());}
        reader->setAiRegionQuestion("DO_NOT_PREPARE_AFTER_FAILED_SAVE");reader->prepareAiRegion(settings);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(reader->aiState().value("plan").toMap().isEmpty());QVERIFY(reader->hasUnsavedReadingNotes());QVERIFY(reader->aiState().value("status").toString().contains("outside"));QCOMPARE(server.requests.size(),1);QVERIFY(history.open(QIODevice::ReadOnly));QCOMPARE(history.readAll(),external);history.close();
        // Repair only this synthetic cache so its failed pending snapshot can be saved normally.
        {QSaveFile repaired(historyPath);QVERIFY(repaired.open(QIODevice::WriteOnly));QCOMPARE(repaired.write(baseline),baseline.size());QVERIFY(repaired.commit());}reader->dismissError();QVERIFY(reader->saveAiRegionNote());QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(!reader->hasUnsavedReadingNotes());
        reader->submit("region_note",{{"id",id},{"text","KEPT_KNOWLEDGE_NOTE"}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        reader->openFile(QUrl::fromLocalFile(path));QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openRegionNotes"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);auto *notes=window->findChild<QObject *>("regionNotes");QVERIFY(notes);QVERIFY(QMetaObject::invokeMethod(notes,"load",Q_ARG(QVariant,id)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        auto *answer=visualItem(window->contentItem(),"regionNoteAnswer");QVERIFY(answer && answer->isVisible());
        QVERIFY2(answer->property("selectByKeyboard").toBool(),"Saved region answers must permit native keyboard reading and selection");
        auto *captured=visualItem(window->contentItem(),"regionNoteCapturedText");QVERIFY(captured && captured->property("selectByKeyboard").toBool());
        const auto savedText=answer->property("text").toString();const auto historyBeforeReading=reader->regionHistory();
        window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);answer->forceActiveFocus(Qt::TabFocusReason);
        QTest::keyClick(window,Qt::Key_Home,Qt::ControlModifier);QTRY_COMPARE(answer->property("cursorPosition").toInt(),0);
        QTest::keyClick(window,Qt::Key_Down);QTRY_VERIFY(answer->property("cursorPosition").toInt()>0);
        QTest::keyClick(window,Qt::Key_A,Qt::ControlModifier);QTest::keyClick(window,Qt::Key_C,Qt::ControlModifier);QCOMPARE(QGuiApplication::clipboard()->text(),savedText);
        QTest::keyClick(window,Qt::Key_X);QCOMPARE(answer->property("text").toString(),savedText);QCOMPARE(reader->regionHistory(),historyBeforeReading);QCOMPARE(server.requests.size(),1);
        auto *detailView=visualItem(window->contentItem(),"regionNoteDetail");QVERIFY(detailView);auto *viewport=detailView->property("contentItem").value<QQuickItem *>();QVERIFY(viewport);
        const auto cursorVisible=[&]{const auto box=answer->mapRectToItem(viewport,answer->property("cursorRectangle").toRectF());return box.top()>=-1 && box.bottom()<=viewport->height()+1;};
        QTest::keyClick(window,Qt::Key_End,Qt::ControlModifier);QTRY_COMPARE(answer->property("cursorPosition").toInt(),savedText.size());QTRY_VERIFY(cursorVisible());
        QTest::keyClick(window,Qt::Key_Home,Qt::ControlModifier);QTRY_COMPARE(answer->property("cursorPosition").toInt(),0);QTRY_VERIFY(cursorVisible());
        auto *continueNote=visualItem(window->contentItem(),"continueRegionConversation");QVERIFY(continueNote);QTRY_VERIFY(continueNote->isEnabled());continueNote->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(window,Qt::Key_Space);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QCOMPARE(reader->aiRegion().value("history_id").toString(),id);QCOMPARE(reader->aiRegion().value("image_png"),png);QCOMPARE(reader->aiRegion().value("completed_turn_count").toInt(),1);QVERIFY(reader->aiState().value("results").toMap().value("region").toMap().value("output").toString().contains("COMPLETED_CONTEXT_ANSWER"));QCOMPARE(server.requests.size(),1);
        reader->setAiRegionQuestion("AFTER_REOPEN_FOLLOWUP");reader->prepareAiRegion(settings);QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("plan").toMap().isEmpty(),10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);body=reader->aiState().value("plan").toMap().value("parts").toList().first().toMap().value("wire_body").toString();QVERIFY(body.contains("COMPLETED_CONTEXT_ANSWER"));QVERIFY(body.contains("AFTER_REOPEN_FOLLOWUP"));QCOMPARE(server.requests.size(),1);
        reader->setAiRegionQuestion("LOCAL_TYPING_WINS");QVERIFY(reader->reopenAiRegion(id,reader->regionHistory().value("revision").toString()));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QCOMPARE(reader->aiRegion().value("question").toString(),QString("LOCAL_TYPING_WINS"));
        QVERIFY(reader->reopenAiRegion(id,reader->regionHistory().value("revision").toString()));
        reader->clearAiRegion();
        // Flushing the last draft can drain the command queue one event before
        // finishDeferredRegionAction clears the card. Wait for both outcomes.
        QTRY_VERIFY_WITH_TIMEOUT(!reader->pendingCommands() && !reader->aiRegion().contains("image_png"),10000);
        auto *card=window->findChild<QObject *>("aiRegionCard");
        QVERIFY(card);
        QTRY_VERIFY(!card->property("opened").toBool());

        QSignalSpy readback(reader,&ReaderController::commandFinished);
        const auto request=reader->submit("region_get",{{"id",id}});
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVariantMap persisted;
        for(const auto &row:readback)if(row[0].toULongLong()==request) {
            QVERIFY2(row[3].toString().isEmpty(),qPrintable(row[3].toString()));
            persisted=row[2].toMap();
        }
        QCOMPARE(persisted.value("draftQuestion").toString(),QString("LOCAL_TYPING_WINS"));
        QVERIFY(!reader->aiRegion().contains("image_png"));
        QVERIFY(!card->property("opened").toBool());
        QCOMPARE(server.requests.size(),1);
        QVERIFY(originalFile.open(QIODevice::ReadOnly));QCOMPARE(originalFile.readAll(),original);
    }

void ReaderChecks::blockedRegionKnowledgeNoteRemainsKeyboardReadable() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto previous=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",previous);});qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",scratch.filePath("cache").toUtf8());
        const auto path=scratch.filePath("synthetic-readonly-knowledge.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));MockChatServer sentinel;QVERIFY(sentinel.listen());NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",sentinel.baseUrl()},{"model","synthetic-no-send"}});view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());
        QVERIFY(reader->captureAiRegion(0,{{"x",60},{"y",55},{"width",420},{"height",180}},1));QTRY_VERIFY(!reader->aiRegion().value("image_png").toString().isEmpty());const auto id=reader->aiRegion().value("history_id").toString();QVERIFY(reader->saveAiRegionNote());QTRY_COMPARE(reader->pendingCommands(),0);reader->submit("region_note",{{"id",id},{"text",QString::fromUtf8("Synthetic protected knowledge 中文 🙂")}});QTRY_COMPARE(reader->pendingCommands(),0);reader->clearAiRegion();QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openRegionNotes"));QTRY_COMPARE(reader->pendingCommands(),0);auto *notes=window->findChild<QObject *>("regionNotes");QVERIFY(notes);QVERIFY(QMetaObject::invokeMethod(notes,"load",Q_ARG(QVariant,id)));QTRY_COMPARE(reader->pendingCommands(),0);
        auto *text=window->findChild<QQuickItem *>("regionKnowledgeNote");QVERIFY(text);QTRY_VERIFY(text->isVisible() && !text->property("text").toString().isEmpty());
        QDirIterator files(qEnvironmentVariable("LYRA_READER_DOCUMENT_CACHE_DIR"),{"region-conversations-v1.json"},QDir::Files,QDirIterator::Subdirectories);QVERIFY(files.hasNext());const auto history=files.next();QFile source(history);QVERIFY(source.open(QIODevice::ReadOnly));const auto before=source.readAll();source.close();auto damagedRows=QJsonDocument::fromJson(before).array();damagedRows.append(QJsonObject{{"id","00000003-1111-4222-8333-000000000003"}});const QByteArray damaged=QJsonDocument(damagedRows).toJson();{QSaveFile changed(history);QVERIFY(changed.open(QIODevice::WriteOnly));QCOMPARE(changed.write(damaged),damaged.size());QVERIFY(changed.commit());}
        reader->submit("region_list");QTRY_COMPARE(reader->pendingCommands(),0);QTRY_VERIFY(text->property("readOnly").toBool());verifyReadOnlyKeyboard(window,text);QVERIFY(!QTest::currentTestFailed());QVERIFY(!reader->hasUnsavedReadingNotes());QCOMPARE(sentinel.requests.size(),0);QVERIFY(source.open(QIODevice::ReadOnly));QCOMPARE(source.readAll(),damaged);source.close();
        {QSaveFile repaired(history);QVERIFY(repaired.open(QIODevice::WriteOnly));QCOMPARE(repaired.write(before),before.size());QVERIFY(repaired.commit());}reader->submit("region_list");QTRY_COMPARE(reader->pendingCommands(),0);
    }

void ReaderChecks::regionNotesEmptyActionAndSavedAnswerPreviewsStayLocal() {
        QTemporaryDir scratch;
        QVERIFY(scratch.isValid());
        const auto path=scratch.filePath("synthetic-regions-list.pdf");
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        MockChatServer sentinel;
        QVERIFY(sentinel.listen());
        NativeCorpus::Viewer view;
        auto *window=view.window;
        QVERIFY(window);
        window->resize(736,690);
        readerSurfaceForTest(window)->setProperty("appearance","dark");
        readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",sentinel.baseUrl()},{"model","region-list-no-send"}});
        view.workspace.openFile(QUrl::fromLocalFile(path));
        auto *reader=view.workspace.activeReader();
        QTRY_VERIFY_WITH_TIMEOUT(reader->pageCount()==1 && !reader->pendingCommands(),10000);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openRegionNotes"));
        auto *action=visualItem(window->contentItem(),"regionNotesEmptyAction");
        QVERIFY(action);
        QTRY_VERIFY(action->isVisible() && action->isEnabled() && action->hasActiveFocus());
        const auto capture=qEnvironmentVariable("LYRA_READER_REGION_LIST_SNAPSHOT");
        if(!capture.isEmpty())QVERIFY(window->grabWindow().save(capture+"-empty.png"));
        QTest::keyClick(window,Qt::Key_Space);
        QTRY_VERIFY(readerSurfaceForTest(window)->property("regionSelecting").toBool());
        QVERIFY(!readerSurfaceForTest(window)->property("aiPanelVisible").toBool());
        QCOMPARE(sentinel.requests.size(),0);
        auto *toolbarRegion=visualItem(window->contentItem(),"lyraRegionTool");
        QTRY_VERIFY(toolbarRegion && toolbarRegion->isVisible());
        const auto caption=toolbarRegion->property("text").toString();
        QVERIFY(readerSurfaceForTest(window)->property("operationStatus").toString().contains("Drag an area of the page"));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"cancelRegionSelection"));
        QVERIFY2(readerSurfaceForTest(window)->property("operationStatus").toString().isEmpty() && caption=="Interleaf",
                 qPrintable(caption+" / "+readerSurfaceForTest(window)->property("operationStatus").toString()));
        auto *accessibleRegion=QAccessible::queryAccessibleInterface(toolbarRegion);
        QVERIFY(accessibleRegion);
        QCOMPARE(accessibleRegion->text(QAccessible::Name),QString("Interleaf · Select & Ask"));
        readerSurfaceForTest(window)->setProperty("operationStatus",QStringLiteral("Other action status"));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"cancelRegionSelection"));
        QCOMPARE(readerSurfaceForTest(window)->property("operationStatus").toString(),QString("Other action status"));
        readerSurfaceForTest(window)->setProperty("operationStatus",QString{});

        QVERIFY(reader->captureAiRegion(0,{{"x",60},{"y",55},{"width",420},{"height",180}},1));
        QTRY_VERIFY_WITH_TIMEOUT(!reader->aiRegion().value("image_png").toString().isEmpty(),10000);
        const auto id=reader->aiRegion().value("history_id").toString();
        QVERIFY(!id.isEmpty());
        QVERIFY(reader->saveAiRegionNote());
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        const auto note=QStringLiteral("Local\nsummary <img src=ignored> ")+QString(180,QChar(0x754c));
        reader->submit("region_note",{{"id",id},{"text",note}});
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));
        reader->clearAiRegion();
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openRegionNotes"));
        QTRY_VERIFY(visualItem(window->contentItem(),"regionNoteExcerpt1"));
        auto *preview=visualItem(window->contentItem(),"regionNoteExcerpt1");
        QTRY_VERIFY(preview->property("text").toString().startsWith("Local summary <img src=ignored> "));
        const auto excerpt=preview->property("text").toString();
        QCOMPARE(excerpt.size(),161);
        QVERIFY(excerpt.endsWith(QChar(0x2026)));
        QCOMPARE(preview->property("textFormat").toInt(),int(Qt::PlainText));
        QVERIFY(!action->isVisible());
        if(!capture.isEmpty())QVERIFY(window->grabWindow().save(capture+"-saved.png"));
        auto *list=visualItem(window->contentItem(),"regionNotesList");
        QVERIFY(list);
        QTRY_VERIFY(list->hasActiveFocus());
        QTest::keyClick(window,Qt::Key_Return);
        auto *editor=visualItem(window->contentItem(),"regionKnowledgeNote");
        QVERIFY(editor);
        QTRY_COMPARE(editor->property("text").toString(),note);
        QCOMPARE(sentinel.requests.size(),0);

        // Open a saved conversation, then exercise its own actions while the
        // history panel is hidden. Neither operation should contact a provider.
        auto *pane=readerSurfaceForTest(window);
        QVERIFY(QMetaObject::invokeMethod(pane,"showAiPanel",Q_ARG(QVariant,false)));
        QTRY_VERIFY(!pane->property("aiPanelVisible").toBool());
        QTRY_VERIFY(!reader->pendingCommands());
        QVERIFY(reader->reopenAiRegion(id,reader->regionHistory().value("revision").toString()));
        QTRY_VERIFY(!reader->pendingCommands() && reader->aiRegion().value("saved").toBool());
        auto *card=pane->property("regionPaper").value<QObject *>();
        QVERIFY(card);
        QVERIFY(QMetaObject::invokeMethod(card,"open"));
        auto *actions=card->findChild<QObject *>("aiRegionActions");
        auto *menu=card->findChild<QObject *>("aiRegionActionMenu");
        auto *exportItem=card->findChild<QObject *>("exportConversationNotes");
        auto *removeItem=card->findChild<QObject *>("deleteConversation");
        auto *confirm=window->findChild<QObject *>("deleteRegionNoteConfirmation");
        auto *file=window->findChild<QObject *>("readingNotesExportDialog");
        QVERIFY(actions && menu && exportItem && removeItem && confirm && file);
        const auto trigger=[&](QObject *item){
            QVERIFY(QMetaObject::invokeMethod(actions,"clicked"));
            QTRY_VERIFY(menu->property("opened").toBool() && item->property("enabled").toBool());
            QVERIFY(QMetaObject::invokeMethod(item,"click"));
        };
        trigger(exportItem);
        QTRY_VERIFY(file->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(file,"reject"));
        QTRY_VERIFY(!file->property("visible").toBool());
        trigger(removeItem);
        QTRY_VERIFY(confirm->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(confirm,"reject"));
        QCOMPARE(reader->regionHistory().value("entries").toList().size(),1);
        trigger(removeItem);
        QTRY_VERIFY(confirm->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(confirm,"accept"));
        QTRY_VERIFY(!reader->pendingCommands() && reader->regionHistory().value("entries").toList().isEmpty());
        QTRY_VERIFY(reader->aiRegion().value("history_id").toString().isEmpty());
        QTRY_VERIFY(!card->property("opened").toBool());
        QCOMPARE(sentinel.requests.size(),0);
    }

void ReaderChecks::savedRegionNotesRetainCapturesLateDraftsAndKnowledgeAcrossReopen() {
        QTest::failOnWarning(QRegularExpression(QStringLiteral(".*exception occurred during delayed function evaluation.*")));
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/reading-notes.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        MockChatServer sentinel;QVERIFY(sentinel.listen());
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",sentinel.baseUrl()},{"model","notes-no-send"}});view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(reader->captureAiRegion(0,{{"x",60},{"y",55},{"width",420},{"height",180}},1));QTRY_VERIFY_WITH_TIMEOUT(!reader->aiRegion().value("image_png").toString().isEmpty(),10000);
        const auto id=reader->aiRegion().value("history_id").toString();const auto png=reader->aiRegion().value("image_png").toString();QVERIFY(!id.isEmpty());
        reader->setAiRegionQuestion("Initial local draft");QVERIFY(reader->saveAiRegionNote());reader->setAiRegionQuestion("Late draft is retained");
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(reader->aiRegion().value("persisted").toBool());QVERIFY(!reader->aiRegion().value("saved").toBool());
        QVERIFY(reader->saveAiRegionNote());QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(reader->aiRegion().value("saved").toBool());QCOMPARE(reader->regionHistory().value("entries").toList().size(),1);QVERIFY(!reader->hasUnsavedChanges());
        reader->clearAiRegion();QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openRegionNotes"));auto *notes=window->findChild<QObject *>("regionNotes");QVERIFY(notes);QTRY_VERIFY(notes->property("visible").toBool());QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QCOMPARE(readerSurfaceForTest(window)->property("aiPanelMode").toString(),QString("regions"));QVERIFY(readerSurfaceForTest(window)->property("aiPanelVisible").toBool());
        auto *notesItem=qobject_cast<QQuickItem *>(notes);auto *dock=visualItem(window->contentItem(),"aiDock");auto *notesList=visualItem(window->contentItem(),"regionNotesList");QVERIFY(notesItem && dock && notesList);
        bool insideDock=false;for(auto *item=notesItem;item;item=item->parentItem())if(item==dock)insideDock=true;QVERIFY(insideDock);
        QTRY_VERIFY(notesItem->width()>240 && notesItem->width()<=dock->width());QTRY_VERIFY(notesItem->height()>300);QTRY_VERIFY(notesList->hasActiveFocus());
        auto *thumbnail=qobject_cast<CropItem *>(visualItem(window->contentItem(),"regionNoteThumbnail1"));QVERIFY2(thumbnail,"Saved list rows must show a bounded frozen capture thumbnail");QTRY_COMPARE_WITH_TIMEOUT(thumbnail->status(),1,10000);QVERIFY(!thumbnail->pixelSize().isEmpty());QVERIFY(qint64(thumbnail->pixelSize().width())*thumbnail->pixelSize().height()*4<=64*1024);QCOMPARE(sentinel.requests.size(),0);
        const auto historyBeforeThumbnailFailure=reader->regionHistory();QSignalSpy thumbnailFailures(reader,&ReaderController::commandFinished);const auto staleThumbnail=reader->submit("region_thumbnail",{{"id",id},{"expected_history_revision","obsolete-layout-fixture"}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);bool thumbnailRefused=false;for(const auto &row:thumbnailFailures)if(row[0].toULongLong()==staleThumbnail){thumbnailRefused=row[3].toString().contains("changed");}QVERIFY(thumbnailRefused);QCOMPARE(reader->regionHistory(),historyBeforeThumbnailFailure);QVERIFY2(reader->error().isEmpty(),"A retired thumbnail request must report to its owner without replacing document-wide errors");
        // Native key activation must reach a real list row, rather than calling load directly.
        QTRY_VERIFY(notesList->property("count").toInt()==1);QTest::keyClick(window,Qt::Key_Return);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        const auto toMap=[](const QVariant &v){return v.metaType()==QMetaType::fromType<QJSValue>() ? v.value<QJSValue>().toVariant().toMap():v.toMap();};
        QTRY_COMPARE_WITH_TIMEOUT(toMap(notes->property("detail")).value("draftQuestion").toString(),QString("Late draft is retained"),10000);QCOMPARE(toMap(notes->property("detail")).value("attachment").toMap().value("png").toString(),png);
        QTRY_COMPARE_WITH_TIMEOUT(thumbnail->status(),0,10000);QVERIFY(!visualItem(window->contentItem(),"regionNoteSource1"));
        // Stress only the presentation with the storage source-count limit. These synthetic
        // pages are not provenance and the actual one-page reader must refuse their targets.
        auto *sourceStrip=visualItem(window->contentItem(),"regionNoteSources");QVERIFY(sourceStrip);const auto originalDetail=toMap(notes->property("detail"));auto layoutFixture=originalDetail;QVariantList manySources;for(int page=1;page<=4096;++page)manySources.append(page);layoutFixture.insert("verified_source_pages",QVariantList{QVariant::fromValue(manySources)});notes->setProperty("detail",layoutFixture);
        QTRY_COMPARE(sourceStrip->property("count").toInt(),4096);std::function<int(QQuickItem *)> sourceControls=[&](QQuickItem *item){bool number=false;item->objectName().mid(QStringLiteral("regionNoteSource").size()).toInt(&number);int count=number && item->objectName().startsWith("regionNoteSource") ? 1 : 0;for(auto *child:item->childItems())count+=sourceControls(child);return count;};QTRY_VERIFY(sourceControls(sourceStrip)>0);QVERIFY(sourceControls(sourceStrip)<32);
        sourceStrip->setProperty("currentIndex",4095);QTRY_VERIFY(visualItem(window->contentItem(),"regionNoteSource4096"));QVERIFY(sourceControls(sourceStrip)<32);const auto beforeJump=readerSurfaceForTest(window)->property("currentPage");QVERIFY(QMetaObject::invokeMethod(notes,"followSource",Q_ARG(QVariant,4096)));QCOMPARE(readerSurfaceForTest(window)->property("currentPage"),beforeJump);QVERIFY(readerSurfaceForTest(window)->property("operationStatus").toString().contains("unavailable"));notes->setProperty("detail",originalDetail);QTRY_COMPARE(sourceStrip->property("count").toInt(),0);readerSurfaceForTest(window)->setProperty("operationStatus",QString{});
        auto *crop=window->findChild<QObject *>("regionNoteImage");QVERIFY(crop);QTRY_COMPARE_WITH_TIMEOUT(crop->property("status").toInt(),1,10000);QVERIFY(qAbs(crop->property("width").toDouble()/crop->property("height").toDouble()-420.0/180.0)<.001);
        window->requestActivate();
        QTRY_COMPARE(QGuiApplication::focusWindow(), window);
        auto *continueNote=visualItem(window->contentItem(),"continueRegionConversation");QVERIFY(continueNote);QTRY_VERIFY(continueNote->isEnabled());QTest::keyClick(window,Qt::Key_L,Qt::ControlModifier);auto *shortcutPageField=visualItem(window->contentItem(),"pageNumber");QVERIFY(shortcutPageField);QTRY_VERIFY2(shortcutPageField->hasActiveFocus(),"The actual Go to Page shortcut must work from the reading-note detail");QTest::keyClick(window,Qt::Key_Backtab,Qt::ShiftModifier);auto *resizeHandle=visualItem(window->contentItem(),"aiPanelResizeHandle");QVERIFY(resizeHandle);QTRY_VERIFY(resizeHandle->hasActiveFocus());const auto focusName=[](QQuickItem *item){return item ? item->objectName()+":"+QString::fromLatin1(item->metaObject()->className()) : QStringLiteral("none");};const auto backwardState=[&]{return QString("Reading-note backward Tab: actual=%1 next=%2 continueEnabled=%3 pending=%4 active=%5 exposed=%6 draft=%7").arg(focusName(window->activeFocusItem()),focusName(resizeHandle->nextItemInFocusChain(false))).arg(continueNote->isEnabled()).arg(reader->pendingCommands()).arg(window->isActive()).arg(window->isExposed()).arg(reader->hasUnsavedReadingNotes());};qInfo()<<backwardState();QTest::keyClick(window,Qt::Key_Backtab,Qt::ShiftModifier);QTRY_VERIFY2(continueNote->hasActiveFocus(),qPrintable(backwardState()));QTest::keyClick(window,Qt::Key_Space);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);auto *restoredCard=window->findChild<QObject *>("aiRegionCard");QVERIFY(restoredCard);QTRY_VERIFY2(restoredCard->property("opened").toBool(),qPrintable(notes->property("readError").toString()+reader->error()));QCOMPARE(reader->aiRegion().value("history_id").toString(),id);QCOMPARE(reader->aiRegion().value("image_png").toString(),png);QCOMPARE(reader->aiRegion().value("question").toString(),QString("Late draft is retained"));QVERIFY(reader->aiRegion().value("saved").toBool());QCOMPARE(sentinel.requests.size(),0);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openRegionNotes"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(QMetaObject::invokeMethod(notes,"load",Q_ARG(QVariant,id)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QTRY_VERIFY(notes->property("visible").toBool());
        auto *exportNotes=window->findChild<QObject *>("exportRegionNotes");QVERIFY(exportNotes);QVERIFY(!exportNotes->property("enabled").toBool());
        auto *text=window->findChild<QObject *>("regionKnowledgeNote");auto *save=window->findChild<QObject *>("saveRegionKnowledgeNote");QVERIFY(text && save);text->setProperty("text","A synthetic local knowledge note α/β");auto *noteEditor=qobject_cast<QQuickItem *>(text);auto *saveButton=qobject_cast<QQuickItem *>(save);QVERIFY(noteEditor && saveButton);noteEditor->forceActiveFocus();QTest::keyClick(window,Qt::Key_End,Qt::ControlModifier);QTest::keyClick(window,Qt::Key_Return);QCOMPARE(text->property("text").toString(),QString("A synthetic local knowledge note α/β\n"));QTest::keyClick(window,Qt::Key_Backspace);QTest::keyClick(window,Qt::Key_Tab);QVERIFY2(saveButton->hasActiveFocus(),"Tab must leave the reading-note editor for its Save button, without inserting a tab");QCOMPARE(text->property("text").toString(),QString("A synthetic local knowledge note α/β"));QTest::keyClick(window,Qt::Key_Space);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));
        // Reach the editor from a stable window shortcut target, including disabled Save.
        auto *pageField=visualItem(window->contentItem(),"pageNumber");QVERIFY(pageField);pageField->forceActiveFocus();QStringList chain;
        for(int step=0;step<8 && !noteEditor->hasActiveFocus();++step){QTest::keyClick(window,Qt::Key_Backtab,Qt::ShiftModifier);auto *focus=window->activeFocusItem();chain.append(focus ? focus->objectName()+":"+focus->metaObject()->className() : QStringLiteral("none"));}
        QVERIFY2(noteEditor->hasActiveFocus(),qPrintable(chain.join(" -> ")));qInfo()<<"Reading-note backward focus chain"<<chain;
        QTest::keyClick(window,Qt::Key_A,Qt::ControlModifier);for(const auto ch:QByteArray("Keyboard focus probe"))QTest::keyClick(window,ch);QCOMPARE(text->property("text").toString(),QString("Keyboard focus probe"));
        text->setProperty("text","A synthetic local knowledge note α/β");QVERIFY(!reader->hasUnsavedReadingNotes());
        QString historyPath;QDirIterator files(qEnvironmentVariable("LYRA_READER_DOCUMENT_CACHE_DIR"),{"region-conversations-v1.json"},QDir::Files,QDirIterator::Subdirectories);
        while(files.hasNext()){const auto candidate=files.next();QFile record(candidate);if(record.open(QIODevice::ReadOnly) && record.readAll().contains(id.toUtf8())){historyPath=candidate;break;}}QVERIFY(!historyPath.isEmpty());
        QTRY_VERIFY(exportNotes->property("enabled").toBool());auto *exportDialog=window->findChild<QObject *>("readingNotesExportDialog");QVERIFY(exportDialog);
        QVERIFY(QMetaObject::invokeMethod(exportNotes,"clicked"));QTRY_VERIFY(exportDialog->property("visible").toBool());QVERIFY(QMetaObject::invokeMethod(exportDialog,"reject"));QVERIFY(!QFileInfo::exists(scratch.path()+"/reading-notes.md"));
        const auto historyBeforeExport=reader->regionHistory();QFile cached(historyPath);QVERIFY(cached.open(QIODevice::ReadOnly));const auto cacheBytes=cached.readAll();cached.close();
        QVERIFY(QMetaObject::invokeMethod(exportNotes,"clicked"));QTRY_VERIFY(exportDialog->property("visible").toBool());
        // Exercise the real FileDialog accepted callback with a synthetic local destination.
        const auto markdown=scratch.path()+"/reading-notes.md";QVERIFY(exportDialog->setProperty("currentFile",QUrl::fromLocalFile(markdown)));QTRY_COMPARE(exportDialog->property("selectedFile").toUrl(),QUrl::fromLocalFile(markdown));
        QVERIFY(QMetaObject::invokeMethod(exportDialog,"accepted"));QVERIFY(QMetaObject::invokeMethod(exportDialog,"close"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));
        QFile written(markdown);QVERIFY(written.open(QIODevice::ReadOnly));const auto md=written.readAll();written.close();QVERIFY(md.contains("A synthetic local knowledge note"));QVERIFY(!md.contains("data:image"));
        QFile exportedImage(scratch.path()+"/reading-notes-images/region-01.png");QVERIFY(exportedImage.open(QIODevice::ReadOnly));QCOMPARE(exportedImage.readAll(),QByteArray::fromBase64(png.toLatin1()));QCOMPARE(reader->regionHistory(),historyBeforeExport);
        QVERIFY(cached.open(QIODevice::ReadOnly));QCOMPARE(cached.readAll(),cacheBytes);cached.close();QVERIFY(!reader->hasUnsavedChanges());QVERIFY(!reader->hasUnsavedReadingNotes());
        QVERIFY(QMetaObject::invokeMethod(exportNotes,"clicked"));QTRY_VERIFY(exportDialog->property("visible").toBool());const auto resetCopy=scratch.path()+"/reset-owner.md";
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(notes),"exportTo",Q_ARG(QVariant,QUrl::fromLocalFile(resetCopy))));QVERIFY(QMetaObject::invokeMethod(exportDialog,"close"));reader->openFile(QUrl::fromLocalFile(path));
        QCOMPARE(notes->property("exportId").toInt(),0);QVERIFY(!notes->property("exportReader").value<QObject *>());QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(resetCopy),10000);QFile resetFile(resetCopy);QVERIFY(resetFile.open(QIODevice::ReadOnly));QVERIFY(resetFile.readAll().contains("A synthetic local knowledge note"));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openRegionNotes"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(QMetaObject::invokeMethod(notes,"load",Q_ARG(QVariant,id)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(QMetaObject::invokeMethod(exportNotes,"clicked"));QTRY_VERIFY(exportDialog->property("visible").toBool());
        const auto staleExport=scratch.path()+"/stale.md";reader->submit("region_note",{{"id",id},{"text","A synthetic local knowledge note α/β"}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        // A new record changes the reviewed revision even if the selected note stays identical.
        QVERIFY(reader->captureAiRegion(0,{{"x",60},{"y",55},{"width",80},{"height",40}},1));QTRY_VERIFY_WITH_TIMEOUT(!reader->aiRegion().value("image_png").toString().isEmpty(),10000);QVERIFY(reader->saveAiRegionNote());QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);const auto extraId=reader->aiRegion().value("history_id").toString();reader->clearAiRegion();
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(notes),"exportTo",Q_ARG(QVariant,QUrl::fromLocalFile(staleExport))));QVERIFY(QMetaObject::invokeMethod(exportDialog,"reject"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(reader->error().contains("changed"));QVERIFY(!QFileInfo::exists(staleExport));QVERIFY(!reader->hasUnsavedReadingNotes());reader->dismissError();
        reader->submit("region_delete",{{"id",extraId}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        auto *keepRegion=notes->findChild<QObject *>("keepRegionKnowledgeNote");
        auto *savedNotes=window->findChild<QObject *>("aiReadingNotes");QVERIFY(keepRegion && savedNotes);
        QTRY_VERIFY(keepRegion->property("visible").toBool() && keepRegion->property("enabled").toBool());
        const auto readFile=[&](const QString &name) {
            QFile file(name);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
        };
        const auto regionBytes=readFile(historyPath);QVERIFY(!regionBytes.isEmpty());
        QVERIFY(QMetaObject::invokeMethod(keepRegion,"clicked"));
        const auto imported=[&]{return savedNotes->property("note").toMap();};
        QTRY_COMPARE(imported().value("content").toString(),QString("A synthetic local knowledge note α/β"));
        QCOMPARE(imported().value("source_pages").toList(),QVariantList{1});
        const auto importedId=imported().value("id").toString();QVERIFY(!importedId.isEmpty());
        QTRY_COMPARE(reader->pendingCommands(),0);
        QVERIFY(QMetaObject::invokeMethod(savedNotes,"close"));QTRY_VERIFY(!savedNotes->property("visible").toBool());
        const auto keptBytes=readFile(QFileInfo(historyPath).dir().filePath("ai-reading-workspace.json"));QVERIFY(!keptBytes.isEmpty());
        QSignalSpy staleKeep(reader,&ReaderController::commandFinished);
        const auto staleKeepId=reader->submit("ai_reading_keep_region",{{"id",id},{"expected_history_revision","obsolete-keep-fixture"}});
        const auto matchingKeep=[&] {
            QList<QVariantList> results;
            for(const auto &signal:staleKeep)
                if(signal.at(0).toULongLong()==staleKeepId)results.append(signal);
            return results;
        };
        QTRY_COMPARE(matchingKeep().size(),1);
        const auto refusedKeep=matchingKeep().first();QCOMPARE(refusedKeep.at(1).toString(),QString("ai_reading_keep_region"));
        QVERIFY(refusedKeep.at(3).toString().contains("changed"));
        for(const auto &signal:staleKeep)if(signal.at(0).toULongLong()!=staleKeepId)
            qInfo()<<"Concurrent note command completion"<<signal.at(0)<<signal.at(1);
        QCOMPARE(readFile(QFileInfo(historyPath).dir().filePath("ai-reading-workspace.json")),keptBytes);
        QCOMPARE(readFile(historyPath),regionBytes);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openRegionNotes"));QTRY_COMPARE(reader->pendingCommands(),0);
        QVERIFY(QMetaObject::invokeMethod(notes,"load",Q_ARG(QVariant,id)));QTRY_COMPARE(reader->pendingCommands(),0);
        QTRY_VERIFY(keepRegion->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(keepRegion,"clicked"));QTRY_COMPARE(imported().value("id").toString(),importedId);
        QVERIFY(QMetaObject::invokeMethod(savedNotes,"close"));QTRY_VERIFY(!savedNotes->property("visible").toBool());
        QCOMPARE(readFile(QFileInfo(historyPath).dir().filePath("ai-reading-workspace.json")),keptBytes);
        QCOMPARE(readFile(historyPath),regionBytes);
        QCOMPARE(sentinel.requests.size(),0);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openRegionNotes"));QTRY_COMPARE(reader->pendingCommands(),0);
        QVERIFY(QMetaObject::invokeMethod(notes,"load",Q_ARG(QVariant,id)));QTRY_COMPARE(reader->pendingCommands(),0);
        if(qEnvironmentVariableIsSet("LYRA_READER_NOTES_DARK_NARROW")){readerSurfaceForTest(window)->setProperty("appearance","dark");window->resize(700,600);QTRY_VERIFY(notesItem->width()>=240 && notesItem->width()<=dock->width());QTRY_VERIFY(notesItem->mapToScene(QPointF(notesItem->width(),0)).x()<=window->width()+1);}
        const auto snapshot=qEnvironmentVariable("LYRA_READER_NOTES_SNAPSHOT");if(!snapshot.isEmpty()){QTest::qWait(100);QVERIFY(window->grabWindow().save(snapshot));}
        QVERIFY(QMetaObject::invokeMethod(notes,"close"));reader->openFile(QUrl::fromLocalFile(path));QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openRegionNotes"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QCOMPARE(reader->regionHistory().value("entries").toList().size(),1);
        QVERIFY(QMetaObject::invokeMethod(notes,"load",Q_ARG(QVariant,id)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QTRY_COMPARE_WITH_TIMEOUT(toMap(notes->property("detail")).value("knowledgeNote").toString(),QString("A synthetic local knowledge note α/β"),10000);
        QVERIFY(toMap(notes->property("detail")).value("turns").toList().isEmpty());
        auto *back=window->findChild<QObject *>("regionNotesBack");QVERIFY(back && back->property("enabled").toBool());QVERIFY(QMetaObject::invokeMethod(back,"clicked"));QTRY_VERIFY(toMap(notes->property("detail")).isEmpty());QTRY_VERIFY(notesList->isVisible());
        QVERIFY(QMetaObject::invokeMethod(notes,"load",Q_ARG(QVariant,id)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        text->setProperty("text","Draft survives drawer modes and tabs");QVERIFY(reader->hasUnsavedReadingNotes());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openAiWorkspace",Q_ARG(QVariant,"chat")));QVERIFY(!notes->property("visible").toBool());QVERIFY(reader->hasUnsavedReadingNotes());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openRegionNotes"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QTRY_COMPARE(text->property("text").toString(),QString("Draft survives drawer modes and tabs"));
        view.workspace.newTab();QVERIFY(view.workspace.activeReader()!=reader);QVERIFY(!notes->property("visible").toBool());QVERIFY(toMap(notes->property("detail")).isEmpty());QVERIFY(reader->hasUnsavedReadingNotes());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openRegionNotes"));QVERIFY(!notes->property("visible").toBool());
        view.workspace.selectTab(0);QCOMPARE(view.workspace.activeReader(),reader);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openRegionNotes"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QTRY_COMPARE(text->property("text").toString(),QString("Draft survives drawer modes and tabs"));
        auto *discard=window->findChild<QObject *>("discardRegionNoteDraft");QVERIFY(discard);QVERIFY(QMetaObject::invokeMethod(discard,"clicked"));QVERIFY(!reader->hasUnsavedReadingNotes());
        auto *remove=window->findChild<QObject *>("deleteRegionKnowledgeNote");QVERIFY(remove);QVERIFY(QMetaObject::invokeMethod(remove,"clicked"));
        auto *confirm=notes->findChild<QObject *>("deleteRegionNoteConfirmation");QVERIFY(confirm);QTRY_VERIFY(confirm->property("visible").toBool());QVERIFY(QMetaObject::invokeMethod(confirm,"reject"));QCOMPARE(reader->regionHistory().value("entries").toList().size(),1);
        reader->submit("region_delete",{{"id",id}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QCOMPARE(reader->regionHistory().value("entries").toList().size(),0);QTRY_VERIFY(toMap(notes->property("detail")).isEmpty());
        QSaveFile corrupt(historyPath);QVERIFY(corrupt.open(QIODevice::WriteOnly));QCOMPARE(corrupt.write("invalid saved history"),qint64(21));QVERIFY(corrupt.commit());
        reader->openFile(QUrl::fromLocalFile(path));QVERIFY(!readerSurfaceForTest(window)->property("aiPanelVisible").toBool());QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openRegionNotes"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(reader->regionHistory().value("error").toString().contains("could not be read"));
        auto *empty=window->findChild<QObject *>("regionNotesEmpty");QVERIFY(empty);QVERIFY(!empty->property("visible").toBool());QCOMPARE(sentinel.requests.size(),0);QFile preserved(historyPath);QVERIFY(preserved.open(QIODevice::ReadOnly));QCOMPARE(preserved.readAll(),QByteArray("invalid saved history"));

    }

void ReaderChecks::damagedRegionHistoryShowsItsReadablePrefixWithoutAllowingWrites() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());
        const auto path=scratch.filePath("synthetic-protected-history.pdf");
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        const auto old=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");
        const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",old);});
        qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",scratch.filePath("cache").toUtf8());
        MockChatServer sentinel;QVERIFY(sentinel.listen());
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);
        readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",sentinel.baseUrl()},{"model","synthetic-recovery"}});
        view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_COMPARE(reader->pageCount(),1);QTRY_COMPARE(reader->pendingCommands(),0);
        QVERIFY(reader->captureAiRegion(0,{{"x",60},{"y",55},{"width",420},{"height",180}},1));
        QTRY_VERIFY(!reader->aiRegion().value("image_png").toString().isEmpty());
        const auto id=reader->aiRegion().value("history_id").toString();QVERIFY(!id.isEmpty());
        reader->setAiRegionQuestion("A readable saved question");QVERIFY(reader->saveAiRegionNote());
        QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(reader->aiRegion().value("saved").toBool());
        reader->clearAiRegion();
        QDirIterator files(scratch.path(),{"region-conversations-v1.json"},QDir::Files,QDirIterator::Subdirectories);
        QVERIFY(files.hasNext());const auto historyPath=files.next();QVERIFY(!files.hasNext());
        QFile history(historyPath);QVERIFY(history.open(QIODevice::ReadOnly));auto bytes=history.readAll();history.close();
        QVERIFY(bytes.endsWith(']'));bytes.chop(1);bytes+=",{\"id\":";
        QSaveFile damaged(historyPath);QVERIFY(damaged.open(QIODevice::WriteOnly));QCOMPARE(damaged.write(bytes),qint64(bytes.size()));QVERIFY(damaged.commit());
        reader->openFile(QUrl::fromLocalFile(path));QTRY_COMPARE(reader->pageCount(),1);QTRY_COMPARE(reader->pendingCommands(),0);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openRegionNotes"));QTRY_COMPARE(reader->pendingCommands(),0);
        QCOMPARE(reader->regionHistory().value("entries").toList().size(),1);
        QVERIFY(reader->regionHistory().value("writes_blocked").toBool());
        auto *notes=window->findChild<QObject *>("regionNotes");QVERIFY(notes);
        auto *warning=visualItem(window->contentItem(),"regionNotesWarning");QVERIFY(warning);
        QTRY_VERIFY(warning->isVisible());QVERIFY(warning->property("text").toString().contains("read-only"));
        auto *empty=visualItem(window->contentItem(),"regionNotesEmpty");QVERIFY(empty);QVERIFY(!empty->isVisible());
        auto *thumbnail=qobject_cast<CropItem *>(visualItem(window->contentItem(),"regionNoteThumbnail1"));QVERIFY(thumbnail);QTRY_COMPARE(thumbnail->status(),1);
        QVERIFY(QMetaObject::invokeMethod(notes,"load",Q_ARG(QVariant,id)));QTRY_COMPARE(reader->pendingCommands(),0);
        const auto detail=notes->property("detail");
        const auto detailMap=detail.metaType()==QMetaType::fromType<QJSValue>() ? detail.value<QJSValue>().toVariant().toMap() : detail.toMap();
        QCOMPARE(detailMap.value("draftQuestion").toString(),QString("A readable saved question"));
        auto *editor=window->findChild<QObject *>("regionKnowledgeNote");QVERIFY(editor);QVERIFY(editor->property("readOnly").toBool());
        for(const auto *name:{"saveRegionKnowledgeNote","deleteRegionKnowledgeNote","continueRegionConversation"}) {
            auto *action=window->findChild<QObject *>(QString::fromLatin1(name));QVERIFY(action);QVERIFY(!action->property("enabled").toBool());
        }
        QVERIFY(history.open(QIODevice::ReadOnly));QCOMPARE(history.readAll(),bytes);
        QCOMPARE(sentinel.requests.size(),0);QVERIFY(!reader->hasUnsavedReadingNotes());QVERIFY(!reader->hasUnsavedChanges());
    }

void ReaderChecks::interleafGeneratedKnowledgeRequiresSendAndAtomicSave() {
        MockChatServer server;QVERIFY(server.listen());
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("synthetic-interleaf-note.pdf");
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        const auto old=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");
        const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",old);});
        qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",scratch.filePath("cache").toUtf8());
        QFile file(path);QVERIFY(file.open(QIODevice::ReadOnly));const auto original=file.readAll();file.close();
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);
        view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_COMPARE(reader->pageCount(),1);QTRY_COMPARE(reader->pendingCommands(),0);
        const QVariantMap settings{{"baseUrl",server.baseUrl()},{"model","synthetic-interleaf-note"}};
        readerSurfaceForTest(window)->setProperty("aiSettings",settings);
        QVERIFY(reader->captureAiRegion(0,{{"x",60},{"y",55},{"width",420},{"height",180}},1));
        QTRY_VERIFY(!reader->aiRegion().value("image_png").toString().isEmpty());
        const auto region=reader->aiRegion().value("history_id").toString();
        QVERIFY(reader->saveAiRegionNote());QTRY_COMPARE(reader->pendingCommands(),0);
        reader->setAiRegionQuestion("Interpret this synthetic evidence.");
        reader->prepareAiRegion(settings);
        const auto plan=[&]{return reader->aiState().value("plan").toMap();};
        const auto respond=[&](const QString &answer) {server.responses.append({{MockChatServer::delta({{"content",answer}}),QByteArray("data: [DONE]\n\n")},5,200});};
        QTRY_VERIFY(!plan().isEmpty());QTRY_COMPARE(reader->pendingCommands(),0);
        respond("The completed region discussion supports this point.");
        QVERIFY(reader->startAi("local",plan()));QTRY_VERIFY(!reader->aiState().value("running").toBool());
        reader->flushAiRegionNote(false);QTRY_VERIFY(!reader->regionPersistencePending());QTRY_COMPARE(reader->pendingCommands(),0);
        QCOMPARE(server.requests.size(),1);
        auto *card=window->findChild<QObject *>("aiRegionCard");QVERIFY(card);
        auto *preview=card->findChild<QObject *>("prepareAiRegionKnowledge"),*send=card->findChild<QObject *>("sendAiRegion");
        auto *save=card->findChild<QObject *>("saveAiRegionKnowledge"),*shown=card->findChild<QObject *>("aiRegionKnowledge");
        QVERIFY(preview && send && save && shown);
        const auto candidate=[&]{return reader->aiState().value("regionNoteCandidate").toMap();};
        const auto review=[&](int previous,const QString &reply) {
            QVERIFY(QMetaObject::invokeMethod(card,"open"));
            auto *actions=card->findChild<QObject *>("aiRegionActions"),*menu=card->findChild<QObject *>("aiRegionActionMenu");QVERIFY(actions && menu);
            QVERIFY(QMetaObject::invokeMethod(actions,"clicked"));
            QTRY_VERIFY(preview->property("visible").toBool() && preview->property("enabled").toBool());
            QVERIFY(QMetaObject::invokeMethod(preview,"triggered"));QVERIFY(QMetaObject::invokeMethod(menu,"close"));
            QTRY_COMPARE(plan().value("kind").toString(),QString("region_knowledge_note"));
            QTRY_VERIFY(send->property("enabled").toBool());QCOMPARE(server.requests.size(),previous);
            const auto exact=plan().value("parts").toList().first().toMap().value("wire_body").toString().toUtf8();
            QVERIFY(exact.contains("completed region discussion") && !exact.contains("data:image"));
            auto *taskReview=window->findChild<QQuickWindow *>("aiTaskReviewWindow");QVERIFY(taskReview);QTRY_VERIFY(taskReview->isVisible());
            respond(reply);QVERIFY(QMetaObject::invokeMethod(taskReview,"send"));
            QTRY_COMPARE(server.requests.size(),previous+1);
            const auto request=server.requests.last();QCOMPARE(request.mid(request.indexOf("\r\n\r\n")+4),exact);
            QTRY_COMPARE(candidate().value("content").toString(),reply);
            QVERIFY(shown->property("text").toString().contains(reply));
        };
        review(1,"A generated draft.");if(QTest::currentTestFailed())return;
        QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(reader->aiRegion().value("knowledge_note").toString().isEmpty());

        ReaderController other;other.openFile(QUrl::fromLocalFile(path));QTRY_COMPARE(other.pageCount(),1);QTRY_COMPARE(other.pendingCommands(),0);
        const auto completed=[](const QSignalSpy &spy,quint64 id) {
            for(const auto &row:spy)if(row[0].toULongLong()==id)return row;
            return QVariantList{};
        };
        QSignalSpy otherFinished(&other,&ReaderController::commandFinished);
        const auto localEdit=other.submit("region_note",{{"id",region},{"text","Newer local knowledge note."}});
        QTRY_VERIFY(!completed(otherFinished,localEdit).isEmpty());
        QVERIFY(completed(otherFinished,localEdit)[3].toString().isEmpty());
        QVERIFY(QMetaObject::invokeMethod(save,"clicked"));QTRY_COMPARE(reader->pendingCommands(),0);
        QTRY_VERIFY(reader->aiState().value("status").toString().contains("changed"));
        QCOMPARE(candidate().value("content").toString(),QString("A generated draft."));
        QCOMPARE(server.requests.size(),2);

        QVERIFY(QMetaObject::invokeMethod(card,"close"));reader->openFile(QUrl::fromLocalFile(path));
        QTRY_COMPARE(reader->pageCount(),1);QTRY_COMPARE(reader->pendingCommands(),0);
        reader->submit("region_list");QTRY_COMPARE(reader->pendingCommands(),0);
        QVERIFY(reader->reopenAiRegion(region,reader->regionHistory().value("revision").toString()));
        QTRY_COMPARE(reader->aiRegion().value("knowledge_note").toString(),QString("Newer local knowledge note."));
        review(2,"The reviewed final local knowledge note.");if(QTest::currentTestFailed())return;
        QVERIFY(QMetaObject::invokeMethod(save,"clicked"));
        QTRY_COMPARE(reader->aiRegion().value("knowledge_note").toString(),QString("The reviewed final local knowledge note."));
        QTRY_VERIFY(candidate().isEmpty());
        QVERIFY(file.open(QIODevice::ReadOnly));QCOMPARE(file.readAll(),original);
        QCOMPARE(server.requests.size(),3);

        const auto longNote=QStringLiteral("Synthetic prior note paragraph. ").repeated(8400);
        QSignalSpy saveLong(reader,&ReaderController::commandFinished);
        const auto accepted=reader->submit("region_note",{{"id",region},{"text",longNote}});
        QTRY_VERIFY(!completed(saveLong,accepted).isEmpty());
        QVERIFY(completed(saveLong,accepted)[3].toString().isEmpty());
        QTRY_VERIFY(preview->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(preview,"clicked"));
        QTRY_VERIFY(plan().value("parts").toList().size()>1);QTRY_COMPARE(reader->pendingCommands(),0);
        QCOMPARE(server.requests.size(),3);
        const auto sectional=plan();
        QList<QByteArray> expected;
        int number=1;
        for(const auto &part:sectional.value("parts").toList()) {
            expected.append(part.toMap().value("wire_body").toString().toUtf8());
            respond(QString("Reviewed section note %1.").arg(number++));
        }
        QVERIFY(QMetaObject::invokeMethod(send,"clicked"));
        auto *taskReview=window->findChild<QQuickWindow *>("aiTaskReviewWindow");QVERIFY(taskReview);QTRY_VERIFY(taskReview->isVisible());QCOMPARE(server.requests.size(),3);QVERIFY(QMetaObject::invokeMethod(taskReview,"send"));
        QTRY_VERIFY(plan().value("consolidation").toBool());
        QTRY_COMPARE(reader->pendingCommands(),0);
        QCOMPARE(server.requests.size(),3+expected.size());
        for(qsizetype i=0;i<expected.size();++i) {
            const auto request=server.requests.at(3+i);
            QCOMPARE(request.mid(request.indexOf("\r\n\r\n")+4),expected.at(i));
        }
        QVERIFY(candidate().isEmpty());QVERIFY(!reader->startAi("local",sectional));
        const auto finalBody=plan().value("parts").toList().first().toMap().value("wire_body").toString().toUtf8();
        QVERIFY(finalBody.contains("Reviewed section note 1.") && finalBody.contains("Reviewed section note 2."));
        QVERIFY(!finalBody.contains("Synthetic prior note paragraph."));
        respond("One combined candidate after the separate approval.");
        QVERIFY(QMetaObject::invokeMethod(send,"clicked"));
        QTRY_VERIFY(taskReview->isVisible());QCOMPARE(server.requests.size(),3+expected.size());QVERIFY(QMetaObject::invokeMethod(taskReview,"send"));
        QTRY_COMPARE(candidate().value("content").toString(),QString("One combined candidate after the separate approval."));
        QCOMPARE(server.requests.size(),4+expected.size());const auto finalRequest=server.requests.last();
        QCOMPARE(finalRequest.mid(finalRequest.indexOf("\r\n\r\n")+4),finalBody);
        QSignalSpy readBeforeSave(reader,&ReaderController::commandFinished);
        const auto pending=reader->submit("region_get",{{"id",region}});
        QTRY_VERIFY(!completed(readBeforeSave,pending).isEmpty());
        QCOMPARE(completed(readBeforeSave,pending)[2].toMap().value("knowledgeNote").toString(),longNote);
    }

void ReaderChecks::readingThoughtsAutosaveBelongsToTheReaderAndKeepsLateNativeInput() {
        QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Required property).*"));
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("native-thoughts.pdf");
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        const auto previous=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",previous);});
        qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",scratch.filePath("cache").toUtf8());
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);window->resize(1000,800);
        view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());
        QVERIFY(reader->captureAiRegion(0,{{"x",60},{"y",55},{"width",420},{"height",180}},1));
        QTRY_VERIFY(!reader->aiRegion().value("image_png").toString().isEmpty());
        QTRY_VERIFY(!reader->hasUnsavedReadingNotes() && !reader->regionPersistencePending() && !reader->pendingCommands());
        const auto region=reader->aiRegion().value("history_id").toString();
        QVERIFY(reader->setRegionNoteDraft(region,"Ideas stay separate from personal thoughts."));QVERIFY(reader->saveRegionNoteDraft());QTRY_COMPARE(reader->pendingCommands(),0);
        QSignalSpy kept(reader,&ReaderController::commandFinished);
        const auto keep=reader->submit("ai_reading_keep_region",{{"id",region},{"expected_history_revision",reader->regionHistory().value("revision")}});
        QTRY_VERIFY(std::any_of(kept.cbegin(),kept.cend(),[&](const auto &row){return row[0].toULongLong()==keep;}));
        QString id;for(const auto &row:kept)if(row[0].toULongLong()==keep){QVERIFY2(row[3].toString().isEmpty(),qPrintable(row[3].toString()));id=row[2].toMap().value("id").toString();}QVERIFY(!id.isEmpty());
        QSignalSpy seed(reader,&ReaderController::commandFinished);const auto seedId=reader->submit("ai_reading_note",{{"id",id}});
        QTRY_VERIFY(std::any_of(seed.cbegin(),seed.cend(),[&](const auto &row){return row[0].toULongLong()==seedId;}));
        QString version;for(const auto &row:seed)if(row[0].toULongLong()==seedId){QVERIFY(row[3].toString().isEmpty());version=row[2].toMap().value("modified").toString();}QVERIFY(!version.isEmpty());
        const QString legacy=QString::fromUtf8("Legacy\r\nNBSP\u00a0and\u2029paragraph\u2028lines");
        QVERIFY(reader->setReadingNoteDraft({{"id",id},{"expected_modified",version},{"thoughts",legacy}}));QVERIFY(reader->saveReadingNoteDraft());
        QTRY_VERIFY(!reader->hasUnsavedReadingNotes() && !reader->pendingCommands());
        auto *sidebar=visualItem(window->contentItem(),"readingNotesSidebar");QVERIFY(sidebar);
        const auto open=[&] {
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openReadingNotes"));QTRY_COMPARE(reader->pendingCommands(),0);
            QQuickItem *row=nullptr;QTRY_VERIFY((row=visualItem(sidebar,"aiReadingNoteRow0")));
            QVERIFY(QMetaObject::invokeMethod(row,"clicked"));QTRY_COMPARE(sidebar->property("note").toMap().value("id").toString(),id);
        };
        open();if(QTest::currentTestFailed())return;
        auto *input=visualItem(sidebar,"aiReadingNoteInlineThoughts"),*editor=visualItem(sidebar,"aiReadingThoughts");QVERIFY(input && editor);
        QTRY_COMPARE(qRound(editor->height()),112);QVERIFY(!input->property("readOnly").toBool());
        QCOMPARE(sidebar->property("note").toMap().value("thoughts").toString(),legacy);
        QCOMPARE(input->property("text").toString(),reader->nativeReadingEditorText(legacy));
        input->forceActiveFocus();QVERIFY(QMetaObject::invokeMethod(sidebar,"finishInput"));
        QVERIFY(!reader->hasUnsavedReadingNotes());QTest::qWait(550);QVERIFY(!reader->hasUnsavedReadingNotes());
        QCOMPARE(sidebar->property("note").toMap().value("thoughts").toString(),legacy);
        QTest::keyClick(window,Qt::Key_A,Qt::ControlModifier);QTest::keyClick(window,Qt::Key_Backspace);
        const auto type=[&](const QByteArray &value){for(const char key:value)QTest::keyClick(window,key);};
        const auto evidence=qEnvironmentVariable("LYRA_READER_AI_REFERENCE_EVIDENCE");
        window->resize(700,600);auto *detail=visualItem(sidebar,"aiReadingNoteDetailScroll"),*inner=visualItem(sidebar,"aiReadingThoughtsScroll");QVERIFY(detail && inner);
        auto *outer=detail->property("contentItem").value<QQuickItem *>();QVERIFY(outer);
        QTRY_VERIFY(outer->property("contentHeight").toDouble()>outer->height()+40);
        const double beforeWheel=outer->property("contentY").toDouble();
        QVERIFY(QMetaObject::invokeMethod(inner,"applyReadingWheel",Q_ARG(QVariant,0),Q_ARG(QVariant,100)));
        QTRY_VERIFY(outer->property("contentY").toDouble()>beforeWheel+30);
        input->forceActiveFocus();type("Owned through panel close");
        auto *update=visualItem(sidebar,"previewAiReadingNoteUpdate");QVERIFY(update);QVERIFY(!update->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(sidebar,"beginUpdate"));QVERIFY(!sidebar->property("reviewing").toBool());
        QVERIFY(QMetaObject::invokeMethod(sidebar,"copyAll"));
        if(QGuiApplication::platformName()=="offscreen")QVERIFY(QGuiApplication::clipboard()->text().endsWith("Owned through panel close"));
        QCOMPARE(reader->readingNoteDraft().value("thoughts").toString(),QString("Owned through panel close"));QVERIFY(reader->readingNoteAutomatic());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showAiPanel",Q_ARG(QVariant,false)));QVERIFY(reader->hasUnsavedReadingNotes());
        const auto secondPath=scratch.filePath("independent-thoughts-owner.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/narrative-citation.pdf",secondPath));
        view.workspace.openFile(QUrl::fromLocalFile(secondPath));auto *other=view.workspace.activeReader();QVERIFY(other!=reader);
        QTRY_VERIFY(!other->loading() && other->pageCount()>0 && !other->pendingCommands());
        QTRY_VERIFY(!reader->hasUnsavedReadingNotes() && !reader->regionPersistencePending());QVERIFY(other->readingNoteDraft().isEmpty());
        view.workspace.selectTab(0);QTRY_COMPARE(view.workspace.activeReader(),reader);
        open();if(QTest::currentTestFailed())return;
        QCOMPARE(input->property("text").toString(),QString("Owned through panel close"));
        QVERIFY(!input->property("canUndo").toBool() && !input->property("canRedo").toBool());
        input->forceActiveFocus();QTest::keyClick(window,Qt::Key_End,Qt::ControlModifier);type(" / snapshot");
        reader->flushReadingNoteThoughts();QVERIFY(reader->readingNoteSaving());
        type(" / late");
        const auto late=input->property("text").toString();QVERIFY(late.endsWith(" / late"));
        QTRY_VERIFY(!reader->hasUnsavedReadingNotes() && !reader->readingNoteSaving());
        QCOMPARE(input->property("text").toString(),late);QCOMPARE(sidebar->property("note").toMap().value("thoughts").toString(),late);
        QTest::keyClick(window,Qt::Key_Z,Qt::ControlModifier);QVERIFY(input->property("text").toString()!=late);
        QTRY_VERIFY(!reader->hasUnsavedReadingNotes());
        const auto returnedBaseline=input->property("text").toString();
        type(" temporary snapshot");reader->flushReadingNoteThoughts();QVERIFY(reader->readingNoteSaving());
        QTest::keyClick(window,Qt::Key_A,Qt::ControlModifier);
        if(returnedBaseline.isEmpty())QTest::keyClick(window,Qt::Key_Backspace);
        else {QInputMethodEvent returnToSaved;returnToSaved.setCommitString(returnedBaseline);QCoreApplication::sendEvent(input,&returnToSaved);}
        QCOMPARE(input->property("text").toString(),returnedBaseline);QCOMPARE(reader->readingNoteDraft().value("thoughts").toString(),returnedBaseline);
        QTRY_VERIFY(!reader->hasUnsavedReadingNotes());QCOMPARE(sidebar->property("note").toMap().value("thoughts").toString(),returnedBaseline);
        // A save result updates the baseline without replacing native marked text.
        type(" composition");reader->flushReadingNoteThoughts();QVERIFY(reader->readingNoteSaving());
        QInputMethodEvent composing(QString::fromUtf8("中"),{});QCoreApplication::sendEvent(input,&composing);
        QVERIFY(input->property("inputMethodComposing").toBool());
        QTRY_VERIFY(!reader->readingNoteSaving());QVERIFY(input->property("inputMethodComposing").toBool());
        QInputMethodEvent committed;committed.setCommitString(QString::fromUtf8("中"));QCoreApplication::sendEvent(input,&committed);
        QTRY_VERIFY(!input->property("inputMethodComposing").toBool());QTRY_VERIFY(!reader->hasUnsavedReadingNotes());
        QVERIFY(input->property("text").toString().endsWith(QString::fromUtf8("中")));
        if(!evidence.isEmpty())QVERIFY(window->grabWindow().save(evidence+"-thoughts-native-saved.png"));
        QCOMPARE(sidebar->property("entries").toList().first().toMap().value("thoughts").toString(),input->property("text").toString());
        QVERIFY(!sidebar->property("entries").toList().first().toMap().contains("source"));
        QString cachePath;QByteArray baseline;
        QDirIterator files(scratch.filePath("cache"),{"ai-reading-workspace.json"},QDir::Files,QDirIterator::Subdirectories);
        while(files.hasNext()){QFile f(files.next());QVERIFY(f.open(QIODevice::ReadOnly));const auto bytes=f.readAll();if(bytes.contains(id.toUtf8())){cachePath=f.fileName();baseline=bytes;break;}}
        QVERIFY(!cachePath.isEmpty());auto archive=QJsonDocument::fromJson(baseline).object();auto records=archive.value("records").toArray();bool advanced=false;
        for(qsizetype i=0;i<records.size();++i){auto record=records[i].toObject();if(record.value("id").toString()!=id)continue;
            const auto version=record.value("modified").toDouble();QVERIFY(version>0 && version<9007199254740990.0);
            record.insert("modified",version+1);records[i]=record;advanced=true;break;}
        QVERIFY(advanced);archive.insert("records",records);const auto external=QJsonDocument(archive).toJson();
        {QSaveFile f(cachePath);QVERIFY(f.open(QIODevice::WriteOnly));QCOMPARE(f.write(external),external.size());QVERIFY(f.commit());}
        type(" protected failure");reader->flushReadingNoteThoughts();
        QTRY_VERIFY(!reader->readingNoteSaveError().isEmpty());QVERIFY(reader->hasUnsavedReadingNotes());
        const auto protectedText=input->property("text").toString();QCOMPARE(reader->readingNoteDraft().value("thoughts").toString(),protectedText);
        auto *retry=visualItem(sidebar,"retryAiReadingThoughts");QVERIFY(retry);
        const auto retryVisible=[&]{return retry->mapToItem(outer,QPointF()).y()>=-1 && retry->mapToItem(outer,QPointF(0,retry->height())).y()<=outer->height()+1;};
        const auto geometry=[&]{return QString("retry-y=%1 h=%2 outer-y=%3 h=%4 content=%5 action-y=%6 action-h=%7 epoch=%8")
            .arg(retry->mapToItem(outer,QPointF()).y()).arg(retry->height()).arg(outer->property("contentY").toDouble()).arg(outer->height())
            .arg(outer->property("contentHeight").toDouble()).arg(retry->parentItem()->y()).arg(retry->parentItem()->height()).arg(detail->property("interactionEpoch").toInt());};
        const bool revealed=QTest::qWaitFor(retryVisible,5000);const auto beforeReveal=geometry();
        if(!revealed){
            qInfo()<<"thoughts error reveal before diagnostic"<<beforeReveal;
            if(!evidence.isEmpty())QVERIFY(window->grabWindow().save(evidence+"-thoughts-reveal-before.png"));
            QVERIFY(QMetaObject::invokeMethod(sidebar,"revealThoughtsFailure"));QTest::qWait(100);
            qInfo()<<"thoughts error reveal after explicit diagnostic"<<geometry();
            if(!evidence.isEmpty())QVERIFY(window->grabWindow().save(evidence+"-thoughts-reveal-after.png"));
        }
        QVERIFY2(revealed,qPrintable(beforeReveal));
        QVERIFY(!window->close());QVERIFY(window->isVisible());
        if(!evidence.isEmpty())QVERIFY(window->grabWindow().save(evidence+"-thoughts-protected-failure.png"));
        QSignalSpy noRetry(reader,&ReaderController::readingNoteAutosaveFinished);QTest::qWait(650);QCOMPARE(noRetry.size(),0);
        {QFile f(cachePath);QVERIFY(f.open(QIODevice::ReadOnly));QCOMPARE(f.readAll(),external);}
        const auto displayedBeforeFailure=sidebar->property("note").toMap();
        input->forceActiveFocus();QTest::keyClick(window,Qt::Key_A,Qt::ControlModifier);
        QInputMethodEvent oldBaseline;oldBaseline.setCommitString(displayedBeforeFailure.value("thoughts").toString());QCoreApplication::sendEvent(input,&oldBaseline);
        QVERIFY(reader->hasUnsavedReadingNotes() && !reader->readingNoteSaveError().isEmpty());
        QTest::keyClick(window,Qt::Key_A,Qt::ControlModifier);QInputMethodEvent recoverText;recoverText.setCommitString(protectedText);QCoreApplication::sendEvent(input,&recoverText);
        // A missing/unreadable detail still offers its Reader-owned draft as
        // exact plain text; it must not depend on loading the old record again.
        QVERIFY(sidebar->setProperty("note",QVariant()));
        auto *copyDetached=visualItem(sidebar,"copyDetachedReadingThoughts");QVERIFY(copyDetached);QTRY_VERIFY(copyDetached->isVisible());
        QVERIFY(QMetaObject::invokeMethod(copyDetached,"clicked"));
        if(QGuiApplication::platformName()=="offscreen")QCOMPARE(QGuiApplication::clipboard()->text(),protectedText);
        QVERIFY(QMetaObject::invokeMethod(sidebar,"displayNote",Q_ARG(QVariant,displayedBeforeFailure)));
        QTRY_COMPARE(input->property("text").toString(),protectedText);
        {QSaveFile f(cachePath);QVERIFY(f.open(QIODevice::WriteOnly));QCOMPARE(f.write(baseline),baseline.size());QVERIFY(f.commit());}
        QVERIFY(reader->saveReadingNoteDraft());QTRY_VERIFY(!reader->hasUnsavedReadingNotes());QVERIFY(reader->readingNoteSaveError().isEmpty());
        QCOMPARE(input->property("text").toString(),protectedText);
        // Discard reloads a concurrent saved value without rewriting its bytes,
        // including when the detail is temporarily unavailable and input held focus.
        QByteArray concurrentBytes;const QString concurrentThoughts="A different window saved these thoughts.";
        {QFile f(cachePath);QVERIFY(f.open(QIODevice::ReadOnly));archive=QJsonDocument::fromJson(f.readAll()).object();records=archive.value("records").toArray();}
        advanced=false;for(qsizetype i=0;i<records.size();++i){auto record=records[i].toObject();if(record.value("id").toString()!=id)continue;
            record.insert("modified",record.value("modified").toDouble()+1);record.insert("thoughts",concurrentThoughts);records[i]=record;advanced=true;break;}
        QVERIFY(advanced);archive.insert("records",records);concurrentBytes=QJsonDocument(archive).toJson();
        {QSaveFile f(cachePath);QVERIFY(f.open(QIODevice::WriteOnly));QCOMPARE(f.write(concurrentBytes),concurrentBytes.size());QVERIFY(f.commit());}
        input->forceActiveFocus();type(" abandon this local delta");reader->flushReadingNoteThoughts();QTRY_VERIFY(!reader->readingNoteSaveError().isEmpty());
        QVERIFY(sidebar->setProperty("note",QVariant()));auto *discardDetached=visualItem(sidebar,"discardDetachedReadingThoughts");QVERIFY(discardDetached);
        QTRY_VERIFY(discardDetached->isVisible());QVERIFY(QMetaObject::invokeMethod(discardDetached,"clicked"));
        QTRY_VERIFY(!reader->hasUnsavedReadingNotes() && !reader->pendingCommands());
        QTRY_COMPARE(sidebar->property("note").toMap().value("thoughts").toString(),concurrentThoughts);
        QTRY_COMPARE(input->property("text").toString(),concurrentThoughts);
        {QFile f(cachePath);QVERIFY(f.open(QIODevice::ReadOnly));QCOMPARE(f.readAll(),concurrentBytes);}
        input->forceActiveFocus();QTest::keyClick(window,Qt::Key_End,Qt::ControlModifier);QTest::keyClick(window,Qt::Key_Return);type("Close flushes the latest thoughts.");
        const auto closingText=input->property("text").toString();QVERIFY(closingText.contains('\n'));QVERIFY(reader->hasUnsavedReadingNotes());
        QVERIFY(!window->close());QTRY_VERIFY(!window->isVisible());
        ReaderController reopened;reopened.openFile(QUrl::fromLocalFile(path));QTRY_VERIFY(!reopened.loading() && reopened.pageCount()==1 && !reopened.pendingCommands());
        QSignalSpy read(&reopened,&ReaderController::commandFinished);const auto query=reopened.submit("ai_reading_note",{{"id",id}});
        QTRY_VERIFY(std::any_of(read.cbegin(),read.cend(),[&](const auto &row){return row[0].toULongLong()==query;}));
        for(const auto &row:read)if(row[0].toULongLong()==query){QVERIFY2(row[3].toString().isEmpty(),qPrintable(row[3].toString()));QCOMPARE(row[2].toMap().value("thoughts").toString(),closingText);QCOMPARE(row[2].toMap().value("content").toString(),QString("Ideas stay separate from personal thoughts."));}
    }

void ReaderChecks::regionPreviewWaitsForConcurrentLocalReadsWithoutSending() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("region-local-read.pdf");
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());
        QVERIFY(reader->captureAiRegion(0,{{"x",60},{"y",55},{"width",420},{"height",180}},1));
        QTRY_VERIFY(!reader->aiRegion().value("image_png").toString().isEmpty());
        QTRY_VERIFY(!reader->hasUnsavedReadingNotes() && !reader->regionPersistencePending() && !reader->pendingCommands());
        const auto id=reader->aiRegion().value("history_id").toString();QVERIFY(!id.isEmpty());
        bool injected=false;
        const auto connection=connect(reader,&ReaderController::regionHistoryChanged,reader,[&] {
            if(injected)return;
            injected=true;
            // A visible local history consumer can enqueue a read synchronously
            // when the saved snapshot is published, before preview continuation.
            QVERIFY(reader->submit("region_get",{{"id",id}}));
        });
        const QVariantMap settings{{"baseUrl","http://127.0.0.1:1/v1"},{"model","synthetic-no-send"}};
        const QString question="Keep the explicitly requested preview after a local history read.";
        reader->setAiRegionQuestion(question);reader->prepareAiRegion(settings);
        QTRY_VERIFY(injected);QTRY_COMPARE(reader->pendingCommands(),0);
        QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("plan").toMap().isEmpty(),3000);
        const auto plan=reader->aiState().value("plan").toMap();
        QCOMPARE(plan.value("action").toString(),QString("RegionQuestion"));
        const auto parts=plan.value("parts").toList();QCOMPARE(parts.size(),1);
        QVERIFY(parts.first().toMap().value("wire_body").toString().contains(question));
        QVERIFY(!reader->aiState().value("running").toBool() && !reader->aiState().value("planSent").toBool());
        disconnect(connection);
    }

void ReaderChecks::interleafKnowledgeImportsWithoutSendingAndDefersToNativeNoteEdits_data() {
        QTest::addColumn<bool>("dark");
        QTest::newRow("wide-light")<<false;QTest::newRow("narrow-dark")<<true;
    }

void ReaderChecks::interleafKnowledgeImportsWithoutSendingAndDefersToNativeNoteEdits() {
        QFETCH(bool,dark);
        QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Required property|Unable to assign).*"));
        QTemporaryDir scratch;QVERIFY(scratch.isValid());
        const auto path=scratch.filePath("interleaf-import.pdf");
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        const auto previous=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");
        const auto restore=qScopeGuard([previous]{if(previous.isNull())qunsetenv("LYRA_READER_DOCUMENT_CACHE_DIR");else qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",previous);});
        qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",scratch.filePath("cache").toUtf8());
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);
        const auto size=dark?QSize(700,600):QSize(1200,820);window->setMaximumSize(size);window->resize(size);
        readerSurfaceForTest(window)->setProperty("appearance",dark?"dark":"light");
        view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());
        QSignalSpy imported(reader,&ReaderController::readingNotesSynced),commands(reader,&ReaderController::commandFinished);
        QVERIFY(reader->captureAiRegion(0,{{"x",60},{"y",55},{"width",420},{"height",180}},1));
        QTRY_VERIFY(!reader->aiRegion().value("image_png").toString().isEmpty());
        QTRY_VERIFY(!reader->hasUnsavedReadingNotes() && !reader->regionPersistencePending() && !reader->pendingCommands());
        const auto region=reader->aiRegion().value("history_id").toString();QVERIFY(!region.isEmpty());
        QVERIFY(reader->setRegionNoteDraft(region,"Original Interleaf ideas."));QVERIFY(reader->saveRegionNoteDraft());
        QTRY_VERIFY(!imported.isEmpty() && !reader->pendingCommands());
        QCOMPARE(imported.last()[0].toMap().value("created").toInt(),1);QVERIFY(imported.last()[1].toString().isEmpty());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openReadingNotes"));auto *notes=visualItem(window->contentItem(),"readingNotesSidebar");QVERIFY(notes);
        QTRY_COMPARE(notes->property("entries").toList().size(),1);QTRY_COMPARE(reader->pendingCommands(),0);
        QVERIFY(QMetaObject::invokeMethod(notes,"read",Q_ARG(QVariant,0)));
        QTRY_VERIFY(!notes->property("note").toMap().value("id").toString().isEmpty());
        QTRY_COMPARE(reader->pendingCommands(),0);
        auto note=notes->property("note").toMap();const auto id=note.value("id").toString();
        QCOMPARE(note.value("content").toString(),QString("Original Interleaf ideas."));
        QVERIFY(!note.value("source").toMap().value("excerpt").toString().isEmpty());
        QVERIFY(reader->setReadingNoteThoughts(id,note.value("modified").toString(),"Personal thoughts stay here."));
        reader->flushReadingNoteThoughts();
        QTRY_VERIFY(!reader->hasUnsavedReadingNotes() && !reader->pendingCommands());
        QTRY_COMPARE(notes->property("note").toMap().value("thoughts").toString(),QString("Personal thoughts stay here."));
        auto *sourceDisclosure=visualItem(notes,"expandAiReadingNoteSource");QVERIFY(sourceDisclosure);
        QVERIFY(QMetaObject::invokeMethod(sourceDisclosure,"clicked"));QVERIFY(sourceDisclosure->property("expanded").toBool());
        sourceDisclosure->forceActiveFocus();
        const auto beforeLive=imported.size();
        QVERIFY(reader->setRegionNoteDraft(region,"An intermediate knowledge update."));QVERIFY(reader->saveRegionNoteDraft());
        QTRY_VERIFY(imported.size()>beforeLive && !reader->pendingCommands());
        QTRY_COMPARE(notes->property("note").toMap().value("suggestion").toMap().value("content").toString(),QString("An intermediate knowledge update."));
        QCOMPARE(notes->property("note").toMap().value("id").toString(),id);
        QVERIFY(sourceDisclosure->property("expanded").toBool());QVERIFY(sourceDisclosure->hasActiveFocus());
        const auto beforeDraftOnly=imported.size();reader->setAiRegionQuestion("Unsent draft only");
        reader->flushAiRegionNote();QTRY_VERIFY(!reader->regionPersistencePending() && !reader->pendingCommands());QTest::qWait(80);
        QCOMPARE(imported.size(),beforeDraftOnly);
        QVERIFY(QMetaObject::invokeMethod(notes,"beginEditing"));QVERIFY(notes->property("editing").toBool());
        auto *editor=visualItem(notes,"aiReadingNoteContentEditor");QVERIFY(editor);
        editor->forceActiveFocus();QTRY_VERIFY(editor->hasActiveFocus());
        QTest::keyClick(window,Qt::Key_A,Qt::ControlModifier);
        for(const char key:QByteArray("Unfinished manual ideas"))QTest::keyClick(window,key);
        QTRY_VERIFY(reader->hasUnsavedReadingNotes());
        const auto count=imported.size();
        QVERIFY(reader->setRegionNoteDraft(region,"New saved knowledge for review."));QVERIFY(reader->saveRegionNoteDraft());
        QTRY_COMPARE(reader->pendingCommands(),0);QTest::qWait(80);
        QCOMPARE(imported.size(),count);QCOMPARE(editor->property("text").toString(),QString("Unfinished manual ideas"));
        QVERIFY(QMetaObject::invokeMethod(notes,"cancelEditing"));
        QTRY_VERIFY(imported.size()>count && !reader->pendingCommands());
        QTRY_COMPARE(notes->property("entries").toList().size(),1);
        QTRY_VERIFY(!notes->property("command").toULongLong());
        if(notes->property("note").toMap().isEmpty())QVERIFY(QMetaObject::invokeMethod(notes,"read",Q_ARG(QVariant,0)));
        QTRY_COMPARE(notes->property("note").toMap().value("suggestion").toMap().value("content").toString(),QString("New saved knowledge for review."));
        note=notes->property("note").toMap();
        QCOMPARE(note.value("id").toString(),id);QCOMPARE(note.value("content").toString(),QString("Original Interleaf ideas."));
        QCOMPARE(note.value("thoughts").toString(),QString("Personal thoughts stay here."));
        QString historyPath;QDirIterator files(scratch.filePath("cache"),{"region-conversations-v1.json"},QDir::Files,QDirIterator::Subdirectories);
        if(files.hasNext())historyPath=files.next();QVERIFY(!historyPath.isEmpty());
        QByteArray history;{QFile file(historyPath);QVERIFY(file.open(QIODevice::ReadOnly));history=file.readAll();}
        const auto beforeError=imported.size();
        {QSaveFile file(historyPath);QVERIFY(file.open(QIODevice::WriteOnly));QVERIFY(file.write("invalid synthetic history")>0);QVERIFY(file.commit());}
        QVERIFY(reader->requestReadingNotesSync());QTRY_VERIFY(imported.size()>beforeError && !reader->pendingCommands());
        QVERIFY(!imported.last()[1].toString().isEmpty());
        auto *warning=visualItem(notes,"aiReadingNotesImportWarning");QVERIFY(warning && warning->isVisible());
        QCOMPARE(notes->property("note").toMap().value("thoughts").toString(),QString("Personal thoughts stay here."));
        const auto evidence=qEnvironmentVariable("LYRA_READER_AI_REFERENCE_EVIDENCE");
        if(!evidence.isEmpty())QVERIFY(window->grabWindow().save(evidence+(dark?"-import-dark-warning.png":"-import-light-warning.png")));
        {QSaveFile file(historyPath);QVERIFY(file.open(QIODevice::WriteOnly));QCOMPARE(file.write(history),history.size());QVERIFY(file.commit());}
        const auto beforeRetry=imported.size();auto *retry=visualItem(notes,"retryAiReadingNotesImport");QVERIFY(retry && retry->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(retry,"clicked"));
        QTRY_VERIFY(imported.size()>beforeRetry && !reader->pendingCommands());
        QVERIFY(imported.last()[1].toString().isEmpty());QVERIFY(reader->readingNotesSyncWarning().isEmpty());
        for(const auto &row:commands) {
            const auto operation=row[1].toString();
            QVERIFY(operation!="ai_start" && operation!="ai_note_start" && operation!="ai_prepare" && operation!="ai_region_prepare");
        }
    }

void ReaderChecks::readingNoteSourcesRestoreOnlyVerifiedLocalConversations_data() {
        QTest::addColumn<bool>("dark");
        QTest::newRow("wide-light")<<false;QTest::newRow("narrow-dark")<<true;
    }

void ReaderChecks::readingNoteSourcesRestoreOnlyVerifiedLocalConversations() {
        QFETCH(bool,dark);
        QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Required property|Unable to assign).*"));
        MockChatServer server;QVERIFY(server.listen());QTemporaryDir scratch;QVERIFY(scratch.isValid());
        const auto path=scratch.filePath("synthetic-note-source.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        const auto previous=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",previous);});
        qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",scratch.filePath("cache").toUtf8());
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);const auto size=dark?QSize(700,600):QSize(1200,820);
        window->setMaximumSize(size);window->resize(size);readerSurfaceForTest(window)->setProperty("appearance",dark?"dark":"light");
        readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","local-fixture"}});
        view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());
        QVERIFY(reader->captureAiRegion(0,{{"x",60},{"y",55},{"width",420},{"height",180}},1));
        QTRY_VERIFY(!reader->aiRegion().value("image_png").toString().isEmpty());
        QTRY_VERIFY(!reader->hasUnsavedReadingNotes() && !reader->regionPersistencePending() && !reader->pendingCommands());
        const auto region=reader->aiRegion().value("history_id").toString(),frozenPng=reader->aiRegion().value("image_png").toString();
        QVERIFY(reader->setRegionNoteDraft(region,"Synthetic saved region ideas."));QVERIFY(reader->saveRegionNoteDraft());QTRY_COMPARE(reader->pendingCommands(),0);
        QSignalSpy kept(reader,&ReaderController::commandFinished);const auto keep=reader->submit("ai_reading_keep_region",{{"id",region},{"expected_history_revision",reader->regionHistory().value("revision")}});
        QTRY_VERIFY(std::any_of(kept.cbegin(),kept.cend(),[&](const auto &row){return row[0].toULongLong()==keep;}));
        QString regionNote;for(const auto &row:kept)if(row[0].toULongLong()==keep){QVERIFY(row[3].toString().isEmpty());regionNote=row[2].toMap().value("id").toString();}QVERIFY(!regionNote.isEmpty());
        QVERIFY(reader->captureAiRegion(0,{{"x",70},{"y",240},{"width",300},{"height",90}},1));
        QTRY_VERIFY(!reader->aiRegion().value("image_png").toString().isEmpty() && !reader->aiRegion().value("history_id").toString().isEmpty());
        QTRY_VERIFY(!reader->hasUnsavedReadingNotes() && !reader->regionPersistencePending() && !reader->pendingCommands());
        QVERIFY(reader->aiRegion().value("history_id").toString()!=region);
        QString workspacePath,historyPath;
        QDirIterator files(scratch.filePath("cache"),{"ai-reading-workspace.json","region-conversations-v1.json"},QDir::Files,QDirIterator::Subdirectories);
        while(files.hasNext()){const auto file=files.next();if(file.endsWith("ai-reading-workspace.json"))workspacePath=file;else historyPath=file;}
        QVERIFY(!workspacePath.isEmpty() && !historyPath.isEmpty());
        const auto readFile=[](const QString &file){QFile f(file);return f.open(QIODevice::ReadOnly)?f.readAll():QByteArray{};};
        auto archive=QJsonDocument::fromJson(readFile(workspacePath)).object();auto records=archive.value("records").toArray();QJsonObject sample;
        for(const auto &value:records)if(value.toObject().value("id").toString()==regionNote)sample=value.toObject();QVERIFY(!sample.isEmpty());
        const QString excerpt="The quick brown fox jumps over the lazy dog.";
        const QString answer="## Original answer\n\nOriginal evidence [p.1]; unsupported marker [p.99].";
        const auto record=[&](QString id,QString kind){auto r=sample;r["id"]=id;r["kind"]=kind;r["source_id"]="";r["conversation_id"]="";r["question"]="";r["excerpt"]="";r["content"]="";r["thoughts"]="";r["pages"]=QJsonArray{1};r["modified"]=20;r["revision"]=1;return r;};
        auto session=record("synthetic-chat","conversation");session["question"]="Unsent synthetic draft";records.append(session);
        auto original=record("synthetic-answer","message");original["conversation_id"]="synthetic-chat";original["question"]="Original synthetic question?";original["content"]=answer;
        original["excerpt"]=excerpt;original["originals"]=QJsonArray{excerpt};original["original_pages"]=QJsonArray{1};original["status"]="finished";records.append(original);
        auto chat=original;chat["id"]="synthetic-chat-note";chat["kind"]="note";chat["source_id"]="synthetic-answer";chat["title"]="Edited saved ideas";chat["content"]="Edited ideas are separate from the original answer.";chat["pages"]=QJsonArray{1,99};records.append(chat);
        auto summary=record("synthetic-document-summary","summary");summary["source_id"]="document";summary["content"]="Whole document summary.";records.append(summary);
        auto whole=summary;whole["id"]="synthetic-document-note";whole["kind"]="note";whole["source_id"]="synthetic-document-summary";records.append(whole);
        auto old=chat;old["id"]="synthetic-old-note";old["source_hash"]="earlier-source";records.append(old);
        archive["records"]=records;const auto saved=QJsonDocument(archive).toJson();
        {QSaveFile f(workspacePath);QVERIFY(f.open(QIODevice::WriteOnly));QCOMPARE(f.write(saved),saved.size());QVERIFY(f.commit());}
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openReadingNotes"));auto *notes=visualItem(window->contentItem(),"readingNotesSidebar");QVERIFY(notes);
        QTRY_COMPARE(reader->pendingCommands(),0);
        const auto load=[&](const QString &id){
            QTRY_VERIFY2(notes->isVisible() && notes->property("entries").toList().size()==4 && !notes->property("command").toULongLong(),qPrintable(notes->property("failure").toString()));
            QVERIFY(QMetaObject::invokeMethod(notes,"loadNote",Q_ARG(QVariant,id)));
            QTRY_VERIFY2(notes->property("note").toMap().value("id").toString()==id,qPrintable(notes->property("failure").toString()));QTRY_COMPARE(reader->pendingCommands(),0);
        };
        load("synthetic-chat-note");if(QTest::currentTestFailed())return;
        QVERIFY(notes->property("note").toMap().contains("source"));
        for(const auto &row:notes->property("entries").toList())QVERIFY(!row.toMap().contains("source"));
        auto *source=visualItem(notes,"expandAiReadingNoteSource"),*conversation=visualItem(notes,"expandAiReadingNoteConversation");
        auto *page=visualItem(notes,"aiReadingNoteSourcePage1"),*resume=visualItem(notes,"continueAiReadingNoteConversation");QVERIFY(source && conversation && page && resume);
        QVERIFY(source->isVisible() && !source->property("expanded").toBool());QVERIFY(QMetaObject::invokeMethod(source,"clicked"));
        auto *sourceText=visualItem(notes,"aiReadingNoteExcerpt");QVERIFY(sourceText && sourceText->isVisible());QCOMPARE(sourceText->property("text").toString(),excerpt);
        const auto savedView=notes->property("note").toMap();auto longView=savedView;auto longSource=longView.value("source").toMap();
        QString longExcerpt;for(int i=0;i<20;++i)longExcerpt+=QString("Saved source line %1\n").arg(i);
        longSource["excerpt"]=longExcerpt;longView["source"]=longSource;QVERIFY(notes->setProperty("note",longView));
        QTRY_COMPARE(sourceText->property("text").toString(),longExcerpt);
        const QFontMetricsF excerptMetrics(sourceText->property("font").value<QFont>());
        QTRY_VERIFY(sourceText->height()<=excerptMetrics.lineSpacing()*8+1);QVERIFY(notes->setProperty("note",savedView));
        QVERIFY(!visualItem(notes,"aiReadingNoteSourcePage99"));
        QVERIFY(QMetaObject::invokeMethod(page,"clicked"));QTRY_VERIFY(!readerSurfaceForTest(window)->property("aiSourceHighlight").toMap().value("rects").toList().isEmpty());
        QVERIFY(notes->isVisible());QVERIFY(QMetaObject::invokeMethod(conversation,"clicked"));
        auto *question=visualItem(notes,"aiReadingNoteOriginalQuestion");QQuickItem *originalAnswer=nullptr;QVERIFY(question);QTRY_VERIFY((originalAnswer=visualItem(notes,"aiReadingNoteOriginalAnswer")));
        QCOMPARE(question->property("text").toString(),QString("Original synthetic question?"));
        auto *document=originalAnswer->property("textDocument").value<QQuickTextDocument *>();QVERIFY(document && document->textDocument());
        QTRY_VERIFY(document->textDocument()->toPlainText().contains("Original evidence"));
        QCOMPARE(document->textDocument()->find("[p.1]").charFormat().anchorHref(),QString("p.1"));QVERIFY(!document->textDocument()->find("[p.99]").charFormat().isAnchor());
        auto *details=visualItem(notes,"aiReadingNoteDetailScroll");QVERIFY(details);auto *viewport=details->property("contentItem").value<QQuickItem *>();QVERIFY(viewport);
        resume->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(resume->hasActiveFocus());
        QTRY_VERIFY2(resume->mapToItem(viewport,QPointF()).y()>=-1 && resume->mapToItem(viewport,QPointF(0,resume->height())).y()<=viewport->height()+1,
            qPrintable(QString("action-y=%1 h=%2 viewport-y=%3 h=%4 content=%5 epoch=%6").arg(resume->mapToItem(viewport,QPointF()).y()).arg(resume->height())
                .arg(viewport->property("contentY").toDouble()).arg(viewport->height()).arg(viewport->property("contentHeight").toDouble()).arg(details->property("interactionEpoch").toInt())));
        QTest::qWait(80);
        QVERIFY(resume->mapToItem(viewport,QPointF()).y()>=-1 && resume->mapToItem(viewport,QPointF(0,resume->height())).y()<=viewport->height()+1);
        QVERIFY(QMetaObject::invokeMethod(details,"applyReadingWheel",Q_ARG(QVariant,0),Q_ARG(QVariant,30)));
        const double intentionalPosition=viewport->property("contentY").toDouble();
        QTest::qWait(80);QVERIFY(qAbs(viewport->property("contentY").toDouble()-intentionalPosition)<1);
        QVERIFY(QMetaObject::invokeMethod(notes,"revealSourceAction",Q_ARG(QVariant,QVariant::fromValue<QObject *>(resume))));
        QTRY_VERIFY(resume->mapToItem(viewport,QPointF()).y()>=-1 && resume->mapToItem(viewport,QPointF(0,resume->height())).y()<=viewport->height()+1);
        QTest::qWait(80);
        QVERIFY(resume->mapToItem(viewport,QPointF()).y()>=-1 && resume->mapToItem(viewport,QPointF(0,resume->height())).y()<=viewport->height()+1);
        const auto evidence=qEnvironmentVariable("LYRA_READER_AI_REFERENCE_EVIDENCE");
        if(!evidence.isEmpty())QVERIFY(window->grabWindow().save(evidence+"-notes-source-"+QString::fromLatin1(QTest::currentDataTag())+".png"));
        const auto version=notes->property("note").toMap().value("modified").toString();
        QVERIFY(reader->setReadingNoteThoughts("synthetic-chat-note",version,"Unsaved personal thought"));QVERIFY(!resume->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(resume,"clicked"));QVERIFY(reader->aiState().value("chatSession").toString().isEmpty());reader->discardReadingNoteDraft();
        QTRY_VERIFY(resume->isEnabled());QVERIFY(QMetaObject::invokeMethod(resume,"clicked"));
        QTRY_COMPARE(reader->aiState().value("chatSession").toString(),QString("synthetic-chat"));
        QCOMPARE(reader->aiState().value("chatTurns").toList().size(),1);QCOMPARE(reader->aiState().value("input").toMap().value("chatQuestion").toString(),QString("Unsent synthetic draft"));
        QCOMPARE(reader->aiState().value("input").toMap().value("view").toString(),QString("chat"));QCOMPARE(server.requests.size(),0);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openReadingNotes"));QTRY_COMPARE(reader->pendingCommands(),0);load(regionNote);if(QTest::currentTestFailed())return;
        QVERIFY(!notes->property("canUpdateDiscussion").toBool());QVERIFY(resume->isVisible() && resume->isEnabled());QCOMPARE(resume->property("text").toString(),QString("Continue at source"));
        auto external=readFile(historyPath);external.append(' ');{QSaveFile f(historyPath);QVERIFY(f.open(QIODevice::WriteOnly));QCOMPARE(f.write(external),external.size());QVERIFY(f.commit());}
        QVERIFY(QMetaObject::invokeMethod(resume,"clicked"));QTRY_VERIFY(notes->property("failure").toString().contains("changed"));QVERIFY(notes->isVisible());
        load(regionNote);if(QTest::currentTestFailed())return;QVERIFY(QMetaObject::invokeMethod(resume,"clicked"));
        QTRY_COMPARE(reader->aiRegion().value("history_id").toString(),region);QCOMPARE(reader->aiRegion().value("image_png").toString(),frozenPng);
        auto *card=window->findChild<QObject *>("aiRegionCard");QVERIFY(card);QTRY_VERIFY(card->property("visible").toBool());
        QCOMPARE(server.requests.size(),0);QVERIFY(QMetaObject::invokeMethod(card,"close"));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openReadingNotes"));QTRY_COMPARE(reader->pendingCommands(),0);load("synthetic-document-note");if(QTest::currentTestFailed())return;
        auto *locate=visualItem(notes,"locateAiReadingWholeDocument");QVERIFY(locate && locate->isVisible() && locate->isEnabled());QVERIFY(!source->isVisible());
        QVERIFY(QMetaObject::invokeMethod(locate,"clicked"));QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),0);QVERIFY(notes->isVisible());
        load("synthetic-old-note");if(QTest::currentTestFailed())return;QVERIFY(!resume->isVisible());QVERIFY(!visualItem(notes,"aiReadingNoteSourcePage1"));
        QVERIFY(QMetaObject::invokeMethod(conversation,"clicked"));QTRY_VERIFY((originalAnswer=visualItem(notes,"aiReadingNoteOriginalAnswer")) && originalAnswer->isVisible());
        document=originalAnswer->property("textDocument").value<QQuickTextDocument *>();QVERIFY(document && document->textDocument());
        QTRY_VERIFY(!document->textDocument()->find("[p.1]").charFormat().isAnchor());
        QCOMPARE(server.requests.size(),0);QVERIFY(!reader->aiState().contains("plan"));
        QCOMPARE(readFile(workspacePath),saved);QCOMPARE(readFile(historyPath),external);
        // A queued reveal must also tolerate the native control disappearing
        // without a PDF generation change (for example a delegate replacement).
        auto *retired=new QQuickItem(notes);retired->forceActiveFocus(Qt::TabFocusReason);
        QVERIFY(QMetaObject::invokeMethod(notes,"revealSourceAction",Q_ARG(QVariant,QVariant::fromValue<QObject *>(retired))));
        delete retired;
        QVERIFY(QMetaObject::invokeMethod(notes,"tryRevealSourceAction"));
        const bool retiredRevealCleared=notes->property("sourceFocusTicket").isNull();
        QVERIFY(notes->setProperty("sourceFocusTicket",QVariant()));
        QVERIFY(retiredRevealCleared);
    }

void ReaderChecks::previewOwnershipDoesNotMakeAnEmptyTabContainUserInput() {
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *reader=view.workspace.activeReader();
        QVERIFY(!reader->hasAiUserState());const auto original=reader->aiState();const auto revision=reader->aiPreviewRevision();
        reader->invalidateAiPlan();QVERIFY(reader->aiPreviewRevision()!=revision);QVERIFY(!reader->hasAiUserState());QCOMPARE(reader->aiState(),original);
        reader->setAiInput("question","Unsent local input");QVERIFY(reader->hasAiUserState());
    }

void ReaderChecks::readingNoteUpdateConsumesTheGlobalReviewChoice_data() {
        QTest::addColumn<bool>("reviewEnabled");QTest::addColumn<QString>("outcome");
        QTest::newRow("review")<<true<<QString("send");QTest::newRow("direct")<<false<<QString("send");
        for(const auto *mode:{"cancel","window-close","notes-close","close-preparing","tab","draft","policy","replace","language","late-credential"})QTest::newRow(mode)<<true<<QString(mode);
        QTest::newRow("direct-close-preparing")<<false<<QString("close-preparing");
        QTest::newRow("direct-replace-preparing")<<false<<QString("replace-preparing");
        QTest::newRow("sidebar-review")<<true<<QString("sidebar:send");
        QTest::newRow("sidebar-direct")<<false<<QString("sidebar:send");
        QTest::newRow("sidebar-close-preparing")<<false<<QString("sidebar:close-preparing");
    }

void ReaderChecks::readingNoteUpdateConsumesTheGlobalReviewChoice() {
        QFETCH(bool,reviewEnabled);QFETCH(QString,outcome);
        const bool sidebar=outcome.startsWith("sidebar:");if(sidebar)outcome=outcome.mid(8);
        QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign).*"));
        ReadingPreferenceGuard preferences;ChatGptPreferenceGuard profiles;QSettings stored;
        stored.setValue("reader/preferences/aiReviewBeforeSending",reviewEnabled);
        stored.setValue("reader/preferences/aiPrereadingPolicy",QByteArray(QTest::currentDataTag())=="sidebar-review"?QVariant(QVariantMap{{"future",true}}):QVariant("ask"));
        stored.setValue("chatGptPlan/connectionMode","apiKey");stored.remove("chatGptPlan/accounts");stored.sync();QVERIFY(ChatGptAccounts::instance()->refreshConnection());
        MockChatServer server;QVERIFY(server.listen());QTemporaryDir scratch;
        const auto path=scratch.filePath("synthetic-note-workflow.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        const auto previous=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");
        const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",previous);});
        qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",scratch.filePath("cache").toUtf8());
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);
        QCOMPARE(view.workspace.preference("aiReviewBeforeSending",QVariant()).toBool(),reviewEnabled);
        QCOMPARE(readerSurfaceForTest(window)->property("requiresAiTaskReview").toBool(),reviewEnabled);
        view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());
        const QVariantMap settings{{"baseUrl",server.baseUrl()},{"model","synthetic-note-workflow"}};readerSurfaceForTest(window)->setProperty("aiSettings",settings);
        QVERIFY(reader->captureAiRegion(0,{{"x",60},{"y",55},{"width",420},{"height",180}},1));
        QTRY_VERIFY(!reader->aiRegion().value("image_png").toString().isEmpty());
        const auto region=reader->aiRegion().value("history_id").toString();
        QVERIFY(reader->saveAiRegionNote());QTRY_COMPARE(reader->pendingCommands(),0);
        const QString original="Retain the original synthetic note.";
        QVERIFY(reader->setRegionNoteDraft(region,original));QVERIFY(reader->saveRegionNoteDraft());QTRY_COMPARE(reader->pendingCommands(),0);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openRegionNotes"));auto *regionNotes=window->findChild<QObject *>("regionNotes");QVERIFY(regionNotes);
        QVERIFY(QMetaObject::invokeMethod(regionNotes,"load",Q_ARG(QVariant,region)));auto *keep=regionNotes->findChild<QObject *>("keepRegionKnowledgeNote");QVERIFY(keep);
        QTRY_VERIFY(keep->property("enabled").toBool());QVERIFY(QMetaObject::invokeMethod(keep,"clicked"));
        auto *notes=window->findChild<QObject *>("aiReadingNotes");QVERIFY(notes);
        QTRY_COMPARE(notes->property("note").toMap().value("content").toString(),original);
        const auto id=notes->property("note").toMap().value("id").toString();QVERIFY(QMetaObject::invokeMethod(notes,"close"));
        QTRY_VERIFY(!notes->property("visible").toBool());QTRY_VERIFY(!notes->property("reader").value<QObject *>());
        QTRY_VERIFY(!reader->pendingCommands() && !reader->regionPersistencePending());
        reader->setAiRegionQuestion("Explain this synthetic region.");
        QTRY_VERIFY(!reader->hasUnsavedReadingNotes() && !reader->pendingCommands() && !reader->regionPersistencePending());
        reader->prepareAiRegion(settings);QTRY_COMPARE(reader->pendingCommands(),0);
        QCOMPARE(reader->aiState().value("plan").toMap().value("action").toString(),QString("RegionQuestion"));
        server.responses.append({{MockChatServer::delta({{"content","New completed discussion."}}),QByteArray("data: [DONE]\n\n")},5,200});
        QVERIFY(reader->startAi("local",reader->aiState().value("plan").toMap()));QTRY_VERIFY(!reader->aiState().value("running").toBool());
        reader->flushAiRegionNote(false);QTRY_VERIFY(!reader->regionPersistencePending() && !reader->pendingCommands());QCOMPARE(server.requests.size(),1);
        if(sidebar) {
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openReadingNotes"));notes=window->findChild<QObject *>("readingNotesSidebar");QVERIFY(notes);
            QTRY_VERIFY(notes->property("visible").toBool() && notes->property("width").toDouble()>200 && notes->property("reader").value<QObject *>()==reader);
            const auto listed=[&]{for(const auto &entry:notes->property("entries").toList())if(entry.toMap().value("id").toString()==id)return true;return false;};
            QTRY_VERIFY(listed());QTRY_VERIFY(!notes->property("command").toDouble() && !reader->pendingCommands());
            QVERIFY(QMetaObject::invokeMethod(notes,"loadNote",Q_ARG(QVariant,id)));
        } else QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openSavedReadingNote",Q_ARG(QVariant,id)));
        auto *contents=sidebar ? notes : notes->findChild<QObject *>("aiReadingNotesContent");QVERIFY(contents);
        QTRY_COMPARE(notes->property("note").toMap().value("id").toString(),id);
        QTRY_VERIFY(contents->property("noteWriteReady").toBool() && contents->property("canUpdateDiscussion").toBool() && !contents->property("reviewing").toBool());
        auto *update=notes->findChild<QObject *>("previewAiReadingNoteUpdate");QVERIFY(update);
        QTRY_VERIFY(update->property("visible").toBool() && update->property("enabled").toBool());
        QVERIFY2(readerSurfaceForTest(window)->property("aiOutputLanguageValid").toBool(),qPrintable(QString("global language=%1").arg(readerSurfaceForTest(window)->property("defaultAiOutputLanguage").toString())));
        auto *accounts=view.workspace.chatGptAccounts();const auto connectionRevision=accounts->profileRevision();QVERIFY(accounts->refreshConnection());
        QCOMPARE(accounts->profileRevision(),connectionRevision);
        server.responses.append({{MockChatServer::delta({{"content","A new suggestion, still awaiting Apply."}}),QByteArray("data: [DONE]\n\n")},5,200});
        QVERIFY(QMetaObject::invokeMethod(update,"clicked"));
        QVERIFY2(reader->aiState().value("previewView").toString()=="note",qPrintable(QString("UI status=%1; AI status=%2; ready=%3; update=%4; review=%5; inputDraft=%6").arg(readerSurfaceForTest(window)->property("operationStatus").toString(),reader->aiState().value("status").toString()).arg(contents->property("noteWriteReady").toBool()).arg(contents->property("canUpdateDiscussion").toBool()).arg(contents->property("reviewing").toBool()).arg(reader->hasUnsavedReadingNotes())));
        if(outcome=="close-preparing"){if(sidebar)QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showAiPanel",Q_ARG(QVariant,false)));else QVERIFY(QMetaObject::invokeMethod(notes,"close"));}
        if(outcome=="replace-preparing") {
            const auto replaced=reader->aiPreviewRevision();auto *panel=window->findChild<QObject *>("aiPanel");QVERIFY(panel);QVERIFY(QMetaObject::invokeMethod(panel,"prepareReadingNoteUpdate",Q_ARG(QVariant,id)));
            QTRY_COMPARE(reader->pendingCommands(),0);QTRY_VERIFY(contents->property("updateIntent").isNull());QCOMPARE(server.requests.size(),1);
            QCOMPARE(reader->aiState().value("plan").toMap().value("kind").toString(),QString("reading_note_suggestion"));QVERIFY(reader->aiPreviewRevision()!=replaced);return;
        }
        QTRY_COMPARE(reader->pendingCommands(),0);
        auto *review=window->findChild<QQuickWindow *>("aiTaskReviewWindow");QVERIFY(review);
        if(outcome=="close-preparing") {
            QTRY_VERIFY(!review->isVisible());QCOMPARE(server.requests.size(),1);QVERIFY(reader->aiState().value("plan").toMap().isEmpty());return;
        }
        QCOMPARE(reader->aiState().value("previewView").toString(),QString("note"));
        const auto preparedRevision=reader->aiPreviewRevision();
        const auto prepared=reader->aiState().value("plan").toMap();
        QCOMPARE(prepared.value("kind").toString(),QString("reading_note_suggestion"));QCOMPARE(prepared.value("note_id").toString(),id);
        const auto parts=prepared.value("parts").toList();QCOMPARE(parts.size(),1);const auto exact=parts.first().toMap().value("wire_body").toString();QVERIFY(!exact.isEmpty());QVERIFY(exact.contains(original));
        const auto captureDirectory=qEnvironmentVariable("LYRA_READER_NOTE_REVIEW_EVIDENCE");
        const auto capture=[&](QQuickWindow *surface,const QString &name) {
            if(captureDirectory.isEmpty())return true;
            QDir().mkpath(captureDirectory);surface->update();QTest::qWait(40);
            return surface->grabWindow().save(captureDirectory+"/"+QString::fromLatin1(QTest::currentDataTag())+"-"+name+".png");
        };
        if(reviewEnabled) {
            QTRY_VERIFY(review->isVisible());QCOMPARE(server.requests.size(),1);
            QTRY_VERIFY(review->property("canSend").toBool());
            if(outcome!="send") {
                if(outcome=="cancel")QVERIFY(QMetaObject::invokeMethod(review,"cancel"));
                else if(outcome=="window-close")QVERIFY(review->close());
                else if(outcome=="notes-close")QVERIFY(QMetaObject::invokeMethod(notes,"close"));
                else if(outcome=="tab")view.workspace.newTab();
                else if(outcome=="draft")QVERIFY(reader->setReadingNoteDraft({{"id",id},{"expected_modified",notes->property("note").toMap().value("modified")},{"thoughts","Late thoughts must survive cancellation."}}));
                else if(outcome=="policy"){QVERIFY(view.workspace.setAiReviewBeforeSending(false));QCOMPARE(readerSurfaceForTest(window)->property("requiresAiTaskReview").toBool(),false);}
                else if(outcome=="language")QVERIFY(view.workspace.setAiOutputLanguage("German"));
                else if(outcome=="late-credential") {
                    // Model a delayed vault completion without accessing the real system vault.
                    readerSurfaceForTest(window)->setProperty("credentialReadId",12345.);readerSurfaceForTest(window)->setProperty("pendingAiReader",QVariant::fromValue(reader));readerSurfaceForTest(window)->setProperty("pendingAiPlan",prepared);readerSurfaceForTest(window)->setProperty("pendingAiPurpose","note-update");readerSurfaceForTest(window)->setProperty("pendingAiToken",preparedRevision);
                    QVERIFY(QMetaObject::invokeMethod(notes,"close"));QTRY_COMPARE(readerSurfaceForTest(window)->property("credentialReadId").toDouble(),-1.);QVERIFY(!readerSurfaceForTest(window)->property("pendingAiReader").value<QObject *>());
                    auto *panel=window->findChild<QObject *>("aiPanel");QVERIFY(panel);QVERIFY(QMetaObject::invokeMethod(panel,"prepareReadingNoteUpdate",Q_ARG(QVariant,id)));QTRY_COMPARE(reader->pendingCommands(),0);
                    emit view.workspace.credentials()->finished(12345,"read","synthetic-delayed-vault-reply",{});
                }
                else if(outcome=="replace"){auto *panel=window->findChild<QObject *>("aiPanel");QVERIFY(panel);QVERIFY(QMetaObject::invokeMethod(panel,"prepareReadingNoteUpdate",Q_ARG(QVariant,id)));}
                QTRY_VERIFY(!review->isVisible());QTRY_COMPARE(reader->pendingCommands(),0);QTest::qWait(30);QCOMPARE(server.requests.size(),1);
                if(outcome=="draft")QCOMPARE(reader->readingNoteDraft().value("thoughts").toString(),QString("Late thoughts must survive cancellation."));
                if(outcome=="replace" || outcome=="late-credential"){QCOMPARE(reader->aiState().value("plan").toMap().value("kind").toString(),QString("reading_note_suggestion"));QVERIFY(reader->aiPreviewRevision()!=preparedRevision);QVERIFY(contents->property("updateIntent").isNull());}
                else QVERIFY(reader->aiState().value("plan").toMap().isEmpty());
                QSignalSpy queried(reader,&ReaderController::commandFinished);const auto request=reader->submit("ai_reading_note",{{"id",id}});
                const auto fresh=[&]{for(const auto &row:queried)if(row[0].toULongLong()==request)return row[2].toMap();return QVariantMap{};};
                QTRY_COMPARE(fresh().value("id").toString(),id);QCOMPARE(fresh().value("content").toString(),original);QVERIFY(fresh().value("suggestion").toMap().isEmpty());
                return;
            }
            auto *detail=contents->findChild<QQuickItem *>("aiReadingNoteDetailScroll"),*legacyWire=contents->findChild<QQuickItem *>("aiReadingNoteWire");QVERIFY(detail && legacyWire);QVERIFY(detail->isVisible());QVERIFY(!legacyWire->isVisible());
            QVERIFY(capture(window,"original-note"));review->setProperty("bodyExpanded",true);QVERIFY(capture(review,"review"));
            QVERIFY(QMetaObject::invokeMethod(review,"send"));
        }
        QTRY_COMPARE(server.requests.size(),2);
        const auto raw=server.requests.last();QCOMPARE(raw.mid(raw.indexOf("\r\n\r\n")+4),exact.toUtf8());
        QTRY_COMPARE(notes->property("note").toMap().value("suggestion").toMap().value("content").toString(),QString("A new suggestion, still awaiting Apply."));
        QCOMPARE(notes->property("note").toMap().value("content").toString(),original);QVERIFY(capture(window,"candidate"));
    }

void ReaderChecks::readingNoteSuggestionsRequireExactPreviewAndExplicitReview() {
        QTest::failOnWarning(QRegularExpression(QStringLiteral(".*(TypeError:|Binding loop|ReferenceError:).*")));
        ReadingPreferenceGuard preferences;ChatGptPreferenceGuard profiles;QSettings stored;stored.setValue("reader/preferences/aiReviewBeforeSending",true);stored.setValue("chatGptPlan/connectionMode","apiKey");stored.remove("chatGptPlan/accounts");stored.sync();QVERIFY(ChatGptAccounts::instance()->refreshConnection());
        MockChatServer server;QVERIFY(server.listen());
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("synthetic-note-suggestion.pdf");
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        const auto previous=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");
        const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",previous);});
        qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",scratch.filePath("cache").toUtf8());
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);
        view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_COMPARE(reader->pageCount(),1);QTRY_COMPARE(reader->pendingCommands(),0);
        const QVariantMap settings{{"baseUrl",server.baseUrl()},{"model","synthetic-note"}};
        readerSurfaceForTest(window)->setProperty("aiSettings",settings);
        QVERIFY(reader->captureAiRegion(0,{{"x",60},{"y",55},{"width",420},{"height",180}},1));
        QTRY_VERIFY(!reader->aiRegion().value("image_png").toString().isEmpty());
        const auto region=reader->aiRegion().value("history_id").toString();
        QVERIFY(reader->saveAiRegionNote());QTRY_COMPARE(reader->pendingCommands(),0);
        const QString original="Manually saved key ideas.";
        QVERIFY(reader->setRegionNoteDraft(region,original));QVERIFY(reader->saveRegionNoteDraft());QTRY_COMPARE(reader->pendingCommands(),0);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openRegionNotes"));
        auto *regionNotes=window->findChild<QObject *>("regionNotes");QVERIFY(regionNotes);
        QVERIFY(QMetaObject::invokeMethod(regionNotes,"load",Q_ARG(QVariant,region)));
        auto *keep=regionNotes->findChild<QObject *>("keepRegionKnowledgeNote");QVERIFY(keep);
        QTRY_VERIFY(keep->property("enabled").toBool());QVERIFY(QMetaObject::invokeMethod(keep,"clicked"));
        auto *notes=window->findChild<QObject *>("aiReadingNotes");QVERIFY(notes);
        const auto note=[&]{return notes->property("note").toMap();};
        QTRY_COMPARE(note().value("content").toString(),original);const auto id=note().value("id").toString();
        auto *preview=notes->findChild<QObject *>("previewAiReadingNoteUpdate"),*send=notes->findChild<QObject *>("sendAiReadingNoteUpdate");
        auto *wire=notes->findChild<QObject *>("aiReadingNoteWire"),*dismiss=notes->findChild<QObject *>("dismissAiReadingNoteSuggestion");
        auto *apply=notes->findChild<QObject *>("applyAiReadingNoteSuggestion");
        QVERIFY(preview && send && wire && dismiss && apply);
        const auto close=[&]{QVERIFY(QMetaObject::invokeMethod(notes,"close"));QTRY_VERIFY(!notes->property("visible").toBool());};
        const auto plan=[&]{return reader->aiState().value("plan").toMap();};
        const auto respond=[&](const QString &answer) {server.responses.append({{MockChatServer::delta({{"content",answer}}),QByteArray("data: [DONE]\n\n")},4,200});};
        QTRY_COMPARE(reader->pendingCommands(),0);
        QVERIFY(!preview->property("visible").toBool());
        const auto beforeEmpty=reader->aiState();
        QVERIFY(QMetaObject::invokeMethod(preview,"clicked"));QCOMPARE(reader->aiState(),beforeEmpty);QCOMPARE(server.requests.size(),0);
        close();

        const auto ask=[&](int number) {
            // Preparing a region intentionally rejects an outstanding command.
            // Closing the preceding dialog can still be draining its local read.
            QTRY_COMPARE(reader->pendingCommands(),0);QTRY_VERIFY(!reader->regionPersistencePending());
            reader->setAiRegionQuestion(QString("Synthetic discussion question %1?").arg(number));
            reader->prepareAiRegion(settings);QTRY_VERIFY2(plan().value("action").toString()=="RegionQuestion",
                qPrintable(QString("pending=%1 persistence=%2 status=%3").arg(reader->pendingCommands()).arg(reader->regionPersistencePending()).arg(reader->aiState().value("status").toString())));
            QTRY_COMPARE(reader->pendingCommands(),0);respond(QString("Completed evidence %1.").arg(number));
            QVERIFY(reader->startAi("local",plan()));QTRY_VERIFY(!reader->aiState().value("running").toBool());
            reader->flushAiRegionNote(false);QTRY_VERIFY(!reader->regionPersistencePending());QTRY_COMPARE(reader->pendingCommands(),0);
            QVERIFY(reader->aiRegion().value("saved").toBool());
        };
        const auto generate=[&](const QString &reply,int previousRequests) {
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openSavedReadingNote",Q_ARG(QVariant,id)));
            QTRY_COMPARE(note().value("id").toString(),id);QTRY_VERIFY(preview->property("visible").toBool() && preview->property("enabled").toBool());QVERIFY(QMetaObject::invokeMethod(preview,"clicked"));
            auto *review=window->findChild<QQuickWindow *>("aiTaskReviewWindow");QVERIFY(review);QTRY_VERIFY(review->isVisible() && review->property("canSend").toBool());QVERIFY(!send->property("visible").toBool());
            const auto reviewed=plan();QCOMPARE(reviewed.value("kind").toString(),QString("reading_note_suggestion"));
            const auto parts=reviewed.value("parts").toList();QCOMPARE(parts.size(),1);
            const auto exact=parts.first().toMap().value("wire_body").toString();
            QCOMPARE(wire->property("text").toString(),exact);
            QVERIFY(exact.contains(original));QVERIFY(exact.contains("Completed evidence"));QVERIFY(!exact.contains("data:image"));
            QCOMPARE(server.requests.size(),previousRequests);
            respond(reply);QVERIFY(QMetaObject::invokeMethod(review,"send"));
            QTRY_COMPARE(server.requests.size(),previousRequests+1);const auto raw=server.requests.last();
            QCOMPARE(raw.mid(raw.indexOf("\r\n\r\n")+4),exact.toUtf8());
            QTRY_VERIFY(!reader->aiState().value("running").toBool());
            QVERIFY2(reader->aiState().value("noteSuggestion").toMap().value("available").toBool(),
                     qPrintable(reader->aiState().value("status").toString()));
            QTRY_COMPARE(note().value("suggestion").toMap().value("content").toString(),reply);
            QCOMPARE(note().value("content").toString(),original);
        };
        ask(1);if(QTest::currentTestFailed())return;
        generate("Candidate to dismiss.",1);if(QTest::currentTestFailed())return;
        auto *expand=notes->findChild<QObject *>("expandAiReadingNoteSuggestion");QVERIFY(expand);
        QVERIFY(!apply->property("visible").toBool() && !dismiss->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(expand,"clicked"));QTRY_VERIFY(apply->property("visible").toBool() && dismiss->property("visible").toBool());
        QCOMPARE(server.requests.size(),2);
        QVERIFY(QMetaObject::invokeMethod(dismiss,"clicked"));QTRY_VERIFY(note().value("suggestion").toMap().isEmpty());
        QCOMPARE(note().value("content").toString(),original);QCOMPARE(server.requests.size(),2);close();
        ask(2);if(QTest::currentTestFailed())return;
        generate("Final reviewed key ideas.",3);if(QTest::currentTestFailed())return;
        const auto title=note().value("title");
        QVERIFY(QMetaObject::invokeMethod(apply,"clicked"));QTRY_COMPARE(note().value("content").toString(),QString("Final reviewed key ideas."));
        QVERIFY(note().value("suggestion").toMap().isEmpty());QCOMPARE(note().value("title"),title);QCOMPARE(server.requests.size(),4);close();
    }

void ReaderChecks::readingNoteDraftsAndFailedSavesBlockCloseAndKeepLateText() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/note-close.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;view.workspace.openFile(QUrl::fromLocalFile(path));QPointer<ReaderController> reader=view.workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(reader->captureAiRegion(0,{{"x",60},{"y",55},{"width",420},{"height",180}},1));QTRY_VERIFY_WITH_TIMEOUT(!reader->aiRegion().value("image_png").toString().isEmpty(),10000);reader->setAiRegionQuestion("Keep this area");QVERIFY(reader->saveAiRegionNote());QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        const auto id=reader->aiRegion().value("history_id").toString();QVERIFY(reader->setRegionNoteDraft(id,"First note"));QVERIFY(reader->hasUnsavedReadingNotes());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"requestCloseTab",Q_ARG(QVariant,0)));QVERIFY(reader && window->isVisible());QVERIFY(readerSurfaceForTest(window)->property("operationStatus").toString().contains("reading note"));
        QVERIFY(reader->saveRegionNoteDraft());QVERIFY(reader->setRegionNoteDraft(id,"Late local note"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(reader->hasUnsavedReadingNotes());QCOMPARE(reader->regionNoteDraft().value("text").toString(),QString("Late local note"));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openRegionNotes"));auto *notes=window->findChild<QObject *>("regionNotes");QVERIFY(notes);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);auto *text=window->findChild<QObject *>("regionKnowledgeNote");QVERIFY(text);QTRY_COMPARE(text->property("text").toString(),QString("Late local note"));
        auto *noteItem=qobject_cast<QQuickItem *>(text);QVERIFY(noteItem);noteItem->forceActiveFocus();QTRY_VERIFY(noteItem->hasActiveFocus());
        auto *back=window->findChild<QObject *>("regionNotesBack");auto *newArea=window->findChild<QObject *>("regionNotesNewArea");QVERIFY(back && newArea);QVERIFY(!back->property("enabled").toBool());QVERIFY(!newArea->property("enabled").toBool());
        QTest::keyClick(window,Qt::Key_Escape);QTRY_VERIFY(!notes->property("visible").toBool());QVERIFY(!noteItem->hasActiveFocus());auto *canvas=visualItem(window->contentItem(),"pageList");QVERIFY(canvas && canvas->hasActiveFocus());QVERIFY(reader->hasUnsavedReadingNotes());QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openRegionNotes"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QTRY_COMPARE(text->property("text").toString(),QString("Late local note"));
        auto *discard=window->findChild<QObject *>("discardRegionNoteDraft");QVERIFY(discard);QVERIFY(QMetaObject::invokeMethod(discard,"clicked"));QVERIFY(!reader->hasUnsavedReadingNotes());QCOMPARE(text->property("text").toString(),QString("First note"));
        text->setProperty("text","Pending replacement");QVERIFY(reader->saveRegionNoteDraft());text->setProperty("text","First note");QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(reader->hasUnsavedReadingNotes());QCOMPARE(reader->regionNoteDraft().value("text").toString(),QString("First note"));
        QVERIFY(QMetaObject::invokeMethod(discard,"clicked"));QVERIFY(!reader->hasUnsavedReadingNotes());QCOMPARE(text->property("text").toString(),QString("Pending replacement"));QVERIFY(QMetaObject::invokeMethod(notes,"close"));
        QString historyPath;QDirIterator files(qEnvironmentVariable("LYRA_READER_DOCUMENT_CACHE_DIR"),{"region-conversations-v1.json"},QDir::Files,QDirIterator::Subdirectories);
        while(files.hasNext()){const auto candidate=files.next();QFile record(candidate);if(record.open(QIODevice::ReadOnly) && record.readAll().contains(id.toUtf8())){historyPath=candidate;break;}}QVERIFY(!historyPath.isEmpty());
        QFile external(historyPath);QVERIFY(external.open(QIODevice::Append));QCOMPARE(external.write(" "),qint64(1));external.close();
        reader->setAiRegionQuestion("A failed snapshot save must remain in this tab");QVERIFY(reader->saveAiRegionNote());QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"requestCloseTab",Q_ARG(QVariant,0)));
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QTRY_VERIFY(reader->hasUnsavedReadingNotes());QTRY_COMPARE(readerSurfaceForTest(window)->property("closingTab").toInt(),-2);QVERIFY(reader && window->isVisible());QCOMPARE(reader->aiRegion().value("question").toString(),QString("A failed snapshot save must remain in this tab"));
        QVERIFY(!window->close());QVERIFY(window->isVisible());reader->clearAiRegion();QVERIFY(reader->hasUnsavedReadingNotes());QCOMPARE(reader->aiRegion().value("question").toString(),QString("A failed snapshot save must remain in this tab"));
        // Clear cannot turn a failed autosave into a silent discard. Quit must keep
        // the same protected draft and externally changed cache in place too.
        auto *quit=view.workspace.quitCoordinator();const auto cleanup=qScopeGuard([&]{quit->cancel();});QSignalSpy accepted(quit,&QuitCoordinator::accepted);
        QVERIFY(reader->saveAiRegionNote());view.workspace.requestQuit();QTRY_VERIFY_WITH_TIMEOUT(!quit->busy(),10000);QCOMPARE(accepted.size(),0);QVERIFY(quit->message().contains("reading-note"));QVERIFY(reader && window->isVisible());QVERIFY(reader->hasUnsavedReadingNotes());reader->clearAiRegion();

    }

void ReaderChecks::cancelledRegionCapturesReleaseTheirBudgetAndRejectOldDocuments() {
        ReaderController reader;reader.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));QTRY_COMPARE_WITH_TIMEOUT(reader.pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);
        const auto before=RenderBudget::statistics().value("residentBytes").toLongLong();
        QSemaphore entered,release;auto guard=qScopeGuard([&]{release.release(2);});
        const auto hold=[&]{entered.release();release.acquire();};auto first=QtConcurrent::run(RasterJobs::pool(),hold),second=QtConcurrent::run(RasterJobs::pool(),hold);
        QVERIFY(entered.tryAcquire(2,3000));
        const QVariantMap rect{{"x",60},{"y",55},{"width",420},{"height",180}};
        QVERIFY(reader.captureAiRegion(0,rect,1));QVERIFY(reader.aiRegion().value("loading").toBool());QVERIFY(RenderBudget::statistics().value("residentBytes").toLongLong()>before);
        reader.cancelAiRegionCapture();QVERIFY(reader.aiRegion().isEmpty());
        reader.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));release.release(2);guard.dismiss();first.waitForFinished();second.waitForFinished();
        QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);QTRY_COMPARE_WITH_TIMEOUT(RasterJobs::statistics().value("queued").toInt(),0,10000);QTest::qWait(80);QVERIFY(reader.aiRegion().isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(RenderBudget::statistics().value("residentBytes").toLongLong(),before,10000);
        QVERIFY(reader.captureAiRegion(0,{{"x",0},{"y",0},{"width",1000000},{"height",1000000}},1));QTRY_VERIFY_WITH_TIMEOUT(reader.aiRegion().contains("error"),10000);QVERIFY(!reader.aiRegion().contains("image_png"));
    }

void ReaderChecks::regionPaperStateKeepsSourceRowsAndRejectsLatePlans() {
        QTemporaryDir temp;QVERIFY(temp.isValid());const auto path=temp.filePath("region-paper.pdf");
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        QFile file(path);QVERIFY(file.open(QIODevice::ReadOnly));const auto bytes=file.readAll();file.close();
        ReaderController reader;reader.openFile(QUrl::fromLocalFile(path));
        QTRY_COMPARE_WITH_TIMEOUT(reader.pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);
        reader.requestText(0);QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);QVERIFY(reader.textPages().contains("0"));
        const auto pages=reader.pages(),rows=reader.layoutRows();const auto height=reader.documentHeight();
        QVERIFY(reader.captureAiRegion(0,{{"x",60},{"y",55},{"width",420},{"height",180}},1));
        QTRY_VERIFY_WITH_TIMEOUT(reader.aiRegion().contains("image_png"),10000);
        const auto capturePng=reader.aiRegion().value("image_png");
        const auto rasterCount=reader.completedRasters();
        const auto id=reader.aiRegion().value("history_id");const auto sha=reader.aiRegion().value("source_sha256");
        const auto split=reader.aiRegion().value("paper_plan").toMap().value("split_pt");QVERIFY(!split.isNull());QVERIFY(split.toDouble()>=235);
        reader.configureAiRegionPaper("Continuous",std::numeric_limits<double>::quiet_NaN(),50);QVERIFY(reader.aiRegionPaper().contains("error"));
        reader.configureAiRegionPaper("Continuous",12.75,-1);QVERIFY(reader.aiRegionPaper().contains("error"));
        reader.configureAiRegionPaper("Continuous",12.75,150.25);
        reader.configureAiRegionPaper("Continuous",12.75,150.25); // A repeated in-flight request must not invalidate itself.
        QTRY_VERIFY_WITH_TIMEOUT(reader.aiRegionPaper().contains("rows") && !reader.aiRegionPaper().value("loading").toBool(),10000);
        QCOMPARE(reader.aiRegionPaper().value("height").toDouble(),height+150.25);
        QCOMPARE(reader.aiRegionPaper().value("id"),id);QCOMPARE(reader.aiRegionPaper().value("source_sha256"),sha);
        const auto gapTop=reader.aiRegionPaper().value("gap_top").toDouble();
        QCOMPARE(reader.unshiftedPaperScroll(gapTop+50),gapTop);
        QCOMPARE(reader.unshiftedPaperScroll(gapTop+150.25+20),gapTop+20);
        QCOMPARE(reader.unshiftedPaperScroll(gapTop+75.125+20,.5),gapTop+20);
        QCOMPARE(reader.shiftedPaperScroll(gapTop+20,.5),gapTop+95.125);
        QCOMPARE(reader.shiftedPaperScroll(gapTop+20,0),gapTop+20);
        QVERIFY(std::isnan(reader.unshiftedPaperScroll(gapTop,-.1)));
        QVERIFY(std::isnan(reader.shiftedPaperScroll(gapTop,1.1)));
        QVERIFY(std::isnan(reader.shiftedPaperScroll(gapTop,qQNaN())));
        QVERIFY(std::isnan(reader.unshiftedPaperScroll(-1)));
        QCOMPARE(reader.pages(),pages);QCOMPARE(reader.layoutRows(),rows);QCOMPARE(reader.documentHeight(),height);
        QCOMPARE(reader.aiRegion().value("image_png"),capturePng);QCOMPARE(reader.completedRasters(),rasterCount);
        QTRY_COMPARE_WITH_TIMEOUT(reader.findChildren<QFutureWatcherBase *>().size(),0,10000);
        auto *pool=QThreadPool::globalInstance();const auto oldLimit=pool->maxThreadCount();pool->setMaxThreadCount(1);
        QSemaphore entered,release;auto held=QtConcurrent::run([&]{entered.release();release.acquire();});
        auto restore=qScopeGuard([&]{release.release();pool->setMaxThreadCount(oldLimit);held.waitForFinished();});
        QVERIFY(entered.tryAcquire(1,3000));
        for(int gap=75;gap<139;++gap)reader.configureAiRegionPaper("Continuous",12.75,gap);
        QCOMPARE(reader.findChildren<QFutureWatcherBase *>().size(),1); // One active job and one replaceable pending spec.
        release.release();pool->setMaxThreadCount(oldLimit);held.waitForFinished();restore.dismiss();
        QTRY_COMPARE_WITH_TIMEOUT(reader.aiRegionPaper().value("height").toDouble(),height+138,10000);
        reader.configureAiRegionPaper("Facing",18,75);reader.configureAiRegionPaper("Continuous",12.75,25);
        QVERIFY(QThreadPool::globalInstance()->waitForDone(10000));QCoreApplication::processEvents();
        QTRY_COMPARE(reader.aiRegionPaper().value("height").toDouble(),height+25);
        reader.configureAiRegionPaper("Continuous",12.75,95);reader.clearAiRegionPaper();
        QVERIFY(QThreadPool::globalInstance()->waitForDone(10000));QCoreApplication::processEvents();QVERIFY(reader.aiRegionPaper().isEmpty());
        reader.configureAiRegionPaper("Continuous",12.75,95);reader.setLayout("Facing",18);
        QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);QVERIFY(QThreadPool::globalInstance()->waitForDone(10000));QCoreApplication::processEvents();QVERIFY(reader.aiRegionPaper().isEmpty());QVERIFY(reader.aiRegion().contains("image_png"));
        // Replacing this controller waits for its new automatic snapshot. The paper
        // request still starts immediately before reopen to test stale-result rejection.
        reader.flushAiRegionNote(false);QTRY_VERIFY_WITH_TIMEOUT(!reader.hasUnsavedReadingNotes(),10000);
        reader.configureAiRegionPaper("Facing",18,95);reader.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));
        QTRY_VERIFY_WITH_TIMEOUT(!reader.loading(),10000);QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);
        QVERIFY(QThreadPool::globalInstance()->waitForDone(10000));QCoreApplication::processEvents();QVERIFY(reader.aiRegionPaper().isEmpty());QVERIFY(reader.aiRegion().isEmpty());
        QVERIFY(file.open(QIODevice::ReadOnly));QCOMPARE(file.readAll(),bytes);
    }

void ReaderChecks::aiPreviewStreamingCancellationAndTabsUseTheRealLocalTransport() {
        MockChatServer server;QVERIFY2(server.listen(),"Loopback HTTP is required for this GUI check; no external service is contacted");
        const auto imageUrl=server.baseUrl()+"/unwanted-image";
        server.responses.append({{MockChatServer::delta({{"reasoning_content","provider rationale"}}),MockChatServer::delta({{"content","Answer [p.1] **ready**.\n![remote][image]\n[image]: "+imageUrl}}),MockChatServer::usage(2),QByteArray("data: [DONE]\n\n")},70,200});
        MockChatServer::Response slow;slow.holdLast=true;slow.chunks={MockChatServer::delta({{"content","chunk0 "}}),QByteArray("data: [DONE]\n\n")};server.responses.append(slow);
        server.responses.append({{MockChatServer::delta({{"content","retry succeeded"}}),MockChatServer::usage(),QByteArray("data: [DONE]\n\n")},30,200});
        server.responses.append({{QByteArray("{\"error\":{\"message\":\"fixture rejection\"}}")},0,400});server.responses.append(slow);
        WorkspaceController workspace;QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);
        engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
        workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/multipage.pdf"));auto *reader=workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),3,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QTest::qWait(150);
        readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","fixture"}});QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showSidebar",Q_ARG(QVariant,"ai")));
        reader->setAiInput("action",0);auto *panel=window->findChild<QObject *>("aiPanel");QVERIFY(panel);QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_VERIFY2_WITH_TIMEOUT(!reader->aiState().value("plan").toMap().isEmpty(),qPrintable(reader->aiState().value("status").toString()),10000);QCOMPARE(server.requests.size(),0);
        const auto plan=reader->aiState().value("plan").toMap();QVERIFY(plan.value("is_local").toBool());
        auto *send=window->findChild<QQuickItem *>("sendAiRequest");QVERIFY(send);
        // Preparing a local preview can finish before the drawer enters the window.
        // Inject the pointer only after its real layout and clipping have settled.
        QVERIFY(settleReaderViewport(window));QVERIFY(send->isVisible() && send->isEnabled());
        const auto sendBounds=send->mapRectToScene(send->boundingRect());
        QVERIFY2(QRectF(QPointF(),QSizeF(window->size())).contains(sendBounds),qPrintable(QString("Send target outside window: %1,%2 %3x%4").arg(sendBounds.x()).arg(sendBounds.y()).arg(sendBounds.width()).arg(sendBounds.height())));
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,sendBounds.center().toPoint());
        QTRY_COMPARE(server.requests.size(),1);QVERIFY(reader->aiState().value("running").toBool());
        workspace.newTab();auto *other=workspace.activeReader();other->openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));QTRY_COMPARE_WITH_TIMEOUT(other->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(other->pendingCommands(),0,10000);
        QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("running").toBool(),10000);QVERIFY(other->aiState().value("output").toString().isEmpty());QVERIFY(reader->aiState().value("output").toString().contains("Answer"));QVERIFY(!reader->aiState().value("output").toString().contains("provider rationale"));QCOMPARE(reader->aiState().value("reasoning").toString(),QString("provider rationale"));QCOMPARE(reader->aiState().value("usage").toMap().value("total_tokens").toInt(),10);
        workspace.selectTab(0);QTest::qWait(200);QCOMPARE(server.requests.size(),1); // Reference images must remain text.
        auto *answer=window->findChild<QObject *>("aiAnswerText");QVERIFY(answer);QVERIFY(!answer->property("text").toString().contains("<img"));
        auto *usage=window->findChild<QObject *>("aiAnswerTextUsage");QVERIFY(usage);
        QCOMPARE(usage->property("text").toString(),QString("Tokens: 10 (2 cached input)"));
        const auto sentPages=plan.value("source_pages").toList();QVERIFY(!sentPages.isEmpty());const int unsent=reader->pageCount()+1;const auto beforeLink=readerSurfaceForTest(window)->property("currentPage").toInt();QVERIFY(QMetaObject::invokeMethod(panel,"followLink",Q_ARG(QVariant,QString("p.%1").arg(unsent))));QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),beforeLink);QVERIFY(readerSurfaceForTest(window)->property("operationStatus").toString().contains("cannot be verified"));QVERIFY(QMetaObject::invokeMethod(panel,"followLink",Q_ARG(QVariant,QString("p.%1").arg(sentPages.first().toInt()))));QTRY_COMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),sentPages.first().toInt()-1);
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(reader->startAi("local",plan));QTRY_COMPARE(server.requests.size(),2);QTRY_VERIFY(reader->aiState().value("output").toString().contains("chunk0"));reader->cancelAi();QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("running").toBool(),10000);QVERIFY(reader->aiState().value("status").toString().contains("Cancel",Qt::CaseInsensitive));QTRY_COMPARE_WITH_TIMEOUT(server.activeConnections(),0,10000);
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);auto *retry=window->findChild<QQuickItem *>("retryAiRequest");QVERIFY(retry);QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,retry->mapToScene(QPointF(retry->width()/2,retry->height()/2)).toPoint());QTRY_COMPARE(server.requests.size(),3);QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("running").toBool(),10000);QVERIFY(reader->aiState().value("output").toString().contains("retry succeeded"));
        QTRY_COMPARE(usage->property("text").toString(),QString("Tokens: 10"));
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(reader->startAi("local",plan));QTRY_COMPARE(server.requests.size(),4);QTRY_VERIFY_WITH_TIMEOUT(!reader->aiState().value("running").toBool(),10000);QVERIFY(reader->aiState().value("status").toString().contains("fixture rejection"));QVERIFY(reader->error().isEmpty());
        reader->invalidateAiPlan();QVERIFY(!reader->startAi("local",plan));QCOMPARE(server.requests.size(),4);
        QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_VERIFY(!reader->aiState().value("plan").toMap().isEmpty());QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(reader->startAi("local",reader->aiState().value("plan").toMap()));QTRY_COMPARE(server.requests.size(),5);
        // Closing must drain in-flight commands even for a hidden/background tab,
        // where the compositor need not drive QML animation timers.
        workspace.selectTab(1);window->hide();QVERIFY(reader->submit("ai_poll")>0);QVERIFY(reader->pendingCommands()>0);
        QPointer<ReaderController> closing=reader;workspace.closeTab(0);QTRY_VERIFY_WITH_TIMEOUT(closing.isNull(),10000);QTRY_COMPARE_WITH_TIMEOUT(server.activeConnections(),0,10000);QCOMPARE(workspace.activeReader(),other);
    }

void ReaderChecks::sessionCredentialsReuseSuccessfulReadsAndRejectStaleOrFailedReplies() {
        FakeCredentialStore store;QSignalSpy events(&store,&CredentialStore::finished);
        const QString first="https://provider-a.invalid/v1",second="https://provider-b.invalid/v1",secret="synthetic-session-secret";
        const auto a=store.read(first),b=store.read(first);QCOMPARE(store.requests.size(),1);store.reply(0,secret);QCOMPARE(events.size(),2);QCOMPARE(events[0][0].toULongLong(),a);QCOMPARE(events[1][0].toULongLong(),b);QCOMPARE(events[1][2].toString(),secret);
        events.clear();const auto cached=store.read(first);QVERIFY(events.isEmpty());QTRY_COMPARE(events.size(),1);QCOMPARE(events[0][0].toULongLong(),cached);QCOMPARE(events[0][2].toString(),secret);QCOMPARE(store.requests.size(),1);
        events.clear();store.clearSession();store.read(first);store.read(second);QCOMPARE(store.requests.size(),3);store.reply(1,secret);QCOMPARE(events.size(),1);QVERIFY(events[0][2].toString().isEmpty());QVERIFY(!events[0][3].toString().isEmpty());
        store.reply(2,{},"Synthetic vault locked");QCOMPARE(events.last()[3].toString(),QString("Synthetic vault locked"));store.read(second);QCOMPARE(store.requests.size(),4);store.reply(3);store.read(second);QCOMPARE(store.requests.size(),5);store.reply(4,secret);QCOMPARE(events.last()[2].toString(),secret);
        // A completion listener can switch providers between coalesced replies.
        store.clearSession();events.clear();const auto firstId=store.read(first);store.read(first);
        const auto connection=connect(&store,&CredentialStore::finished,&store,[&](quint64 id,const QString &,const QString &,const QString &){if(id==firstId)store.clearSession();});
        store.reply(5,secret);QCOMPARE(events.size(),2);QCOMPARE(events[0][2].toString(),secret);QVERIFY(events[1][2].toString().isEmpty());QVERIFY(!events[1][3].toString().isEmpty());disconnect(connection);
    }

void ReaderChecks::credentialChangesInvalidateOtherWindowsAndQueuedCacheHits() {
        const QString account="https://provider-session.invalid/v1",oldKey="synthetic-old-key",newKey="synthetic-new-key";
        FakeCredentialStore first,second;QSignalSpy a(&first,&CredentialStore::finished),b(&second,&CredentialStore::finished);
        first.read(account);first.reply(0,oldKey);second.read(account);second.reply(0,oldKey);a.clear();b.clear();
        first.read(account);second.write(account,newKey);QCOMPARE(second.requests.size(),2);QTRY_COMPARE(a.size(),1);QVERIFY(a[0][2].toString().isEmpty());QVERIFY(!a[0][3].toString().isEmpty());second.reply(1);
        second.read(account);QTRY_COMPARE(b.size(),2);QCOMPARE(b.last()[2].toString(),newKey);QCOMPARE(second.requests.size(),2);
        first.read(account);QCOMPARE(first.requests.size(),2);first.reply(1,newKey);a.clear();second.remove(account);first.read(account);QCOMPARE(first.requests.size(),3);second.reply(2);first.reply(2,oldKey);QVERIFY(a.last()[2].toString().isEmpty());QVERIFY(!a.last()[3].toString().isEmpty());
        first.read(account);QCOMPARE(first.requests.size(),4);first.reply(3);QVERIFY(a.last()[2].toString().isEmpty());QVERIFY(a.last()[3].toString().isEmpty());
        // An older write finishing after a provider switch cannot repopulate it.
        first.write(account,newKey);first.clearSession();first.reply(4);first.read(account);QCOMPARE(first.requests.size(),6);first.reply(5,{},"Synthetic read failure");QCOMPARE(a.last()[3].toString(),QString("Synthetic read failure"));
        first.write(account,newKey);first.reply(6,{},"Synthetic write failure");QCOMPARE(a.last()[3].toString(),QString("Synthetic write failure"));
        first.read(account);QCOMPARE(first.requests.size(),8);first.reply(7,oldKey);QCOMPARE(a.last()[2].toString(),oldKey);
    }

void ReaderChecks::changingAiSettingsRejectsAnOldPendingCredentialReply() {
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *reader=view.workspace.activeReader();
        readerSurfaceForTest(view.window)->setProperty("credentialReadId",123);readerSurfaceForTest(view.window)->setProperty("pendingAiReader",QVariant::fromValue(reader));readerSurfaceForTest(view.window)->setProperty("pendingAiPlan",QVariantMap{{"host","old-provider.invalid"}});
        readerSurfaceForTest(view.window)->setProperty("aiSettings",QVariantMap{{"baseUrl","https://new-provider.invalid/v1"},{"model","synthetic-model"}});
        QCOMPARE(readerSurfaceForTest(view.window)->property("credentialReadId").toDouble(),-1.0);QVERIFY(!readerSurfaceForTest(view.window)->property("pendingAiReader").value<QObject *>());QCOMPARE(readerSurfaceForTest(view.window)->property("credentialSessionBaseUrl").toString(),QString("https://new-provider.invalid/v1"));
        emit view.workspace.credentials()->finished(123,"read","synthetic-late-key",{});QVERIFY(!reader->aiState().value("running").toBool());
    }

void ReaderChecks::secureCredentialRoundTripUsesAnIsolatedEphemeralAccount() {
        if(!qEnvironmentVariableIsSet("LYRA_READER_CHECK_VAULT"))QSKIP("Opt-in real vault check; use LYRA_READER_CHECK_VAULT=1 with an unlocked system vault");
        CredentialStore store;QSignalSpy events(&store,&CredentialStore::finished);
        const auto token=QUuid::createUuid().toString(QUuid::WithoutBraces),account="https://lyra-vault-check-"+token+".invalid/v1",secret="ephemeral-test-"+token;
        const auto completion=[&](quint64 id) {
            QElapsedTimer timer;timer.start();
            while(timer.elapsed()<15000) {
                while(!events.isEmpty()){const auto event=events.takeFirst();if(event[0].toULongLong()==id)return event;}
                events.wait(int(qMin<qint64>(1000,15000-timer.elapsed())));
            }
            return QVariantList{};
        };
        const auto written=completion(store.write(account,secret));
        store.clearSession(); // Force an actual vault read, not the successful-write cache.
        const bool wrote=!written.isEmpty(),writeOk=wrote && written[3].toString().isEmpty();
        QString failure=wrote ? written[3].toString() : QString{};bool readOk=false,removed=false,absent=false;
        if(writeOk){const auto event=completion(store.read(account));readOk=!event.isEmpty() && event[2].toString()==secret && event[3].toString().isEmpty();if(!event.isEmpty() && !readOk)failure=event[3].toString();}
        const auto deleted=completion(store.remove(account));removed=!deleted.isEmpty() && deleted[3].toString().isEmpty();if(!deleted.isEmpty() && !removed)failure=deleted[3].toString();
        if(removed){const auto event=completion(store.read(account));absent=!event.isEmpty() && event[2].toString().isEmpty() && event[3].toString().isEmpty();}
        QVERIFY2(wrote && writeOk && readOk && removed && absent,qPrintable(failure.isEmpty()?QString("System vault did not complete the isolated round trip"):failure));
    }

void ReaderChecks::coldNarrativeCitationsAndBooktabsPreviewTheIndexedRegion() { NativeCorpus::coldNarrativeAndTablePreviews(root); }

void ReaderChecks::realLockedPapersUseNativeReferenceCrops() { NativeCorpus::realPapers(root); }

void ReaderChecks::documentCommentsStayLiteralAndDoNotLoadRemoteImages() {
        MockChatServer server;QVERIFY(server.listen());QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/literal.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        WorkspaceController workspace;QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);workspace.openFile(QUrl::fromLocalFile(path));auto *reader=workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        const auto note="<b>Literal annotation</b><img src='"+server.baseUrl()+"/unwanted-image'>";
        reader->submit("mark_create",{{"entry",QVariantMap{{"kind","square"},{"page",0},{"version",1},{"rect",QVariantMap{{"x",100},{"y",100},{"width",100},{"height",70}}},{"color","#E8BC55FF"},{"note",note},{"strokeWidth",2}}}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showSidebar",Q_ARG(QVariant,"annotations")));QTest::qWait(700);QCOMPARE(server.requests.size(),0);
        QCOMPARE(reader->data().value("marks").toMap().value("annotations").toList().first().toMap().value("note").toString(),note);
    }

void ReaderChecks::pageTextViewExposesReadOnlyAccessibleTextAndKeyboardSelection() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto firstPath=scratch.path()+"/reading.pdf",secondPath=scratch.path()+"/other.pdf";
        QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",firstPath));QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",secondPath));
        WorkspaceController workspace;auto &reader=*workspace.activeReader();QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("reader",&reader);engine.rootContext()->setContextProperty("workspace",&workspace);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
        reader.openFile(QUrl::fromLocalFile(firstPath));QTRY_COMPARE_WITH_TIMEOUT(reader.pageCount(),3,10000);QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);
        const bool shortcutFocus=QGuiApplication::platformName()=="offscreen" || QGuiApplication::focusWindow()==window;
        auto *readAction=window->findChild<QObject *>("readPageTextAction");QVERIFY(readAction);
        if(shortcutFocus)QTest::keyClick(window,Qt::Key_R,Qt::ControlModifier|Qt::ShiftModifier);
        else {qInfo()<<"Window lacks native shortcut focus; exercise its real Action. Global native shortcut coverage remains pending.";QVERIFY(QMetaObject::invokeMethod(readAction,"trigger",Q_ARG(QObject *,nullptr)));}
        auto *view=window->findChild<QQuickItem *>("pageTextView");auto *text=window->findChild<QQuickItem *>("accessiblePageText");QVERIFY(view && text);QTRY_VERIFY(view->isVisible());
        QTRY_VERIFY(!text->property("text").toString().isEmpty());QVERIFY(text->property("readOnly").toBool());QCOMPARE(text->property("textFormat").toInt(),int(Qt::PlainText));
        const auto snapshots=qEnvironmentVariable("LYRA_READER_CHECK_SNAPSHOTS");if(!snapshots.isEmpty())QVERIFY(window->grabWindow().save(snapshots+"/lyrareader-page-text.png"));
        text->forceActiveFocus();QTest::keyClick(window,Qt::Key_A,Qt::ControlModifier);QCOMPARE(text->property("selectedText").toString(),text->property("text").toString());
        auto *interface=QAccessible::queryAccessibleInterface(text);QVERIFY(interface);QCOMPARE(interface->role(),QAccessible::EditableText);
        auto *accessible=interface->textInterface();QVERIFY(accessible);QCOMPARE(accessible->characterCount(),text->property("text").toString().size());QVERIFY(interface->state().readOnly);QVERIFY(!interface->state().editable);QVERIFY(interface->text(QAccessible::Name).contains("Page 1"));
        QTest::keyClick(window,Qt::Key_Home,Qt::ControlModifier);QCOMPARE(text->property("cursorPosition").toInt(),0);QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),0);
        QTest::keyClick(window,Qt::Key_PageDown,Qt::AltModifier);QTRY_COMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),1);QTRY_VERIFY(text->property("text").toString().contains("Page 2"));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"saveReadingPosition"));QCOMPARE(workspace.viewState(&reader).value("page").toInt(),1);QVERIFY(!workspace.viewState(&reader).contains("offset"));
        workspace.newTab();workspace.activeReader()->openFile(QUrl::fromLocalFile(secondPath));QTRY_COMPARE_WITH_TIMEOUT(workspace.activeReader()->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(workspace.activeReader()->pendingCommands(),0,10000);
        workspace.selectTab(0);QTRY_COMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),1);QTRY_VERIFY(text->property("text").toString().contains("Page 2"));text->forceActiveFocus();
        QTest::keyClick(window,Qt::Key_PageUp,Qt::AltModifier);QTRY_COMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),0);
        if(shortcutFocus)QTest::keyClick(window,Qt::Key_R,Qt::ControlModifier|Qt::ShiftModifier);
        else QVERIFY(QMetaObject::invokeMethod(readAction,"trigger",Q_ARG(QObject *,nullptr)));
        QTRY_VERIFY(!view->isVisible());
        QTRY_VERIFY_WITH_TIMEOUT(visualItem(window->contentItem(),"pdfPage0") && visualItem(window->contentItem(),"pdfPage0")->property("texturesReady").toBool(),10000);

        auto *canvas=visualItem(window->contentItem(),"documentCanvas");
        auto *list=visualItem(window->contentItem(),"pageList");
        auto *done=window->findChild<QQuickItem *>("pageTextDone");
        QVERIFY(canvas && list && done);
        auto *surface=readerSurfaceForTest(window);
        for(bool escape:{true,false}) {
            if(!escape) {
                window->resize(680,480);
                QTRY_VERIFY(canvas->height()<460);
            }
            QTRY_VERIFY(!surface->property("positionRestoring").toBool());
            QTRY_VERIFY(!surface->property("windowGeometryChanging").toBool());
            QTRY_VERIFY(!canvas->property("pendingHeightChange").toBool());
            QTRY_VERIFY(window->activeFocusItem() && canvas->isAncestorOf(window->activeFocusItem()));
            const double origin=list->property("originY").toDouble();
            QVERIFY(list->setProperty("contentY",origin+86));
            QTRY_COMPARE(list->property("contentY").toDouble(),origin+86);
            QVERIFY(QMetaObject::invokeMethod(surface,"saveReadingPosition"));
            const auto offset=workspace.viewState(&reader).value("offset");
            QVERIFY(offset.isValid());
            QVERIFY(QMetaObject::invokeMethod(readAction,"trigger",Q_ARG(QObject *,nullptr)));
            QTRY_VERIFY(view->isVisible() && text->hasActiveFocus());
            QVERIFY(canvas->isVisible() && !canvas->isEnabled());
            QVERIFY(view->width()<=500 && view->height()<=460);
            QCOMPARE(view->width(),qMin(500.,canvas->width()-16));
            QCOMPARE(view->height(),qMin(460.,canvas->height()-16));
            QVERIFY(qAbs(view->x()+view->width()/2-canvas->width()/2)<=1);
            QVERIFY(qAbs(view->y()+view->height()/2-canvas->height()/2)<=1);
            QCOMPARE(list->property("contentY").toDouble(),origin+86);
            QVERIFY(QMetaObject::invokeMethod(surface,"saveReadingPosition"));
            QCOMPARE(workspace.viewState(&reader).value("offset"),offset);
            if(escape) QTest::keyClick(window,Qt::Key_Escape);
            else QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,done->mapToScene(done->boundingRect().center()).toPoint());
            QTRY_VERIFY(!view->isVisible());
            QVERIFY(canvas->isEnabled());
            QTRY_VERIFY(window->activeFocusItem() && canvas->isAncestorOf(window->activeFocusItem()));
            QCOMPARE(list->property("contentY").toDouble(),origin+86);
        }
    }

void ReaderChecks::performanceFramesRequireSceneSyncAfterReadiness() {
    // Drive the window signals without rendering or relying on wall-clock sleeps.
    QQuickWindow window;
    Performance::Frames frames(&window);
    window.beforeSynchronizing();
    frames.arm();
    window.frameSwapped();
    QCOMPARE(frames.queued(),0);
    window.beforeSynchronizing();
    window.frameSwapped();
    const auto first=frames.queued();
    QVERIFY(first>0);
    window.beforeSynchronizing();
    window.frameSwapped();
    QCOMPARE(frames.queued(),first);

    frames.clear();
    frames.arm();
    window.beforeSynchronizing();
    frames.clear();
    frames.arm();
    window.frameSwapped();
    QCOMPARE(frames.queued(),0);
    window.beforeSynchronizing();
    window.frameSwapped();
    QVERIFY(frames.queued()>0);
    QCOMPARE(frames.intervals(0,Performance::now()).size(),1);
}

void ReaderChecks::renderingPerformanceRecordsRealQueueLatencyFramesAndRss() {
        if(!qEnvironmentVariableIsSet("LYRA_READER_CHECK_PERFORMANCE"))QSKIP("Opt-in native performance run; use LYRA_READER_CHECK_PERFORMANCE=1");
        const auto publish=[](const QVariantMap &report) {
            const auto output=qEnvironmentVariable("LYRA_READER_PERF_OUTPUT");
            if(!output.isEmpty()){QSaveFile file(output);const auto bytes=QJsonDocument::fromVariant(report).toJson();if(!file.open(QIODevice::WriteOnly) || file.write(bytes)!=bytes.size() || !file.commit())return false;}
            qInfo().noquote()<<"lyra-reader-performance:"<<QJsonDocument::fromVariant(report).toJson(QJsonDocument::Compact);return true;
        };
        const auto input=qEnvironmentVariable("LYRA_READER_PERF_PDF",QCoreApplication::applicationDirPath()+"/fixtures/qt-nine-pages.pdf");
        bool validPage=false;const int pageIndex=qEnvironmentVariable("LYRA_READER_PERF_PAGE","0").toInt(&validPage);QVERIFY(validPage && pageIndex>=0);
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto fixture=scratch.path()+"/performance.pdf";QVERIFY(QFile::copy(input,fixture));
        ReaderController reader;QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("reader",&reader);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);window->setPersistentSceneGraph(false);
        readerSurfaceForTest(window)->setProperty("requestedPage",pageIndex);
        const bool precisePacing = qEnvironmentVariableIsSet("LYRA_READER_PERF_PRECISE_INPUT");
        const QString inputMode = precisePacing ? QStringLiteral("precise-timer") : QStringLiteral("qwait");
        constexpr int inputsPerBurst = 12;
        constexpr int inputIntervalMs = 16;
        const bool native=QGuiApplication::platformName()!="offscreen";
        if(native)window->setMaximumSize(QSize(1200,820));window->resize(1200,820);
        if(native) {
            const auto windowToken=qEnvironmentVariable("LYRA_READER_PERF_WINDOW_TOKEN");
            if(!windowToken.isEmpty())window->setTitle(QStringLiteral("LyraReader performance ")+windowToken.left(80));
            // Optional grace for an external compositor-aware runner to activate this
            // process's own window. Qt's X11 active flag alone can be stale on XWayland.
            const auto activationGrace=qEnvironmentVariableIntValue("LYRA_READER_PERF_ACTIVATION_WAIT_MS");
            QVERIFY(activationGrace>=0 && activationGrace<=5000);
            if(activationGrace)QTest::qWait(activationGrace);
            const bool exposed=QTest::qWaitForWindowExposed(window,5000);
            if(exposed)window->requestActivate();
            if(!exposed || !QTest::qWaitForWindowActive(window,2500)) {
                QVERIFY(publish({{"schema",2},{"phase","preflight"},{"qt",qVersion()},{"platform",QGuiApplication::platformName()},
                    {"requestedBackend",graphicsBackend.isEmpty()?qEnvironmentVariable("QSG_RHI_BACKEND"):graphicsBackend},{"windowActive",window->isActive()},{"windowExposed",window->isExposed()},
                    {"inputMode",inputMode},{"interactivePresentationMeasured",false},{"inputBurstsAttempted",false},{"reason",exposed ? "Native window could not obtain keyboard focus; no interactive timing was attempted." : "Native window was not exposed within the preflight timeout; no interactive timing was attempted."}}));
                QSKIP("Native window was not exposed or active; input bursts were not attempted. Diagnostic JSON was saved.");
            }
        }
        Performance::Frames frames(window),visibleFrames(window);QList<double> inputIntervals,refinement,visibleRefinement,guiIntervals,inputPacing,burstDurations,zoomApply,navigationApply,eventPump,timerSlip;
        qint64 peakRss=Performance::memory("VmRSS"),lastTick=Performance::now();
        bool focusMaintained=true;
        QTimer sampler;connect(window,&QWindow::activeChanged,&sampler,[&]{if(native && !window->isActive())focusMaintained=false;});
        sampler.setInterval(10);connect(&sampler,&QTimer::timeout,window,[&] {
            const auto time=Performance::now();guiIntervals.append((time-lastTick)/1000.0);lastTick=time;peakRss=qMax(peakRss,Performance::memory("VmRSS"));
        });sampler.start();
        const auto openStart=Performance::now();reader.openFile(QUrl::fromLocalFile(fixture));
        QTRY_VERIFY_WITH_TIMEOUT(reader.pageCount()>0,60000);QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,60000);
        QVERIFY(pageIndex<reader.pageCount());
        const auto textured=[&]{auto *page=visualItem(window->contentItem(),QString("pdfPage%1").arg(pageIndex));return page && page->property("texturesReady").toBool();};
        QTRY_VERIFY_WITH_TIMEOUT(textured(),30000);frames.arm();window->update();QTRY_VERIFY_WITH_TIMEOUT(frames.queued()>0,10000);
        const auto openMs=(frames.queued()-openStart)/1000.0;
        auto *view=window->findChild<QQuickItem *>("pageList");QVERIFY(view);readerSurfaceForTest(window)->setProperty("fitting",false);
        QList<double> untilVisibleReady,visibleReadyToQueue,untilDrainedReady,drainedReadyToQueue;
        bool validTrialCount=true;
        const auto trialSetting=qEnvironmentVariable("LYRA_READER_PERF_TRIALS");
        const int trials=trialSetting.isEmpty()?30:trialSetting.toInt(&validTrialCount);
        QVERIFY2(validTrialCount && trials>=3 && trials<=30,"Diagnostic trial count must be 3...30; default remains 30");
        for(int trial=0;trial<trials;++trial) {
            frames.clear();visibleFrames.clear();const auto begin=Performance::now();qint64 lastInput=begin;
            const auto scheduled = [=](int step) { return begin + qint64(step) * inputIntervalMs * 1000; };
            const auto applyInput = [&](int step) {
                const auto inputTime=Performance::now();if(step)inputPacing.append((inputTime-lastInput)/1000.0);lastInput=inputTime;
                if(precisePacing)timerSlip.append((inputTime-scheduled(step))/1000.0);
                const auto scale=step%3==0?2.7:step%3==1?4.0:3.6;
                if(!QMetaObject::invokeMethod(readerSurfaceForTest(window),"changeZoom",Q_ARG(QVariant,scale),Q_ARG(QVariant,0),Q_ARG(QVariant,0)))return false;
                const auto zoomDone=Performance::now();zoomApply.append((zoomDone-inputTime)/1000.0);
                view->setProperty("contentX",double((step+trial)%8*70));
                if(!QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,pageIndex),Q_ARG(QVariant,double(200+(step+trial)%8*70)/scale)))return false;
                navigationApply.append((Performance::now()-zoomDone)/1000.0);
                return true;
            };
            if(precisePacing) {
                QEventLoop burst;
                QTimer input;
                input.setTimerType(Qt::PreciseTimer);
                input.setSingleShot(true);
                int step = 0;
                const auto dispatch = [&] {
                    const bool delivered = applyInput(step);
                    if(delivered)++step;
                    if(!delivered || step == inputsPerBurst) {
                        burst.quit();
                        return;
                    }
                    // Dispatch at most one input per event turn, even when a deadline was missed.
                    const qint64 untilDeadline = scheduled(step) - Performance::now();
                    input.start(untilDeadline > 0 ? int((untilDeadline + 999) / 1000) : 0);
                };
                connect(&input,&QTimer::timeout,&burst,dispatch);
                QTimer::singleShot(5000,&burst,&QEventLoop::quit);
                dispatch();
                if(input.isActive())burst.exec();
                QVERIFY2(step == inputsPerBurst,"The precise input burst did not deliver all steps");
            } else {
                for(int step=0;step<inputsPerBurst;++step) {
                    QVERIFY(applyInput(step));
                    const auto navigationDone = Performance::now();
                    if(step+1<inputsPerBurst) {
                        QTest::qWait(inputIntervalMs);
                        eventPump.append((Performance::now()-navigationDone)/1000.0);
                    }
                }
            }
            const auto endInput=Performance::now();
            burstDurations.append((endInput-begin)/1000.0);
            qint64 visibleReady=0,drainedReady=0;
            // Dispatch raster completions as the application does. QtTest's
            // polling sleeps can serialize a chain of queued tile deliveries.
            QEventLoop settlement;
            QTimer ready;
            ready.setTimerType(Qt::PreciseTimer);
            ready.setInterval(5);
            connect(&ready,&QTimer::timeout,&settlement,[&]{
                if(frames.queued() && visibleFrames.queued()){settlement.quit();return;}
                if(!textured())return;
                if(!visibleReady){visibleReady=Performance::now();visibleFrames.arm();window->update();}
                if(!drainedReady && reader.pendingRasters()==0){drainedReady=Performance::now();frames.arm();window->update();}
            });
            ready.start();
            QTimer::singleShot(2000,&ready,[&,trial] {
                auto *page=visualItem(window->contentItem(),QString("pdfPage%1").arg(pageIndex));
                QVariantMap state{{"trial",trial},{"currentPage",readerSurfaceForTest(window)->property("currentPage")},{"zoom",readerSurfaceForTest(window)->property("zoom")},{"contentY",view->property("contentY")},{"originY",view->property("originY")},{"pendingRasters",reader.pendingRasters()},{"error",reader.error()},{"jobs",RasterJobs::statistics()},{"budget",RenderBudget::statistics()}};
                if(page){state.insert("visibleRegion",page->property("visibleRegion"));state.insert("refined",page->property("refined"));state.insert("texturesReady",page->property("texturesReady"));state.insert("sceneY",page->mapToScene(QPointF(0,0)).y());}else state.insert("pageMissing",true);
                qInfo().noquote()<<"lyra-reader-performance-pending:"<<QJsonDocument::fromVariant(state).toJson(QJsonDocument::Compact);
            });
            QTimer::singleShot(30000,&settlement,&QEventLoop::quit);
            settlement.exec();
            ready.stop();
            QVERIFY2(frames.queued() && visibleFrames.queued(),"Timed out waiting for synchronized visible and drained scene queues.");
            untilVisibleReady.append((visibleReady-lastInput)/1000.0);
            visibleReadyToQueue.append((visibleFrames.queued()-visibleReady)/1000.0);
            untilDrainedReady.append((drainedReady-lastInput)/1000.0);
            drainedReadyToQueue.append((frames.queued()-drainedReady)/1000.0);
            refinement.append((frames.queued()-lastInput)/1000.0);visibleRefinement.append((visibleFrames.queued()-lastInput)/1000.0);inputIntervals.append(frames.intervals(begin,endInput));
            if(qEnvironmentVariableIsSet("LYRA_READER_PERF_TRACE"))qInfo()<<"lyra-reader-performance-trial:"<<trial+1<<"visible-ms"<<visibleRefinement.last()<<"drained-ms"<<refinement.last()<<"burst-ms"<<burstDurations.last()<<"active"<<window->isActive();
            if(!focusMaintained || (native && trial>=2 && inputIntervals.isEmpty()))break;
        }
        sampler.stop();
        QVariantMap report{{"schema",2},{"phase","bursts"},{"qt",qVersion()},{"platform",QGuiApplication::platformName()},{"graphicsApi",int(window->rendererInterface()->graphicsApi())},{"requestedBackend",graphicsBackend.isEmpty()?qEnvironmentVariable("QSG_RHI_BACKEND"):graphicsBackend},
            {"architecture",QSysInfo::currentCpuArchitecture()},{"fixture",QFileInfo(input).fileName()},{"pages",reader.pageCount()},{"pageIndex",pageIndex},{"windowWidth",window->width()},{"windowHeight",window->height()},{"devicePixelRatio",window->effectiveDevicePixelRatio()},
            {"settlementDispatch","qt-event-loop"},{"readyPollIntervalMs",5},
            {"lastInputToVisibleReadyMs",Performance::distribution(untilVisibleReady)},
            {"visibleReadyToQueueMs",Performance::distribution(visibleReadyToQueue)},
            {"lastInputToDrainedReadyMs",Performance::distribution(untilDrainedReady)},
            {"drainedReadyToQueueMs",Performance::distribution(drainedReadyToQueue)},
            {"pdfOpenToTexturedFrameQueueMs",openMs},{"lastInputToTexturedFrameQueueMs",Performance::distribution(refinement)},{"lastInputToVisibleTextureFrameQueueMs",Performance::distribution(visibleRefinement)},{"synchronousZoomApplyMs",Performance::distribution(zoomApply)},{"synchronousPanNavigateApplyMs",Performance::distribution(navigationApply)},{"requestedSixteenMsEventPumpMs",Performance::distribution(eventPump)},{"duringInputFrameQueueIntervalsMs",Performance::distribution(inputIntervals)},
            {"trialsRequested",trials},{"trialsCompleted",refinement.size()},{"inputsPerBurst",inputsPerBurst},{"targetInputIntervalMs",inputIntervalMs},{"inputMode",inputMode},{"inputTimerSlipMs",Performance::distribution(timerSlip)},{"actualInputIntervalsMs",Performance::distribution(inputPacing)},{"inputBurstDurationMs",Performance::distribution(burstDurations)},{"percentileMethod","lower order statistic"},
            {"guiTenMsTimerIntervalsMs",Performance::distribution(guiIntervals)},{"rssPeakSampledBytes",peakRss},{"rssFinalBytes",Performance::memory("VmRSS")},{"processLifetimeRssHighWaterBytes",Performance::memory("VmHWM")},
            {"renderResources",RenderBudget::statistics()},{"rasterJobs",RasterJobs::statistics()},{"cpuLruKiB",ReaderController::cpuCacheKiB()},
            {"interactivePresentationMeasured",false},{"inputFrameQueuesObserved",inputIntervals.size()>=6 && focusMaintained},
            {"sceneSyncAfterReadinessRequired",true},{"processCountersEnabled",Performance::sampleProcessCounters()},{"inputBurstsAttempted",true},{"nativeFocusRequired",native},{"focusMaintained",focusMaintained},{"windowExposed",window->isExposed()},{"windowActive",window->isActive()},
            {"measurementNotes","Up to thirty 12-input zoom/pan bursts targeting 16 ms; actual intervals are recorded. The qwait mode waits after each completed input; precise-timer mode delivers one input per event turn at absolute deadlines and records callback lateness separately. Last input starts before applying its zoom/pan change and includes GUI handling and 5 ms readiness polling. The drained-texture latency waits for all reader raster requests; visible-texture latency waits for just the current page textures and its next queued frame. Synchronous zoom/navigation and qWait event-pump time are separate. The latter also includes GUI/render synchronization. Optional trace is emitted outside the input burst. frameSwapped is a queued frame signal, not physical display FPS. Insufficient frame callbacks during input or lost native focus stops the trial set. Only a scene synchronized after readiness can qualify. Process counters require LYRA_READER_PERF_SAMPLE_RSS=1 and are -1 when unavailable. Source accounting includes pre-raster reservations; driver allocations and chrome are outside the pixel payload ledger."}};
        QVERIFY(publish(report));
        QVERIFY(RenderBudget::statistics().value("residentPeakBytes").toLongLong()<=RenderBudget::residentLimit);
        QVERIFY(RenderBudget::statistics().value("texturePeakBytes").toLongLong()<=RenderBudget::textureLimit);
        QVERIFY(RasterJobs::statistics().value("peakRunning").toInt()<=RasterJobs::maximumRunning);
        if(inputIntervals.size()<6 || !focusMaintained)QSKIP("Insufficient input-period frames or lost native focus; interactive performance remains unmeasured. Diagnostic JSON was saved.");
    }

void ReaderChecks::scrollbarDragTracksQtInputTextureReadinessAndResidualWork() {
        if(!qEnvironmentVariableIsSet("LYRA_READER_CHECK_SCROLL_DRAG"))QSKIP("Opt-in Qt scrollbar-injection measurement; use LYRA_READER_CHECK_SCROLL_DRAG=1.");
        QTemporaryDir scratch;
        QVERIFY(scratch.isValid());
        const auto input=qEnvironmentVariable("LYRA_READER_SCROLL_DRAG_PDF",root+"/tests/fixtures/index-past-120.pdf");
        const QString fixture=scratch.filePath("scroll-drag-fixture.pdf");
        QVERIFY(QFile::copy(input,fixture));
        QFile frozen(fixture);
        QVERIFY(frozen.open(QIODevice::ReadOnly));
        QCryptographicHash fingerprint(QCryptographicHash::Sha256);
        QVERIFY(fingerprint.addData(&frozen));
        frozen.close();
        const auto fixtureHash=QString::fromLatin1(fingerprint.result().toHex());
        NativeCorpus::Viewer viewer;
        auto *window=viewer.window;
        QVERIFY(window);
        window->resize(1200,820);
        viewer.workspace.openFile(QUrl::fromLocalFile(fixture));
        auto *reader=viewer.workspace.activeReader();
        QTRY_VERIFY_WITH_TIMEOUT(reader->pageCount()>0 && !reader->pendingCommands(),15000);
        QVERIFY2(reader->pageCount()>=30,"Scrollbar trials need at least 30 similarly sized pages.");
        QVERIFY(settleReaderViewport(window));
        auto *viewport=visualItem(window->contentItem(),"pageList");
        auto *bar=visualItem(window->contentItem(),"documentVerticalScrollBar");
        QVERIFY(viewport && bar);
        auto *thumb=bar->property("contentItem").value<QQuickItem *>();
        QVERIFY(thumb);
        QTRY_VERIFY_WITH_TIMEOUT(bar->isVisible() && thumb->height()>0 && bar->height()>thumb->height()+100,5000);

        const auto focusedPage=[&] {return readerSurfaceForTest(window)->property("currentPage").toInt();};
        const auto itemAtPage=[&](int page) {
            return qobject_cast<PageItem *>(visualItem(window->contentItem(),"pdfPage"+QString::number(page)));
        };
        const auto texturesReady=[&](int page) {
            const auto *item=itemAtPage(page);
            return item && item->refined() && item->texturesReady();
        };
        QTRY_VERIFY_WITH_TIMEOUT(texturesReady(focusedPage()),15000);
        Performance::Frames frames(window);
        struct RasterMilestones {
            qint64 firstReady=0;
            qint64 lastReady=0;
            int pageCount=0;
            int tileCount=0;
            int pressureCount=0;

            void markReady() {
                lastReady=Performance::now();
                if(!firstReady)firstReady=lastReady;
            }
        };
        QHash<int,RasterMilestones> rasterMilestones;
        QObject observer;
        connect(reader,&ReaderController::pageReady,&observer,[&](int page,double) {
            auto &observed=rasterMilestones[page];
            observed.markReady();
            ++observed.pageCount;
        });
        connect(reader,&ReaderController::tileReady,&observer,[&](int page) {
            auto &observed=rasterMilestones[page];
            observed.markReady();
            ++observed.tileCount;
        });
        connect(reader,&ReaderController::rasterPressure,&observer,[&](int page) {
            ++rasterMilestones[page].pressureCount;
        });
        QVariantList samples;
        QList<double> settleTimes, drainTimes, actualMoveIntervals, inputIntervals, releaseDispatch,
            readyDelays, queueDelays, initialVisits, repeatVisits;
        bool qtActiveThroughout=window->isActive(),exposedThroughout=window->isExposed();
        QObject activity;
        connect(window,&QWindow::activeChanged,&activity,[&]{if(!window->isActive())qtActiveThroughout=false;});
        QSet<int> visited{focusedPage()};
        int maximumPending=0;
        qint64 sampledRss=Performance::memory("VmRSS");
        const auto begin=Performance::now();
        const std::array<double,6> destinations{.38,.84,.38,.14,.84,.14};
        constexpr int trialCount=30;
        constexpr int readyPollIntervalMs=5;
        for(int trial=0;trial<trialCount;++trial) {
            const double destination=destinations[trial%destinations.size()];
            const int previous=focusedPage();
            const auto start=thumb->mapToScene(QPointF(thumb->width()/2,thumb->height()/2)).toPoint();
            const double top=bar->property("topPadding").toDouble()+thumb->height()/2;
            const double bottom=bar->height()-bar->property("bottomPadding").toDouble()-thumb->height()/2;
            const auto end=bar->mapToScene(QPointF(bar->width()/2,top+(bottom-top)*destination)).toPoint();
            const auto initialPosition=bar->property("position").toDouble();
            const auto startCancelled=RasterJobs::statistics().value("cancelled").toLongLong();
            const auto planCountAtPress=reader->tilePlanBatches();
            rasterMilestones.clear();
            QTest::mouseMove(window,start);
            QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,start);
            QVERIFY(bar->property("pressed").toBool());
            frames.clear();
            const auto firstMove=Performance::now();
            auto lastMove=firstMove;
            for(int step=1;step<=12;++step) {
                const auto now=Performance::now();
                if(step>1)actualMoveIntervals.append((now-lastMove)/1000.0);
                lastMove=now;
                QTest::mouseMove(window,start+(end-start)*(step/12.0));
                QTest::qWait(16);
                maximumPending=qMax(maximumPending,reader->pendingRasters());
                if(!window->isExposed())exposedThroughout=false;
                sampledRss=qMax(sampledRss,Performance::memory("VmRSS"));
            }
            const int pageBeforeRelease=focusedPage();
            const bool readyBeforeRelease=texturesReady(pageBeforeRelease);
            const auto released=Performance::now();
            QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,end);
            const auto releaseReturned=Performance::now();
            const auto queuedAtRelease=reader->pendingRasters();
            const int pageAtRelease=focusedPage();
            const bool immediateBackdrop=itemAtPage(pageAtRelease) && itemAtPage(pageAtRelease)->backdropVisible();
            QVERIFY(!bar->property("pressed").toBool());
            QVERIFY(qAbs(bar->property("position").toDouble()-initialPosition)>.12);
            QTRY_VERIFY(focusedPage()!=previous);
            const auto selected=focusedPage();
            QVERIFY2(qAbs(selected/double(reader->pageCount()-1)-destination)<.12,"The thumb did not reach the requested part of the document.");
            qint64 readyObserved=0;
            qint64 drained=0;
            QEventLoop settlement;
            const auto poll=[&] {
                if(focusedPage()!=selected || !texturesReady(selected))return;
                if(!readyObserved){readyObserved=Performance::now();frames.arm();window->update();}
                if(!drained && !reader->pendingRasters())drained=Performance::now();
                if(drained && frames.queued()>0)settlement.quit();
            };
            QTimer ready;
            ready.setTimerType(Qt::PreciseTimer);
            ready.setInterval(readyPollIntervalMs);
            connect(&ready,&QTimer::timeout,&ready,poll);
            poll();
            if(!drained || frames.queued()==0) {
                // Let posted raster completions wake the dispatcher, as in the
                // application. Test polling sleeps can pace a chain of tile jobs.
                ready.start();
                QTimer::singleShot(15000,&settlement,&QEventLoop::quit);
                settlement.exec();
                ready.stop();
            }
            QVERIFY2(frames.queued()>0 && drained>0,"Reader did not settle after the scroll thumb was released.");
            QCOMPARE(focusedPage(),selected);
            settleTimes.append((frames.queued()-released)/1000.0);
            drainTimes.append((drained-released)/1000.0);
            const auto intervals=frames.intervals(firstMove,released);
            inputIntervals.append(intervals);
            releaseDispatch.append((releaseReturned-released)/1000.0);
            readyDelays.append((readyObserved-released)/1000.0);
            queueDelays.append((frames.queued()-readyObserved)/1000.0);
            (visited.contains(selected)?repeatVisits:initialVisits).append(settleTimes.last());
            const auto raster=rasterMilestones.value(selected);
            const auto relativeToRelease=[&](qint64 timestamp) -> QVariant {
                if(!timestamp)return QVariant::fromValue(nullptr);
                return (timestamp-released)/1000.0;
            };
            const QVariantMap milestones{
                {"readyBeforeRelease",pageBeforeRelease==selected && readyBeforeRelease},
                {"releaseDispatchMs",(releaseReturned-released)/1000.0},
                {"targetFirstRasterReadyMs",relativeToRelease(raster.firstReady)},
                {"targetLastRasterReadyMs",relativeToRelease(raster.lastReady)},
                {"targetPageResults",raster.pageCount},{"targetTileResults",raster.tileCount},
                {"targetPressureSignals",raster.pressureCount},
                {"releaseToReadyPollMs",relativeToRelease(readyObserved)},
                {"readyPollToFrameQueueMs",(frames.queued()-readyObserved)/1000.0},
                {"readerTilePlanBatches",reader->tilePlanBatches()-planCountAtPress},
            };
            samples.append(QVariantMap{{"fromPage",previous},{"pageAtRelease",pageAtRelease},{"landedPage",selected},
                {"revisited",visited.contains(selected)},{"backdropVisibleAtRelease",immediateBackdrop},
                {"draggedThumbFraction",destination},{"rasterRequestsAtRelease",queuedAtRelease},
                {"cancelledRastersDuringTrial",RasterJobs::statistics().value("cancelled").toLongLong()-startCancelled},
                {"releaseToRefinedFrameQueueMs",settleTimes.last()},{"releaseToDrainObservedMs",drainTimes.last()},
                {"inputFrameQueueIntervalsMs",Performance::distribution(intervals)},{"readiness",milestones}});
            visited.insert(selected);
        }
        QCOMPARE(samples.size(),trialCount);
        QVERIFY(visited.size()>=4);
        const QVariantMap result{{"schema",1},{"complete",true},{"input","QtTest mouse events delivered to the real Qt Quick scroll thumb"},
            {"physicalPointerOrPresentationMeasured",false},{"platform",QGuiApplication::platformName()},
            {"graphicsApi",int(window->rendererInterface()->graphicsApi())},{"fixturePages",reader->pageCount()},
            {"fixtureSha256",fixtureHash},
            {"windowWidth",window->width()},{"windowHeight",window->height()},
            {"viewportWidth",viewport->width()},{"viewportHeight",viewport->height()},{"devicePixelRatio",window->effectiveDevicePixelRatio()},
            {"qt",qVersion()},{"architecture",QSysInfo::currentCpuArchitecture()},{"percentileMethod","lower order statistic"},
            {"pageIndicesStartAt",0},{"trialsRequested",trialCount},{"movesPerDrag",12},{"requestedMoveIntervalMs",16},{"actualMoveIntervalsMs",Performance::distribution(actualMoveIntervals)},
            {"sceneSyncAfterReadinessRequired",true},{"processCountersEnabled",Performance::sampleProcessCounters()},
            {"qtActiveThroughout",qtActiveThroughout},{"exposedAtAllMoveSamples",exposedThroughout},
            {"inputFrameQueueIntervalsMs",Performance::distribution(inputIntervals)},
            {"releaseDispatchMs",Performance::distribution(releaseDispatch)},
            {"releaseToReadyObservedMs",Performance::distribution(readyDelays)},
            {"readyObservedToQueueMs",Performance::distribution(queueDelays)},
            {"firstVisitReleaseToQueueMs",Performance::distribution(initialVisits)},
            {"revisitReleaseToQueueMs",Performance::distribution(repeatVisits)},
            {"settlementDispatch","qt-event-loop"},{"readyPollIntervalMs",readyPollIntervalMs},
            {"trials",samples},{"pendingRasterPeakSampled",maximumPending},
            {"releaseToRefinedFrameQueueMs",Performance::distribution(settleTimes)},
            {"releaseToDrainObservedMs",Performance::distribution(drainTimes)},{"elapsedMs",(Performance::now()-begin)/1000.0},
            {"rssPeakSampledDuringInputBytes",sampledRss},{"rssAtEndBytes",Performance::memory("VmRSS")},
            {"rasterJobs",RasterJobs::statistics()},{"renderResourcePayloads",RenderBudget::statistics()},
            {"measurementNotes","Time starts before dispatching the injected release. A Qt event loop dispatches completions while a 5 ms timer observes texture readiness and the next frame synchronized and queued after it. First visit means a new landing page in this run. Process counters require LYRA_READER_PERF_SAMPLE_RSS=1 and are -1 when unavailable. The first and last target raster results are GUI signal times during this trial, may precede release, and are null when no result arrived. Drain is the first observed empty Reader queue with the target textures ready. Frame callbacks are not physical presentation timestamps. A backdrop reported here is an observation at release, not a cache miss/hit count."}};
        const auto output=qEnvironmentVariable("LYRA_READER_SCROLL_DRAG_OUTPUT");
        const auto body=QJsonDocument::fromVariant(result).toJson(QJsonDocument::Indented);
        if(!output.isEmpty()){
            QSaveFile file(output);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write(body),body.size());
            QVERIFY(file.commit());
        }
        qInfo().noquote()<<"lyra-reader-scrollbar-drag:"<<QJsonDocument::fromVariant(result).toJson(QJsonDocument::Compact);
    }
