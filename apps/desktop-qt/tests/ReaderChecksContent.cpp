#include "ReaderChecks.h"
#include "ReaderChecksSupport.h"
#include "BudgetedTexture.h"

static QByteArray contentFixture(const QList<QByteArray> &objects) {
    QByteArray pdf="%PDF-1.7\n", xref="xref\n0 "+QByteArray::number(objects.size()+1)+"\n0000000000 65535 f \n";
    int number=0;
    for(const auto &object:objects) {
        xref+=QByteArray::number(pdf.size()).rightJustified(10,'0')+" 00000 n \n";
        pdf+=QByteArray::number(++number)+" 0 obj\n"+object+"\nendobj\n";
    }
    pdf+=xref+"trailer\n<< /Size "+QByteArray::number(objects.size()+1)+" /Root 1 0 R >>\nstartxref\n"+QByteArray::number(pdf.size())+"\n%%EOF\n";
    return pdf;
}

void ReaderChecks::revisionThumbnailsReuseOnlyMappedPages() {
    QTemporaryDir scratch;
    QVERIFY(scratch.isValid());
    const auto path=scratch.filePath("revision-thumbnails.pdf");
    QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",path));
    ReaderController reader;
    reader.openFile(QUrl::fromLocalFile(path));
    QTRY_VERIFY(reader.pageCount()==3 && !reader.loading() && !reader.pendingCommands());
    auto thumb=[&](int page,double scale=.25){return reader.cachedPage(page,scale,true);};
    auto change=[&](const QString &op,const QVariantMap &args=QVariantMap{}) {
        const auto generation=reader.documentGeneration();
        reader.submit(op,args);
        QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);
        QVERIFY2(reader.error().isEmpty(),qPrintable(reader.error()));
        QVERIFY(reader.documentGeneration()!=generation);
    };
    auto stage=[&](const QString &kind,const QVariantMap &argument) {
        change("page_stage",{{"operation",QVariantMap{{kind,argument}}}});
    };
    const QVariantMap rotate{{"pages",QVariantList{0}},{"quarter_turns",1}};
    for(int page=0;page<3;++page)reader.requestPage(page,.25,true);
    reader.requestPage(0,.375,true);
    reader.requestPage(0,.25,false);
    QTRY_COMPARE_WITH_TIMEOUT(reader.pendingRasters(),0,10000);
    const auto first=thumb(0),second=thumb(1),last=thumb(2),large=thumb(0,.375);
    QVERIFY(!first.isNull() && !second.isNull() && !last.isNull() && !large.isNull());
    QVERIFY(!reader.cachedPage(0,.25).isNull());
    const auto count=reader.completedRasters();

    stage("Move",{{"pages",QVariantList{2}},{"destination",0}});
    QCOMPARE(thumb(0).cacheKey(),last.cacheKey());
    QCOMPARE(thumb(1).cacheKey(),first.cacheKey());
    QCOMPARE(thumb(1,.375).cacheKey(),large.cacheKey());
    QCOMPARE(thumb(2).cacheKey(),second.cacheKey());
    QVERIFY(reader.cachedPage(0,.25).isNull() && reader.cachedPage(1,.25).isNull());
    QVERIFY(reader.cachedBackdrop(1).isNull());
    change("page_undo");
    QCOMPARE(thumb(0).cacheKey(),first.cacheKey());
    change("page_redo");
    for(int page=0;page<3;++page)reader.requestPage(page,.25,true);
    QTRY_COMPARE(reader.pendingRasters(),0);
    QCOMPARE(reader.completedRasters(),count);
    stage("Rotate",rotate);
    QVERIFY(thumb(0).isNull());
    QCOMPARE(reader.cachedBackdrop(0,true).cacheKey(),last.cacheKey());
    QVERIFY(reader.cachedBackdrop(0).isNull());
    QCOMPARE(thumb(1).cacheKey(),first.cacheKey());
    // Another edit can arrive before a replacement thumbnail finishes.
    stage("InsertBlank",{{"index",0}});
    QVERIFY(thumb(0).isNull() && reader.cachedBackdrop(0,true).isNull());
    QVERIFY(thumb(1).isNull());
    QCOMPARE(reader.cachedBackdrop(1,true).cacheKey(),last.cacheKey());
    QCOMPARE(thumb(2).cacheKey(),first.cacheKey());
    change("page_undo");
    QCOMPARE(reader.cachedBackdrop(0,true).cacheKey(),last.cacheKey());
    for(int page=0;page<3;++page)reader.requestPage(page,.25,true);
    QTRY_COMPARE_WITH_TIMEOUT(reader.pendingRasters(),0,10000);
    QCOMPARE(reader.completedRasters(),count+1);
    QVERIFY(reader.cachedBackdrop(0,true).isNull());
    QCOMPARE(thumb(0).size(),last.size().transposed());
    stage("Delete",{{"pages",QVariantList{1}}});
    QCOMPARE(thumb(1).cacheKey(),second.cacheKey());
    QVERIFY(thumb(1,.375).isNull());
    change("page_discard");
    for(int page=0;page<3;++page) {
        QVERIFY(thumb(page).isNull());
        QVERIFY(reader.cachedBackdrop(page,true).isNull());
    }
}

void ReaderChecks::redactionNeverReusesAnEditedThumbnailOrItsPreview() {
    QTemporaryDir scratch;
    QVERIFY(scratch.isValid());
    const auto path=scratch.filePath("thumbnail-redaction.pdf");
    QVERIFY(QFile::copy(root+"/tests/fixtures/form-text-pages.pdf",path));
    ReaderController reader;
    reader.openFile(QUrl::fromLocalFile(path));
    QTRY_VERIFY(reader.pageCount()>=2 && !reader.loading() && !reader.pendingCommands());
    for(int page=0;page<2;++page)reader.requestPage(page,.25,true);
    QTRY_COMPARE_WITH_TIMEOUT(reader.pendingRasters(),0,10000);
    auto thumb=[&](int page){return reader.cachedPage(page,.25,true);};
    const auto sensitive=thumb(0),other=thumb(1);
    QVERIFY(!sensitive.isNull() && !other.isNull());
    reader.submit("content_objects",{{"page",0}});
    QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);
    const auto model=reader.data().value("content_objects").toMap();
    QVariantMap bounds;
    for(const auto &v:model.value("items").toList()) {
        const auto item=v.toMap();
        if(item.value("text").toString().contains("In shared form")) {
            bounds=item.value("bounds").toMap();
            break;
        }
    }
    QVERIFY(!bounds.isEmpty());
    const QVariantMap command{{"Redact",QVariantMap{{"revision",model.value("revision")},{"bounds",bounds},{"blackout",true}}}};
    const auto count=reader.completedRasters();
    for(const auto &op:QStringList{"content_stage","page_undo","page_redo"}) {
        const auto generation=reader.documentGeneration();
        if(op=="content_stage")reader.submit(op,{{"page",0},{"command",command},{"allow_raster",true}});
        else reader.submit(op);
        QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,15000);
        QVERIFY2(reader.error().isEmpty(),qPrintable(reader.error()));
        QVERIFY(reader.documentGeneration()!=generation);
        QVERIFY(thumb(0).isNull() && reader.cachedBackdrop(0,true).isNull());
        QCOMPARE(thumb(1).cacheKey(),other.cacheKey());
        for(int page=0;page<2;++page)reader.requestPage(page,.25,true);
        QTRY_COMPARE_WITH_TIMEOUT(reader.pendingRasters(),0,10000);
        QVERIFY(!thumb(0).isNull());
        QCOMPARE(thumb(0)==sensitive,op=="page_undo");
    }
    QCOMPARE(reader.completedRasters(),count+3);
    reader.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/multipage.pdf"));
    QTRY_VERIFY(reader.pageCount()==3 && !reader.loading());
    QVERIFY(thumb(1).isNull() && reader.cachedBackdrop(1,true).isNull());
}

void ReaderChecks::revisitBackdropCacheIsBoundedAndKeepsItsResidentLease() {
        QTRY_COMPARE_WITH_TIMEOUT(RenderBudget::statistics().value("residentBytes").toLongLong(),0,10000);
        const auto prefix=QUuid::createUuid().toString()+"/backdrop-test/";
        const auto cleanup=qScopeGuard([&]{RasterCache::clearPrefix(prefix);});
        QImage small(512,512,QImage::Format_ARGB32);small.fill(Qt::white);auto image=ResidentImage::retain(small);QVERIFY(!image.isNull());
        for(int i=0;i<8;++i)RasterCache::putBackdrop(prefix+QString::number(i),image);
        QCOMPARE(RasterCache::backdropCostKiB(),RasterCache::maximumBackdropKiB);QVERIFY(!RasterCache::backdrop(prefix+"0").isNull());
        RasterCache::putBackdrop(prefix+"8",image);QVERIFY(RasterCache::hasBackdrop(prefix+"0"));QVERIFY(!RasterCache::hasBackdrop(prefix+"1"));
        QImage large(2048,1152,QImage::Format_ARGB32);large.fill(Qt::white);auto oversized=ResidentImage::retain(large);QVERIFY(!oversized.isNull());RasterCache::putBackdrop(prefix+"oversized",oversized);QVERIFY(!RasterCache::hasBackdrop(prefix+"oversized"));QCOMPARE(RasterCache::backdropCostKiB(),RasterCache::maximumBackdropKiB);
        oversized={};large={};image={};small={};QCOMPARE(RenderBudget::statistics().value("residentBytes").toLongLong(),1024*1024);RasterCache::clearPrefix(prefix);QCOMPARE(RasterCache::backdropCostKiB(),0);QCOMPARE(RenderBudget::statistics().value("residentBytes").toLongLong(),0);
    }

void ReaderChecks::distantRevisitsUseCachedContentAndUnloadedPaperFollowsAppearance() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/distant-pages.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/index-past-120.pdf",path));QFile input(path);QVERIFY(input.open(QIODevice::ReadOnly));const auto original=input.readAll();input.close();
        ReaderController reader;QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("reader",&reader);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);reader.openFile(QUrl::fromLocalFile(path));QTRY_VERIFY_WITH_TIMEOUT(reader.pageCount()>100,10000);QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);QTRY_VERIFY(!readerSurfaceForTest(window)->property("positionRestoring").toBool());readerSurfaceForTest(window)->setProperty("fitting",false);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"changeZoom",Q_ARG(QVariant,1.0),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));
        auto page=[&](int index){return qobject_cast<PageItem *>(visualItem(window->contentItem(),"pdfPage"+QString::number(index)));};
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,50),Q_ARG(QVariant,0)));QTRY_VERIFY_WITH_TIMEOUT(page(50) && page(50)->refined(),10000);QTRY_VERIFY(!reader.cachedBackdrop(50).isNull());QVERIFY(reader.cachedBackdrop(50,true).isNull());QVERIFY(reader.cachedBackdrop(50).width()<=512 && reader.cachedBackdrop(50).height()<=1024);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,100),Q_ARG(QVariant,0)));QTRY_VERIFY_WITH_TIMEOUT(page(100) && page(100)->refined(),10000);QTRY_COMPARE_WITH_TIMEOUT(reader.pendingRasters(),0,10000);QVERIFY(!reader.cachedBackdrop(50).isNull());
        // Shared synthetic buffers evict CPU-LRU costs without allocating 100 MiB of pixels.
        const auto filler=QUuid::createUuid().toString()+"/working-set-test/";const auto cleanup=qScopeGuard([&]{RasterCache::clearPrefix(filler);});QImage pixels(1024,512,QImage::Format_ARGB32);pixels.fill(Qt::white);for(int i=0;i<50;++i)RasterCache::put(filler+QString::number(i),pixels);QCOMPARE(RasterCache::costKiB(),RasterCache::maximumKiB);QVERIFY(!RasterCache::contains(filler+"0"));
        QSemaphore release;std::atomic_int started{0};QList<QFuture<void>> blockers;
        auto unblock=qScopeGuard([&]{release.release(RasterJobs::maximumRunning);for(auto &future:blockers)future.waitForFinished();});
        for(int i=0;i<RasterJobs::maximumRunning;++i)blockers.append(QtConcurrent::run(RasterJobs::pool(),[&]{++started;release.acquire();}));QTRY_COMPARE(started.load(),RasterJobs::maximumRunning);
        const auto completed=reader.completedRasters();QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,50),Q_ARG(QVariant,0)));QTRY_VERIFY_WITH_TIMEOUT(page(50) && page(50)->loaded() && page(50)->backdropVisible(),10000);QVERIFY(!page(50)->refined());QCOMPARE(reader.completedRasters(),completed);
        const auto evidence=qEnvironmentVariable("LYRA_READER_BACKDROP_SNAPSHOT");if(!evidence.isEmpty())QVERIFY(window->grabWindow().save(evidence));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,75),Q_ARG(QVariant,0)));QTRY_VERIFY(page(75));QVERIFY(!page(75)->loaded());
        for(const auto &appearance:{"original","warm","night"}) {
            readerSurfaceForTest(window)->setProperty("paperAppearance",appearance);const auto expected=reader.paperBackground(appearance);
            auto correctPaper=[&]{const auto frame=window->grabWindow();if(frame.isNull() || !page(75))return false;const auto p=page(75)->mapToScene(QPointF(10,10));const int x=qRound(p.x()*frame.width()/window->width()),y=qRound(p.y()*frame.height()/window->height());if(x<0 || y<0 || x>=frame.width() || y>=frame.height())return false;const auto c=frame.pixelColor(x,y);return qAbs(c.red()-expected.red())<=2 && qAbs(c.green()-expected.green())<=2 && qAbs(c.blue()-expected.blue())<=2;};
            QTRY_VERIFY_WITH_TIMEOUT(correctPaper(),10000);QVERIFY(!page(75)->loaded());QCOMPARE(reader.completedRasters(),completed);
        }
        if(!evidence.isEmpty())QVERIFY(window->grabWindow().save(evidence+".night.png"));
        release.release(RasterJobs::maximumRunning);for(auto &future:blockers)future.waitForFinished();unblock.dismiss();QTRY_VERIFY_WITH_TIMEOUT(page(75) && page(75)->refined() && page(75)->texturesReady(),15000);QVERIFY(!page(75)->backdropVisible());QVERIFY(RasterCache::backdropCostKiB()<=RasterCache::maximumBackdropKiB);QVERIFY(input.open(QIODevice::ReadOnly));QCOMPARE(input.readAll(),original);input.close();
        reader.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/multipage.pdf"));QTRY_COMPARE_WITH_TIMEOUT(reader.pageCount(),3,10000);QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);QVERIFY(reader.cachedBackdrop(50).isNull());
    }

void ReaderChecks::completedBackgroundPixelsStayChargedWhileTheGuiIsBusy() {
        QTRY_COMPARE_WITH_TIMEOUT(RenderBudget::statistics().value("residentBytes").toLongLong(),0,10000);
        const auto denied=RenderBudget::statistics().value("residentDenied").toLongLong();
        std::vector<std::unique_ptr<ReaderController>> readers;
        for(int i=0;i<16;++i){readers.push_back(std::make_unique<ReaderController>());readers.back()->openFile(QUrl::fromLocalFile(QCoreApplication::applicationDirPath()+"/fixtures/qt-nine-pages.pdf"));}
        for(const auto &reader:readers){QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),9,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);}
        for(const auto &reader:readers)reader->requestPage(0,4);
        // Finished futures must retain their lease before the GUI caches/paints them.
        QThread::msleep(900);
        const auto queued=RenderBudget::statistics();QVERIFY(queued.value("residentBytes").toLongLong()>0);QVERIFY(queued.value("residentBytes").toLongLong()<=RenderBudget::residentLimit);
        QVERIFY(queued.value("residentDenied").toLongLong()>denied);
        for(const auto &reader:readers){QTRY_VERIFY_WITH_TIMEOUT(reader->completedRasters()>0,15000);QVERIFY(reader->error().isEmpty());}
        readers.clear();QTRY_COMPARE_WITH_TIMEOUT(RenderBudget::statistics().value("residentBytes").toLongLong(),0,10000);
    }

void ReaderChecks::liveRenderBudgetsResistContentionAndReleaseHiddenWindows() {
        QTRY_COMPARE_WITH_TIMEOUT(RenderBudget::statistics().value("residentBytes").toLongLong(),0,10000);
        for(const auto kind:{RenderBudget::Kind::Resident,RenderBudget::Kind::Texture}) {
            std::atomic_int ready{0},admitted{0};std::atomic_bool release{false};std::vector<std::thread> workers;
            for(int i=0;i<16;++i)workers.emplace_back([&]{auto lease=RenderBudget::reserve(kind,32LL*1024*1024);if(lease)++admitted;++ready;while(!release.load())std::this_thread::yield();});
            while(ready.load()!=16)QTest::qWait(1);
            const auto snapshot=RenderBudget::statistics();release=true;for(auto &worker:workers)worker.join();
            QCOMPARE(admitted.load(),6);
            const auto key=kind==RenderBudget::Kind::Resident ? "residentBytes" : "textureBytes";
            QCOMPARE(snapshot.value(key).toLongLong(),192LL*1024*1024);QCOMPARE(RenderBudget::statistics().value(key).toLongLong(),0);
        }
        WorkspaceController first,second;QQmlApplicationEngine a,b;
        const auto load=[&](QQmlApplicationEngine &engine,WorkspaceController &workspace) {
            engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());engine.load(QUrl("qrc:/qml/Main.qml"));
            auto *window=engine.rootObjects().isEmpty()?nullptr:qobject_cast<QQuickWindow *>(engine.rootObjects().first());
            if(window){window->setPersistentSceneGraph(false);if(QGuiApplication::platformName()!="offscreen")window->setMaximumSize(QSize(960,640));window->resize(960,640);}
            workspace.openFile(QUrl::fromLocalFile(QCoreApplication::applicationDirPath()+"/fixtures/qt-nine-pages.pdf"));return window;
        };
        auto *one=load(a,first);auto *two=load(b,second);QVERIFY(one && two);
        QTRY_COMPARE_WITH_TIMEOUT(first.activeReader()->pageCount(),9,10000);QTRY_COMPARE_WITH_TIMEOUT(second.activeReader()->pageCount(),9,10000);
        QTRY_COMPARE_WITH_TIMEOUT(first.activeReader()->pendingCommands(),0,10000);QTRY_COMPARE_WITH_TIMEOUT(second.activeReader()->pendingCommands(),0,10000);QTest::qWait(150);
        readerSurfaceForTest(one)->setProperty("fitting",false);readerSurfaceForTest(two)->setProperty("fitting",false);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(one),"changeZoom",Q_ARG(QVariant,4.0),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(two),"changeZoom",Q_ARG(QVariant,3.8),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));
        const auto ready=[&](QQuickWindow *window){auto *page=visualItem(window->contentItem(),"pdfPage0");return page && page->property("refined").toBool();};
        QTRY_VERIFY_WITH_TIMEOUT(ready(one) && ready(two),15000);
        auto *view=one->findChild<QQuickItem *>("pageList");QVERIFY(view);
        for(int i=0;i<12;++i){view->setProperty("contentX",i*45.0);view->setProperty("contentY",300+i*45.0);QTest::qWait(8);}
        QTRY_VERIFY_WITH_TIMEOUT(ready(one),15000);QTRY_COMPARE_WITH_TIMEOUT(first.activeReader()->pendingRasters(),0,15000);
        QVERIFY(!one->grabWindow().isNull());QVERIFY(!two->grabWindow().isNull());
        const auto stats=RenderBudget::statistics();QVERIFY(stats.value("residentBytes").toLongLong()>0);QVERIFY(stats.value("textureBytes").toLongLong()>0);
        QVERIFY(stats.value("residentPeakBytes").toLongLong()<=RenderBudget::residentLimit);QVERIFY(stats.value("texturePeakBytes").toLongLong()<=RenderBudget::textureLimit);
        QVERIFY(RasterJobs::statistics().value("peakRunning").toInt()<=RasterJobs::maximumRunning);
        QVERIFY(RasterJobs::statistics().value("peakQueued").toInt()<=RasterJobs::maximumQueued);
        one->hide();one->releaseResources();
        auto *page=visualItem(one->contentItem(),"pdfPage0");QVERIFY(page);QTRY_VERIFY(!page->property("loaded").toBool());
        two->hide();two->releaseResources();
        // Hidden canvases release their working sets; the new byte-bounded revisit history
        // intentionally survives while its reader is open, and stays charged to the ledger.
        QTRY_VERIFY_WITH_TIMEOUT(RenderBudget::statistics().value("residentBytes").toLongLong()<=qint64(RasterCache::maximumBackdropKiB)*1024,10000);
        QTRY_COMPARE_WITH_TIMEOUT(RenderBudget::statistics().value("textureBytes").toLongLong(),0,10000);
        one->show();QTRY_VERIFY_WITH_TIMEOUT(ready(one),15000);QVERIFY(!one->grabWindow().isNull());
        one->hide();one->releaseResources();first.closeTab(0);second.closeTab(0);QTRY_COMPARE_WITH_TIMEOUT(RenderBudget::statistics().value("residentBytes").toLongLong(),0,10000);
    }

void ReaderChecks::nativeTilePlanArrayLayoutSupportsMultiplePagesAndOwnsItsBuffer() {
        LyraReaderTilePlanRequest requests[2]{};for(auto &r:requests){r.width=595;r.height=842;r.visible={0,0,256,256};}requests[0].tier=4;requests[1].tier=-3;requests[1].page=7;
        {
            LyraReaderTilePlanBatch batch{};LyraReaderBuffer error{};const auto retire=qScopeGuard([&]{lyra_reader_desktop_tile_plan_free(batch);lyra_reader_desktop_buffer_free(error);});
            QVERIFY(lyra_reader_desktop_plan_tiles(requests,2,&batch,&error));QVERIFY(error.data==nullptr);QCOMPARE(batch.len,std::size_t(2));QVERIFY(batch.plans);QCOMPARE(reinterpret_cast<std::uintptr_t>(batch.plans)%alignof(LyraReaderPagePlan),std::uintptr_t(0));
            QCOMPARE(batch.plans[0].page,std::uint32_t(0));QCOMPARE(batch.plans[0].tile_count,std::size_t(1));QCOMPARE(batch.plans[0].tiles[0].target.width,256.0);
            QCOMPARE(batch.plans[1].page,std::uint32_t(7));QCOMPARE(batch.plans[1].tier,-3);QCOMPARE(batch.plans[1].scale,std::exp2(-.75));QCOMPARE(batch.plans[1].tile_count,std::size_t(1));
        }
        LyraReaderTilePlanBatch empty{};LyraReaderBuffer error{};const auto retire=qScopeGuard([&]{lyra_reader_desktop_tile_plan_free(empty);lyra_reader_desktop_buffer_free(error);});
        QVERIFY(lyra_reader_desktop_plan_tiles(nullptr,0,&empty,&error));QCOMPARE(empty.len,std::size_t(0));QVERIFY(empty.plans==nullptr);QVERIFY(error.data==nullptr);
    }

void ReaderChecks::paperViewportMapsDisplayDemandWithoutDemandingConversationRows() {
        ReaderController reader;reader.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));
        QTRY_COMPARE_WITH_TIMEOUT(reader.pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);
        PageItem page;page.setController(&reader);page.setPageIndex(0);
        const auto height=reader.pages().first().toMap().value("height").toDouble();
        QVERIFY(page.configurePaper(height,200,80));const auto epoch=page.paperGeometryRevision();
        auto mapped=page.paperViewport(QRectF(10,190,120,100),epoch);QVERIFY(mapped.value("hit").toBool());QCOMPARE(mapped.value("rect").toRectF(),QRectF(10,190,120,20));
        mapped=page.paperViewport(QRectF(10,205,120,70),epoch);QVERIFY(!mapped.value("hit").toBool());QVERIFY(!mapped.contains("error"));
        mapped=page.paperViewport(QRectF(10,280,120,20),epoch);QCOMPARE(mapped.value("rect").toRectF(),QRectF(10,200,120,20));
        mapped=page.paperViewport(QRectF(10,-10,120,20),epoch);QCOMPARE(mapped.value("rect").toRectF(),QRectF(10,0,120,10));
        QVERIFY(page.paperViewport(QRectF(0,qQNaN(),1,1),epoch).contains("error"));
        QVERIFY(page.paperViewport(QRectF(0,0,-1,1),epoch).contains("error"));
        QVERIFY(page.configurePaper(height,200,90));QVERIFY(page.paperViewport(QRectF(0,0,100,100),epoch).contains("error"));
        page.clearPaperGeometry();mapped=page.paperViewport(QRectF(10,190,120,100),page.paperGeometryRevision());QCOMPARE(mapped.value("rect").toRectF(),QRectF(10,190,120,100));
        QCOMPARE(reader.completedRasters(),qulonglong(0));QCOMPARE(reader.pendingRasters(),0);
    }

void ReaderChecks::nativePaperBatchPreservesPacketShapesAndRejectsPartialOutput() {
        static_assert(sizeof(LyraReaderPaperAxis)==16);
        static_assert(sizeof(LyraReaderPaperBand)==24 && offsetof(LyraReaderPaperBand,top)==8);
        static_assert(sizeof(LyraReaderPaperRegion)==104);
        static_assert(sizeof(LyraReaderPaperSegments)==72 && sizeof(LyraReaderPaperPoint)==16);
        PageItem unowned;unowned.setSize(QSizeF(160,240));QVERIFY(unowned.paperEraserSegments(QPointF(10,10),QPointF(20,20)).contains("error"));
        static_assert(sizeof(LyraReaderPaperLayout)==32 && sizeof(LyraReaderPaperQuad)==64 && sizeof(LyraReaderPaperQuadPair)==136);
        static_assert(sizeof(LyraReaderTilePlanRequest)==80 && offsetof(LyraReaderPaperQuadPair,pieces)==8);
        QCOMPARE(lyra_reader_desktop_abi_version(),LYRA_READER_DESKTOP_ABI_VERSION);
        LyraReaderPaperLayout layout{12,4,3,1,0};LyraReaderPaperQuad input[2]{{{0,0,8,12},{0,0,1,1}},{{0,2,8,6},{.25,.2,.5,.6}}};
        LyraReaderPaperQuadPair output[2]{};LyraReaderBuffer error{};
        QVERIFY(lyra_reader_desktop_paper_quads(layout,input,2,output,&error));QVERIFY(!error.data);
        QCOMPARE(output[0].count,std::uint32_t(2));QCOMPARE(output[0].pieces[0].target.height,4.0);QCOMPARE(output[0].pieces[1].target.y,7.0);
        QVERIFY(std::abs(output[1].pieces[1].source.y-.4)<1e-12);QVERIFY(std::abs(output[1].pieces[1].source.height-.4)<1e-12);
        output[0].count=99;output[1].count=98;input[1].source.width=qQNaN();
        QVERIFY(!lyra_reader_desktop_paper_quads(layout,input,2,output,&error));QVERIFY(error.data);lyra_reader_desktop_buffer_free(error);error={};
        QCOMPARE(output[0].count,std::uint32_t(99));QCOMPARE(output[1].count,std::uint32_t(98));
        QVERIFY(lyra_reader_desktop_paper_quads(layout,nullptr,0,nullptr,&error));QVERIFY(!error.data);
    }

void ReaderChecks::paperArtworkUsesOneTextureAndOriginalUvs_data() {
        QTest::addColumn<double>("zoom");QTest::addColumn<QString>("appearance");
        QTest::newRow("100-original")<<1.0<<QString("original");QTest::newRow("125-night")<<1.25<<QString("night");
    }

void ReaderChecks::paperArtworkUsesOneTextureAndOriginalUvs() {
        QFETCH(double,zoom);QFETCH(QString,appearance);
        QImage pixels(64,80,QImage::Format_RGBA8888);pixels.fill(Qt::transparent);{QPainter p(&pixels);p.fillRect(QRect(20,0,44,40),QColor(190,35,45));p.fillRect(QRect(20,40,44,40),QColor(35,155,75));}
        QByteArray png;QBuffer buffer(&png);QVERIFY(buffer.open(QIODevice::WriteOnly));QVERIFY(pixels.save(&buffer,"PNG"));
        QQuickWindow window;window.resize(260,340);window.setColor(QColor(11,19,29));window.setPersistentSceneGraph(false);if(QGuiApplication::platformName()!="offscreen")window.setMaximumSize(QSize(260,340));
        PageItem page;CropItem crop;crop.setParentItem(window.contentItem());crop.setPosition(QPointF(40*zoom,40*zoom));crop.setSize(QSizeF(80*zoom,100*zoom));crop.setPaperAppearance(appearance);crop.setOpacity(.7);crop.setSource(QUrl("data:image/png;base64,"+QString::fromLatin1(png.toBase64())));crop.setPaperMap(&page);crop.setPaperRect(QRectF(40,40,80,100));crop.setPaperOrigin(QPointF(40,40));crop.setPaperZoom(zoom);
        window.show();QTRY_COMPARE_WITH_TIMEOUT(crop.status(),1,15000);QTest::qWait(80);const auto before=window.grabWindow();QVERIFY(!before.isNull());QCOMPARE(crop.pixelSize(),pixels.size());
        const auto colour=[&](const QImage &image,double x,double y){return image.pixelColor(int(x*zoom*image.width()/window.width()),int(y*zoom*image.height()/window.height()));};const auto close=[](QColor a,QColor b){return std::abs(a.red()-b.red())<=2 && std::abs(a.green()-b.green())<=2 && std::abs(a.blue()-b.blue())<=2;};QVERIFY(!close(colour(before,100,50),window.color()));QVERIFY(close(colour(before,45,50),window.color()));
        const auto textures=RenderBudget::statistics().value("textureBytes").toLongLong(),resident=RenderBudget::statistics().value("residentBytes").toLongLong(),completed=RasterJobs::statistics().value("completed").toLongLong();QVERIFY(textures>0);QSignalSpy frames(&window,&QQuickWindow::frameSwapped);
        for(double gap:{.00001,20.0,60.0,30.0,0.0}) {
            const int previous=frames.size();QVERIFY(page.configurePaper(240,100,gap));crop.setHeight((100+gap)*zoom);window.update();QTRY_VERIFY_WITH_TIMEOUT(frames.size()>previous,3000);QTest::qWait(40);const auto opened=window.grabWindow();QVERIFY(!opened.isNull());const double shift=gap<.001?0:gap;
            for(double y:{50.0,75.0,95.0,115.0,135.0})QVERIFY2(close(colour(before,100,y),colour(opened,100,y+(y>=100?shift:0))),qPrintable(QString("Source sample %1 gap %2").arg(y).arg(gap)));
            if(gap>=20)QVERIFY(close(colour(opened,100,100+gap/2),window.color()));QVERIFY(close(colour(opened,45,50),window.color()));QVERIFY(crop.paperGeometryError().isEmpty());QCOMPARE(crop.pixelSize(),pixels.size());QCOMPARE(RenderBudget::statistics().value("textureBytes").toLongLong(),textures);QCOMPARE(RenderBudget::statistics().value("residentBytes").toLongLong(),resident);QCOMPARE(RasterJobs::statistics().value("completed").toLongLong(),completed);
            if(qEnvironmentVariableIsSet("LYRA_READER_PAPER_EVIDENCE_DIR") && gap==60){const auto dir=qEnvironmentVariable("LYRA_READER_PAPER_EVIDENCE_DIR");QVERIFY(QDir().mkpath(dir));QVERIFY(opened.save(dir+QString("/artwork-%1-%2.png").arg(zoom).arg(appearance)));}
        }
        crop.setPaperRect(QRectF(0,0,1e300,1e300));window.update();QTRY_VERIFY(!crop.paperGeometryError().isEmpty());QCOMPARE(RasterJobs::statistics().value("completed").toLongLong(),completed);crop.setPaperRect(QRectF(40,40,80,100));QTRY_VERIFY(crop.paperGeometryError().isEmpty());
        page.clearPaperGeometry();crop.setSize(QSizeF(80*zoom,100*zoom));window.update();QTest::qWait(40);QVERIFY(close(colour(window.grabWindow(),100,115),colour(before,100,115)));
        auto *borrowed=new PageItem;QVERIFY(borrowed->configurePaper(240,100,40));crop.setPaperMap(borrowed);QTest::qWait(40);QVERIFY(!window.grabWindow().isNull());delete borrowed;QTRY_VERIFY(!crop.paperMap());QTest::qWait(40);QVERIFY(close(colour(window.grabWindow(),100,115),colour(before,100,115)));
        window.hide();crop.setResourceActive(false);window.releaseResources();QTRY_COMPARE_WITH_TIMEOUT(RenderBudget::statistics().value("textureBytes").toLongLong(),0,10000);
    }

void ReaderChecks::paperArtworkDelegatesKeepDisplayCullingAndSourceRecords() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("paper-artwork.pdf");{QPdfWriter pdf(path);pdf.setResolution(72);pdf.setPageSize(QPageSize(QSizeF(400,500),QPageSize::Point));pdf.setPageMargins(QMarginsF(0,0,0,0));QPainter p(&pdf);QVERIFY(p.isActive());p.fillRect(QRectF(0,0,400,500),Qt::white);}
        QImage picture(8,8,QImage::Format_RGBA8888);picture.fill(QColor(160,65,30));QByteArray png;QBuffer buffer(&png);QVERIFY(buffer.open(QIODevice::WriteOnly));QVERIFY(picture.save(&buffer,"PNG"));
        NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),1,10000);QTRY_COMPARE(reader->pendingCommands(),0);readerSurfaceForTest(view.window)->setProperty("secondaryRow","fill");QVERIFY(settleReaderViewport(view.window));readerSurfaceForTest(view.window)->setProperty("fitting",false);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"changeZoom",Q_ARG(QVariant,1.0),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));
        for(const auto &kind:{QString("stamp"),QString("signature")}){QVariantMap mark{{"kind",kind},{"page",0},{"version",1},{"rect",QVariantMap{{"x",kind=="stamp"?20:220},{"y",200},{"width",160},{"height",100}}},{"color","#88611BFF"},{"note",kind=="stamp"?"APPROVED":""},{"stampStyle",kind=="stamp"?"approved":"image"}};if(kind=="signature")mark.insert("image",QString::fromLatin1(png.toBase64()));reader->submit("mark_create",{{"entry",mark}});QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));}
        const auto entries=reader->data().value("marks").toMap().value("annotations").toList();QCOMPARE(entries.size(),2);QString stampId,imageId;for(const auto &v:entries){const auto m=v.toMap();(m.value("kind")=="stamp"?stampId:imageId)=m.value("id").toString();}auto *page=qobject_cast<PageItem *>(visualItem(view.window->contentItem(),"pdfPage0"));QVERIFY(page);QVERIFY(page->configurePaper(500,240,40));auto *rootItem=page->parentItem();auto *image=qobject_cast<CropItem *>(visualItem(rootItem,"signatureArt"+imageId));auto *stamp=visualItem(rootItem,"staticArtwork"+stampId);QVERIFY(image && stamp);QTRY_COMPARE_WITH_TIMEOUT(image->status(),1,15000);QTRY_VERIFY(stamp->isVisible());auto *lower=visualItem(stamp,"paperFragmentPaint1");QVERIFY(lower);QPointer<QQuickItem> paint;QTRY_VERIFY((paint=lower->property("item").value<QQuickItem *>()));auto *text=visualItem(paint,"staticStampText");QVERIFY(text);QTRY_VERIFY(text->width()>100);const auto font=text->property("font");const auto textWidth=text->width();const auto url=image->source();QTRY_COMPARE(reader->pendingRasters(),0);const auto completed=reader->completedRasters();QTest::qWait(100);const auto jobs=RasterJobs::statistics().value("completed").toLongLong();const QString status="Paper geometry ready";readerSurfaceForTest(view.window)->setProperty("operationStatus",status);
        for(double gap:{40.0,80.0,20.0}){QVERIFY(page->configurePaper(500,240,gap));QTRY_VERIFY(std::abs(image->height()-(100+gap))<.75);QCOMPARE(image->source(),url);QVERIFY(lower->property("item").value<QQuickItem *>()==paint);QTRY_VERIFY(std::abs(lower->y()+40)<.75);QVERIFY(image->isVisible() && image->paperGeometryError().isEmpty());QCOMPARE(text->property("font"),font);QCOMPARE(text->width(),textWidth);QVERIFY(std::abs(paint->width()-160)<.75);QCOMPARE(reader->completedRasters(),completed);QCOMPARE(reader->data().value("marks").toMap().value("annotations").toList(),entries);QTest::qWait(90);QCOMPARE(RasterJobs::statistics().value("completed").toLongLong(),jobs);QCOMPARE(readerSurfaceForTest(view.window)->property("operationStatus").toString(),status);}
        if(qEnvironmentVariableIsSet("LYRA_READER_PAPER_EVIDENCE_DIR")){const auto dir=qEnvironmentVariable("LYRA_READER_PAPER_EVIDENCE_DIR");QVERIFY(QDir().mkpath(dir));QTest::qWait(40);QVERIFY(view.window->grabWindow().save(dir+"/artwork-delegates.png"));}
        auto *art=visualItem(rootItem,"artwork"+imageId);QVERIFY(art);auto *annotationLayer=art->parentItem();QVERIFY(annotationLayer && annotationLayer->property("visibleRegion").isValid());QVERIFY(QQmlProperty(annotationLayer,"visibleRegion").write(QRectF(210,310,180,50)));QVERIFY(page->configurePaper(500,240,80));QTRY_VERIFY(art->isVisible());QVERIFY(QQmlProperty(annotationLayer,"visibleRegion").write(QRectF(210,450,180,20)));QTRY_VERIFY(!art->isVisible());
    }

void ReaderChecks::paperStaticTextPreservesSourceLayoutAndPaintInstances_data() {
        QTest::addColumn<double>("zoom");QTest::newRow("100-percent")<<1.0;QTest::newRow("125-percent")<<1.25;
    }

void ReaderChecks::paperStaticTextPreservesSourceLayoutAndPaintInstances() {
        QFETCH(double,zoom);QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("paper-static.pdf");{QPdfWriter pdf(path);pdf.setResolution(72);pdf.setPageSize(QPageSize(QSizeF(400,500),QPageSize::Point));pdf.setPageMargins(QMarginsF(0,0,0,0));QPainter p(&pdf);QVERIFY(p.isActive());p.fillRect(QRectF(0,0,400,500),Qt::white);}
        NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),1,10000);QTRY_COMPARE(reader->pendingCommands(),0);readerSurfaceForTest(view.window)->setProperty("secondaryRow","fill");QVERIFY(settleReaderViewport(view.window));readerSurfaceForTest(view.window)->setProperty("fitting",false);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"changeZoom",Q_ARG(QVariant,zoom),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));
        const QString note="First line\nSecond line\nThird line";const QVariantMap text{{"kind","textBox"},{"page",0},{"version",1},{"rect",QVariantMap{{"x",150},{"y",200},{"width",210},{"height",100}}},{"fontSize",18},{"color","#302B25FF"},{"note",note}};reader->submit("mark_create",{{"entry",text}});QTRY_COMPARE(reader->pendingCommands(),0);const QVariantMap sticky{{"kind","stickyNote"},{"page",0},{"version",1},{"rect",QVariantMap{{"x",70},{"y",270},{"width",24},{"height",24}}},{"color","#88611BFF"},{"note","A sticky note"}};reader->submit("mark_create",{{"entry",sticky}});QTRY_COMPARE(reader->pendingCommands(),0);readerSurfaceForTest(view.window)->setProperty("selectedAnnotation",QVariant::fromValue(QJSValue(QJSValue::NullValue)));
        const auto entries=reader->data().value("marks").toMap().value("annotations").toList();QCOMPARE(entries.size(),2);QString id,stickyId;for(const auto &v:entries){const auto a=v.toMap();if(a.value("kind")=="textBox")id=a.value("id").toString();if(a.value("kind")=="stickyNote")stickyId=a.value("id").toString();}QVERIFY(!id.isEmpty() && !stickyId.isEmpty());auto *page=qobject_cast<PageItem *>(visualItem(view.window->contentItem(),"pdfPage0"));QVERIFY(page);QVERIFY(page->paperSceneLimit()>1e6 && page->paperSceneLimit()<1e38);QTRY_COMPARE(reader->pendingRasters(),0);const auto completed=reader->completedRasters();QVERIFY(page->configurePaper(500,240,20));
        // The sidebar also paints these marks; scope the lookup to the actual main sheet.
        QQuickItem *region=nullptr,*lower=nullptr;QTRY_VERIFY((region=visualItem(page->parentItem(),"staticAnnotation"+id)) && region->isVisible());QTRY_VERIFY((lower=visualItem(page->parentItem(),"staticAnnotation"+stickyId)) && lower->isVisible());auto *loader0=visualItem(region,"paperFragmentPaint0"),*loader1=visualItem(region,"paperFragmentPaint1");QVERIFY(loader0 && loader1);
        QPointer<QQuickItem> body0,body1;QTRY_VERIFY((body0=loader0->property("item").value<QQuickItem *>()) && (body1=loader1->property("item").value<QQuickItem *>()));auto *text0=visualItem(body0,"staticNoteText"),*text1=visualItem(body1,"staticNoteText");QVERIFY(text0 && text1);const auto font=text0->property("font");
        for(double gap:{20.0,80.0,160.0,40.0}) {QVERIFY(page->configurePaper(500,240,gap));QTRY_VERIFY(std::abs(region->height()-(100+gap)*zoom)<.75);QTRY_VERIFY(std::abs(loader1->y()+40*zoom)<.75);QVERIFY(loader0->property("item").value<QQuickItem *>()==body0 && loader1->property("item").value<QQuickItem *>()==body1);QCOMPARE(text0->property("text").toString(),note);QCOMPARE(text1->property("text").toString(),note);QCOMPARE(text0->property("font"),font);QCOMPARE(text1->property("font"),font);QVERIFY(std::abs(text0->width()-210*zoom)<.75);QVERIFY(std::abs(text1->width()-210*zoom)<.75);QVERIFY(std::abs(lower->y()-(270+gap)*zoom)<.75);QCOMPARE(reader->data().value("marks").toMap().value("annotations").toList(),entries);}
        QCOMPARE(reader->completedRasters(),completed);QCOMPARE(reader->pendingCommands(),0);
        if(qEnvironmentVariableIsSet("LYRA_READER_PAPER_EVIDENCE_DIR")){const auto dir=qEnvironmentVariable("LYRA_READER_PAPER_EVIDENCE_DIR");QVERIFY(QDir().mkpath(dir));QTest::qWait(40);QVERIFY(view.window->grabWindow().save(dir+QString("/static-text-%1.png").arg(zoom)));}
        const QRectF huge(0,0,1e300,1e300);QVERIFY(QQmlProperty(region,"sourceRect").write(huge));QCOMPARE(region->property("sourceRect").toRectF(),huge);QTRY_VERIFY(!region->isVisible());QTRY_VERIFY(!loader0->property("item").value<QQuickItem *>() && !loader1->property("item").value<QQuickItem *>());QCOMPARE(reader->data().value("marks").toMap().value("annotations").toList(),entries);
    }

void ReaderChecks::paperResizeHandlesMapCornersAndIgnoreGapSamples() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("paper-handles.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),1,10000);QTRY_COMPARE(reader->pendingCommands(),0);readerSurfaceForTest(view.window)->setProperty("secondaryRow","annotate");QVERIFY(settleReaderViewport(view.window));readerSurfaceForTest(view.window)->setProperty("fitting",false);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"changeZoom",Q_ARG(QVariant,1.0),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));
        const QVariantMap mark{{"kind","square"},{"page",0},{"version",1},{"rect",QVariantMap{{"x",100},{"y",280},{"width",120},{"height",50}}},{"strokeWidth",2},{"color","#1B7F3BFF"},{"note","paper handle fixture"}};reader->submit("mark_create",{{"entry",mark}});QTRY_COMPARE(reader->pendingCommands(),0);
        const auto value=[](const QVariant &v){return v.metaType()==QMetaType::fromType<QJSValue>()?v.value<QJSValue>().toVariant():v;};const auto entries=[&]{return reader->data().value("marks").toMap().value("annotations").toList();};QCOMPARE(entries().size(),1);const auto original=entries();const auto normalized=value(readerSurfaceForTest(view.window)->property("annotations")).toList().first();QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"selectAnnotation",Q_ARG(QVariant,normalized),Q_ARG(QVariant,false)));QVERIFY(settleReaderViewport(view.window));
        auto *page=qobject_cast<PageItem *>(visualItem(view.window->contentItem(),"pdfPage0"));QVERIFY(page);const double height=reader->pages().first().toMap().value("height").toDouble();QVERIFY(page->configurePaper(height,150,80));QVERIFY(page->paperAxisY(1e300,true,page->paperGeometryRevision()).contains("error"));QCOMPARE(page->paperAxisY(height+20,true,page->paperGeometryRevision()).value("y").toDouble(),height+100);auto *grip=visualItem(view.window->contentItem(),"annotationHandle3");QVERIFY(grip && grip->isVisible());
        QTRY_VERIFY(std::abs(grip->mapToItem(page,QPointF(grip->width()/2,grip->height()/2)).y()-410*readerSurfaceForTest(view.window)->property("zoom").toDouble())<.75);
        const auto point=[&](double x,double y){const double zoom=readerSurfaceForTest(view.window)->property("zoom").toDouble();return page->mapToScene(QPointF(x*zoom,y*zoom)).toPoint();};
        QTest::mousePress(view.window,Qt::LeftButton,Qt::NoModifier,grip->mapToScene(QPointF(grip->width()/2,grip->height()/2)).toPoint());QTest::mouseMove(view.window,point(250,190),20);QVERIFY(value(readerSurfaceForTest(view.window)->property("annotationDraft")).isNull() || !value(readerSurfaceForTest(view.window)->property("annotationDraft")).isValid());QTest::mouseMove(view.window,point(250,450),20);QTest::mouseRelease(view.window,Qt::LeftButton,Qt::NoModifier,point(250,450),20);QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(entries().size(),1);const auto rect=entries().first().toMap().value("rect").toMap();QVERIFY(std::abs(rect.value("height").toDouble()-90)<1);QVERIFY(std::abs(rect.value("width").toDouble()-150)<1);QCOMPARE(rect.value("y").toDouble(),280.0);
        reader->submit("marks_undo");QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(entries(),original);
        if(qEnvironmentVariableIsSet("LYRA_READER_PAPER_EVIDENCE_DIR")){const auto dir=qEnvironmentVariable("LYRA_READER_PAPER_EVIDENCE_DIR");QVERIFY(QDir().mkpath(dir));QTest::qWait(40);QVERIFY(view.window->grabWindow().save(dir+"/resize-handles.png"));}
    }

void ReaderChecks::paperContentPointerSkipsGapHitsAndKeepsRedactionInSourceSpace() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("paper-content-pointer.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),1,10000);QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"setSecondaryRow",Q_ARG(QVariant,"edit"),Q_ARG(QVariant,false)));QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(settleReaderViewport(view.window));
        QVariantMap item;for(const auto &v:reader->data().value("content_objects").toMap().value("items").toList())if(v.toMap().value("can_edit_text").toBool()){item=v.toMap();break;}QVERIFY(!item.isEmpty());auto *editor=view.window->findChild<QObject *>("contentEditing");QVERIFY(editor);auto *page=qobject_cast<PageItem *>(visualItem(view.window->contentItem(),"pdfPage0"));QVERIFY(page);const auto bounds=item.value("bounds").toMap();const double x=bounds.value("x").toDouble(),y=bounds.value("y").toDouble(),width=bounds.value("width").toDouble(),h=bounds.value("height").toDouble(),cut=y-10,gap=100;QVERIFY(cut>20);QVERIFY(page->configurePaper(reader->pages().first().toMap().value("height").toDouble(),cut,gap));
        const auto value=[](const QVariant &v){return v.metaType()==QMetaType::fromType<QJSValue>()?v.value<QJSValue>().toVariant():v;};const auto point=[&](double px,double py){const double zoom=readerSurfaceForTest(view.window)->property("zoom").toDouble();return page->mapToScene(QPointF(px*zoom,py*zoom)).toPoint();};
        QTest::mouseClick(view.window,Qt::LeftButton,Qt::NoModifier,point(x+width/2,y+h/2));QVERIFY(!value(editor->property("selected")).isValid() || value(editor->property("selected")).isNull());QTest::mouseClick(view.window,Qt::LeftButton,Qt::NoModifier,point(x+width/2,y+h/2+gap));QCOMPARE(value(editor->property("selected")).toMap().value("id"),item.value("id"));auto *frame=visualItem(view.window->contentItem(),"paperContentFrame0");QVERIFY(frame && frame->isVisible());QVERIFY(frame->property("paperMap").value<PageItem *>()==page);
        auto *drag=view.window->findChild<ContentDragItem *>("contentDragPreview");QVERIFY(drag);const auto selectedPoint=point(x+width/2,y+h/2+gap);QTest::mousePress(view.window,Qt::LeftButton,Qt::NoModifier,selectedPoint);QTest::mouseMove(view.window,selectedPoint+QPoint(10,15),20);QTRY_COMPARE_WITH_TIMEOUT(drag->status(),1,15000);QVERIFY(drag->active());QTest::mouseRelease(view.window,Qt::LeftButton,Qt::NoModifier,point(x+width/2,cut+gap/2),20);QTRY_VERIFY_WITH_TIMEOUT(!drag->active() && drag->residentBytes()==0,10000);QVERIFY(!reader->hasUnsavedChanges());
        QVERIFY(QMetaObject::invokeMethod(editor,"arm",Q_ARG(QVariant,"blackout")));QVERIFY(settleReaderViewport(view.window));QVERIFY(page->configurePaper(reader->pages().first().toMap().value("height").toDouble(),cut,gap));const double startY=cut-20,endY=y+h+20;QTest::mousePress(view.window,Qt::LeftButton,Qt::NoModifier,point(x,startY));QTest::mouseMove(view.window,point(x+80,endY+gap),20);auto gesture=value(editor->property("gesture")).toMap();QVERIFY(!gesture.isEmpty());QVERIFY(std::abs(gesture.value("height").toDouble()-(endY-startY))<1);QVERIFY(std::abs(gesture.value("y").toDouble()-startY)<1);
        if(qEnvironmentVariableIsSet("LYRA_READER_PAPER_EVIDENCE_DIR")){const auto dir=qEnvironmentVariable("LYRA_READER_PAPER_EVIDENCE_DIR");QVERIFY(QDir().mkpath(dir));QTest::qWait(40);QVERIFY(view.window->grabWindow().save(dir+"/content-preview.png"));}
        QTest::mouseRelease(view.window,Qt::LeftButton,Qt::NoModifier,point(x+80,cut+gap/2),20);QVERIFY(!value(editor->property("gesture")).isValid() || value(editor->property("gesture")).isNull());QCOMPARE(reader->pendingCommands(),0);QVERIFY(!reader->hasUnsavedChanges());QVERIFY(!reader->hasEditDrafts());
    }

void ReaderChecks::paperPlacedEditorKeepsNativeFocusAndNeverAuthorsTheGap() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("paper-editor.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),1,10000);QTRY_COMPARE(reader->pendingCommands(),0);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"setFillTool",Q_ARG(QVariant,"date")));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"pageClicked",Q_ARG(QVariant,0),Q_ARG(QVariant,150.0),Q_ARG(QVariant,300.0),Q_ARG(QVariant,400.0),Q_ARG(QVariant,400.0)));
        auto *editing=view.window->findChild<QObject *>("placedTextEditing");QVERIFY(editing);QPointer<QQuickItem> input;QTRY_VERIFY((input=visualItem(view.window->contentItem(),"placedTextInput0")) && input->isVisible() && input->hasActiveFocus());QVERIFY(settleReaderViewport(view.window));QTRY_COMPARE(reader->pendingCommands(),0);QTRY_COMPARE(reader->pendingRasters(),0);
        auto *page=qobject_cast<PageItem *>(visualItem(view.window->contentItem(),"pdfPage0"));QVERIFY(page);const double height=reader->pages().first().toMap().value("height").toDouble();
        const auto value=[](const QVariant &v){return v.metaType()==QMetaType::fromType<QJSValue>()?v.value<QJSValue>().toVariant():v;};
        const auto source=value(editing->property("rect")).toMap();const auto text=input->property("text").toString(),selected=input->property("selectedText").toString();const int cursor=input->property("cursorPosition").toInt();const auto completed=reader->completedRasters();auto *identity=input.data();
        for(double gap:{20.0,80.0,160.0,40.0}) {
            const auto previous=page->paperGeometryRevision();QVERIFY(page->configurePaper(height,150,gap));
            QTRY_VERIFY(std::abs(input->y()-(source.value("y").toDouble()+gap)*readerSurfaceForTest(view.window)->property("zoom").toDouble())<.75);
            QVERIFY(input.data()==identity && input->hasActiveFocus());QCOMPARE(input->property("text").toString(),text);QCOMPARE(input->property("selectedText").toString(),selected);QCOMPARE(input->property("cursorPosition").toInt(),cursor);QCOMPARE(value(editing->property("rect")).toMap(),source);QVERIFY(page->paperRegion(QRectF(0,0,10,10),previous).contains("error"));
        }
        const double cut=source.value("y").toDouble()+source.value("height").toDouble()/2;QVERIFY(page->configurePaper(height,cut,80));QTRY_VERIFY(std::abs(input->height()-(source.value("height").toDouble()+80)*readerSurfaceForTest(view.window)->property("zoom").toDouble())<.75);QVERIFY(input->hasActiveFocus());QCOMPARE(value(editing->property("rect")).toMap(),source);
        QVERIFY(page->configurePaper(height,150,80));QCOMPARE(reader->completedRasters(),completed);QCOMPARE(reader->pendingCommands(),0);
        if(qEnvironmentVariableIsSet("LYRA_READER_PAPER_EVIDENCE_DIR")){const auto dir=qEnvironmentVariable("LYRA_READER_PAPER_EVIDENCE_DIR");QVERIFY(QDir().mkpath(dir));QTest::qWait(40);QVERIFY(view.window->grabWindow().save(dir+"/placed-editor.png"));}
        QVERIFY(QMetaObject::invokeMethod(input,"selectAll"));for(char key:QByteArray("Kept native editor"))QTest::keyClick(view.window,key);QTest::keyClick(view.window,Qt::Key_Return,Qt::ControlModifier);QTRY_VERIFY(!editing->property("active").toBool());QTRY_COMPARE(reader->pendingCommands(),0);
        const auto entries=[&]{return reader->data().value("marks").toMap().value("annotations").toList();};QCOMPARE(entries().size(),1);QCOMPARE(entries().first().toMap().value("note").toString(),QString("Kept native editor"));QCOMPARE(entries().first().toMap().value("rect").toMap().value("y").toDouble(),source.value("y").toDouble());
        reader->submit("marks_undo");QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(entries().first().toMap().value("note").toString(),text);reader->submit("marks_redo");QTRY_COMPARE(reader->pendingCommands(),0);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"saveDocument",Q_ARG(QVariant,false)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));QVERIFY(!reader->hasUnsavedChanges());
        ReaderController reopened;reopened.openFile(QUrl::fromLocalFile(path));QTRY_COMPARE_WITH_TIMEOUT(reopened.pageCount(),1,10000);QTRY_COMPARE(reopened.pendingCommands(),0);QCOMPARE(reopened.data().value("annotations").toList().first().toMap().value("contents").toString(),QString("Kept native editor"));
    }

void ReaderChecks::paperFormWidgetsRetainTheirNativeSelectionAndSourceRectangles() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("paper-form.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/form-fields.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),2,10000);QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"toggleForms"));QTRY_VERIFY(reader->data().contains("forms"));QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(settleReaderViewport(view.window));
        QVariantMap field,source;for(const auto &v:reader->data().value("forms").toMap().value("fields").toList()){const auto f=v.toMap();const auto widgets=f.value("widgets").toList();if(f.value("kind")=="text" && f.value("editable").toBool() && !f.value("multiline").toBool() && !widgets.isEmpty() && widgets.first().toMap().value("page").toInt()==0){field=f;source=widgets.first().toMap();break;}}
        QVERIFY(!field.isEmpty());QPointer<QQuickItem> input=visualItem(view.window->contentItem(),"formText_"+field.value("id").toString()+"_0");QVERIFY(input && input->isVisible());auto *widget=input->parentItem();auto *page=qobject_cast<PageItem *>(visualItem(view.window->contentItem(),"pdfPage0"));QVERIFY(page);const auto height=reader->pages().first().toMap().value("height").toDouble(),y=source.value("y_pt").toDouble();QVERIFY(y>1);input->forceActiveFocus();QVERIFY(QMetaObject::invokeMethod(input,"selectAll"));const auto selected=input->property("selectedText");const auto text=input->property("text");auto *identity=input.data();
        for(double gap:{20.0,80.0,40.0}) {QVERIFY(page->configurePaper(height,y/2,gap));QTRY_VERIFY(std::abs(widget->y()-(y+gap)*readerSurfaceForTest(view.window)->property("zoom").toDouble())<.75);QVERIFY(input.data()==identity && input->hasActiveFocus());QCOMPARE(input->property("selectedText"),selected);QCOMPARE(input->property("text"),text);QVERIFY(reader->editDrafts().isEmpty());}
        const double sourceHeight=source.value("height_pt").toDouble();QVERIFY(page->configurePaper(height,y+sourceHeight/2,80));QTRY_VERIFY(std::abs(widget->height()-(sourceHeight+80)*readerSurfaceForTest(view.window)->property("zoom").toDouble())<.75);QVERIFY(input->hasActiveFocus());
        if(qEnvironmentVariableIsSet("LYRA_READER_PAPER_EVIDENCE_DIR")){const auto dir=qEnvironmentVariable("LYRA_READER_PAPER_EVIDENCE_DIR");QVERIFY(QDir().mkpath(dir));QTest::qWait(40);QVERIFY(view.window->grabWindow().save(dir+"/form-widget.png"));}
        QInputMethodEvent event;event.setCommitString("Paper form value");QCoreApplication::sendEvent(input,&event);QTRY_COMPARE(reader->editDrafts().value("forms").toMap().value(field.value("id").toString()).toMap().value("text").toString(),QString("Paper form value"));QVERIFY(page->configurePaper(height,y/2,40));QVERIFY(input.data()==identity);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"saveDocument",Q_ARG(QVariant,false)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));
        ReaderController reopened;reopened.openFile(QUrl::fromLocalFile(path));QTRY_COMPARE_WITH_TIMEOUT(reopened.pageCount(),2,10000);reopened.submit("forms");QTRY_COMPARE(reopened.pendingCommands(),0);QVariantMap saved;for(const auto &v:reopened.data().value("forms").toMap().value("fields").toList())if(v.toMap().value("name")==field.value("name"))saved=v.toMap();QVERIFY(!saved.isEmpty());QCOMPARE(saved.value("value").toString(),QString("Paper form value"));QCOMPARE(saved.value("widgets").toList().first().toMap().value("y_pt"),source.value("y_pt"));
    }

void ReaderChecks::paperContentEditorMovesWithoutChangingItsPdfCommandBounds() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("paper-content.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),1,10000);QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"setSecondaryRow",Q_ARG(QVariant,"edit"),Q_ARG(QVariant,false)));QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(settleReaderViewport(view.window));
        QVariantMap item;for(const auto &v:reader->data().value("content_objects").toMap().value("items").toList())if(v.toMap().value("can_edit_text").toBool()){item=v.toMap();break;}QVERIFY(!item.isEmpty());auto *editor=view.window->findChild<QObject *>("contentEditing");QVERIFY(editor);QVERIFY(QMetaObject::invokeMethod(editor,"editText",Q_ARG(QVariant,item),Q_ARG(QVariant,0)));
        QPointer<QQuickItem> input;QTRY_VERIFY((input=visualItem(view.window->contentItem(),"contentInlineText0")) && input->isVisible() && input->hasActiveFocus());auto *scroll=visualItem(view.window->contentItem(),"contentInlineScroll0");QVERIFY(scroll);auto *page=qobject_cast<PageItem *>(visualItem(view.window->contentItem(),"pdfPage0"));QVERIFY(page);
        const auto value=[](const QVariant &v){return v.metaType()==QMetaType::fromType<QJSValue>()?v.value<QJSValue>().toVariant():v;};const auto source=value(editor->property("payload")).toMap().value("bounds").toMap();const double y=source.value("y").toDouble(),height=reader->pages().first().toMap().value("height").toDouble();QVERIFY(y>1);const auto text=input->property("text");QVERIFY(QMetaObject::invokeMethod(input,"selectAll"));const auto selected=input->property("selectedText");auto *identity=input.data();
        for(double gap:{20.0,80.0,40.0}){QVERIFY(page->configurePaper(height,y/2,gap));QTRY_VERIFY(std::abs(scroll->y()-(y+gap)*readerSurfaceForTest(view.window)->property("zoom").toDouble())<.75);QVERIFY(input.data()==identity && input->hasActiveFocus());QCOMPARE(input->property("text"),text);QCOMPARE(input->property("selectedText"),selected);QCOMPARE(value(editor->property("payload")).toMap().value("bounds").toMap(),source);}
        if(qEnvironmentVariableIsSet("LYRA_READER_PAPER_EVIDENCE_DIR")){const auto dir=qEnvironmentVariable("LYRA_READER_PAPER_EVIDENCE_DIR");QVERIFY(QDir().mkpath(dir));QTest::qWait(40);QVERIFY(view.window->grabWindow().save(dir+"/content-editor.png"));}
        for(char key:QByteArray("Native content draft"))QTest::keyClick(view.window,key);QCOMPARE(value(editor->property("payload")).toMap().value("bounds").toMap(),source);QTest::keyClick(view.window,Qt::Key_Escape);QTRY_VERIFY(!reader->hasEditDrafts());QVERIFY(!reader->hasUnsavedChanges());
    }

void ReaderChecks::paperPointerSelectionAndInkSkipTheGap_data() {
        QTest::addColumn<double>("zoom");QTest::newRow("100-percent")<<1.0;QTest::newRow("125-percent")<<1.25;
    }

void ReaderChecks::paperPointerSelectionAndInkSkipTheGap() {
        QFETCH(double,zoom);QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("paper-pointer.pdf");
        {QPdfWriter pdf(path);pdf.setResolution(72);pdf.setPageSize(QPageSize(QSizeF(400,500),QPageSize::Point));pdf.setPageMargins(QMarginsF(0,0,0,0));QPainter painter(&pdf);QVERIFY(painter.isActive());painter.setFont(QFont("DejaVu Sans",16));painter.drawText(QPointF(50,90),"UPPER");painter.drawText(QPointF(50,270),"LOWER");}
        ReaderController reader;QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("reader",&reader);engine.load(QUrl("qrc:/qml/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);reader.openFile(QUrl::fromLocalFile(path));QTRY_COMPARE_WITH_TIMEOUT(reader.pageCount(),1,10000);QTRY_COMPARE(reader.pendingCommands(),0);QVERIFY(settleReaderViewport(window));
        // Opening the 46-point row can legitimately refit the viewport. Finish that change
        // before freezing the scale used for native pointer coordinates.
        readerSurfaceForTest(window)->setProperty("secondaryRow","annotate");QVERIFY(settleReaderViewport(window));readerSurfaceForTest(window)->setProperty("fitting",false);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"changeZoom",Q_ARG(QVariant,zoom),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));QTRY_VERIFY(std::abs(readerSurfaceForTest(window)->property("zoom").toDouble()-zoom)<.001);
        auto *page=qobject_cast<PageItem *>(visualItem(window->contentItem(),"pdfPage0"));QVERIFY(page);QVERIFY(page->configurePaper(500,150,80));reader.requestText(0);QTRY_VERIFY(reader.textPages().contains("0"));
        const auto entries=[&]{return reader.data().value("marks").toMap().value("annotations").toList();};
        const auto point=[&](double x,double y){return page->mapToScene(QPointF(x*zoom,y*zoom)).toPoint();};
        const auto value=[](const QVariant &v){return v.metaType()==QMetaType::fromType<QJSValue>()?v.value<QJSValue>().toVariant():v;};
        QCOMPARE(page->paperPoint(QPointF(50,190)).value("hit").toBool(),false);QCOMPARE(page->paperPoint(QPointF(50,350)).value("y").toDouble(),270.0);QVERIFY(page->paperPoint(QPointF(qQNaN(),0)).contains("error"));
        readerSurfaceForTest(window)->setProperty("annotationTool","select");readerSurfaceForTest(window)->setProperty("selection",QVariant());QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,point(70,190));QVERIFY(!value(readerSurfaceForTest(window)->property("selection")).isValid() || value(readerSurfaceForTest(window)->property("selection")).isNull());
        const auto chars=reader.textPages().value("0").toMap().value("chars").toList();QVariantMap lower;
        for(const auto &v:chars){const auto c=v.toMap();if(c.value("unicode").toInt()=='L' && c.value("y_pt").toDouble()>150){lower=c;break;}}
        QVERIFY(!lower.isEmpty());const auto lowerPoint=point(lower.value("x_pt").toDouble()+lower.value("width_pt").toDouble()/2,lower.value("y_pt").toDouble()+lower.value("height_pt").toDouble()/2+80);
        QTest::mouseDClick(window,Qt::LeftButton,Qt::NoModifier,lowerPoint,20);QVariant selected;QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"selectedText",Q_RETURN_ARG(QVariant,selected)));QCOMPARE(selected.toString(),QString("LOWER"));
        auto *selection=visualItem(window->contentItem(),"paperTextSelection");QVERIFY(selection && selection->isVisible());QVERIFY(selection->property("paperMap").value<PageItem *>()==page);
        if(qEnvironmentVariableIsSet("LYRA_READER_PAPER_EVIDENCE_DIR")){const auto folder=qEnvironmentVariable("LYRA_READER_PAPER_EVIDENCE_DIR");QVERIFY(QDir().mkpath(folder));QTest::qWait(40);QVERIFY(window->grabWindow().save(folder+QString("/pointer-selection-%1.png").arg(zoom)));}
        readerSurfaceForTest(window)->setProperty("selection",QVariant());readerSurfaceForTest(window)->setProperty("annotationTool","ink");
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,point(50,130));QTest::mouseMove(window,point(180,190),20);QTest::mouseMove(window,point(80,350),20);QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,point(80,350),20);QTRY_COMPARE(reader.pendingCommands(),0);QCOMPARE(entries().size(),1);
        auto points=entries().first().toMap().value("paths").toList().first().toList();QCOMPARE(points.size(),2);QVERIFY(std::abs(points.first().toMap().value("y").toDouble()-130)<1);QVERIFY(std::abs(points.last().toMap().value("y").toDouble()-270)<1);
        reader.submit("marks_undo");QTRY_COMPARE(reader.pendingCommands(),0);QVERIFY(entries().isEmpty());
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,point(50,350));QTest::mouseMove(window,point(80,360),20);QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,point(80,360),20);QTRY_COMPARE(reader.pendingCommands(),0);QCOMPARE(entries().size(),1);points=entries().first().toMap().value("paths").toList().first().toList();QVERIFY(std::abs(points.first().toMap().value("y").toDouble()-270)<1);
        reader.submit("marks_undo");QTRY_COMPARE(reader.pendingCommands(),0);QVERIFY(entries().isEmpty());
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,point(50,190));QTest::mouseMove(window,point(80,350),20);QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,point(80,350),20);QTRY_COMPARE(reader.pendingCommands(),0);QVERIFY(entries().isEmpty());
        qInfo()<<"paper-pointer graphicsApi"<<int(window->rendererInterface()->graphicsApi())<<QGuiApplication::platformName();
    }

void ReaderChecks::eraserPaperGapDoesNotCutHiddenInkAndTheVisibleSweepHasOneUndo() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("paper-eraser.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        ReaderController reader;QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("reader",&reader);engine.load(QUrl("qrc:/qml/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
        reader.openFile(QUrl::fromLocalFile(path));QTRY_COMPARE_WITH_TIMEOUT(reader.pageCount(),1,10000);QTRY_COMPARE(reader.pendingCommands(),0);
        readerSurfaceForTest(window)->setProperty("fitting",false);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"changeZoom",Q_ARG(QVariant,1.0),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));
        QTRY_VERIFY(visualItem(window->contentItem(),"pdfPage0"));auto *page=qobject_cast<PageItem *>(visualItem(window->contentItem(),"pdfPage0"));QVERIFY(page);
        const auto height=reader.pages().first().toMap().value("height").toDouble();QVERIFY(page->configurePaper(height,200,200));
        const auto entries=[&]{return reader.data().value("marks").toMap().value("annotations").toList();};
        const QVariantMap ink{{"kind","ink"},{"page",0},{"version",1},{"paths",QVariantList{QVariantList{QVariantMap{{"x",200},{"y",250}},QVariantMap{{"x",300},{"y",250}}}}},{"strokeWidth",2},{"color","#1B7F3BFF"},{"note","paper sweep fixture"}};
        reader.submit("mark_create",{{"entry",ink}});QTRY_COMPARE(reader.pendingCommands(),0);QCOMPARE(entries().size(),1);const auto original=entries();
        readerSurfaceForTest(window)->setProperty("annotationTool","eraser");
        const auto begin=[&](double y){const QVariant point=QVariantMap{{"x",250},{"y",y}};return QMetaObject::invokeMethod(readerSurfaceForTest(window),"beginErase",Q_ARG(QVariant,0),Q_ARG(QVariant,point));};
        const auto finish=[&]{return QMetaObject::invokeMethod(readerSurfaceForTest(window),"commitErase");};
        const auto idle=[&]{return reader.pendingCommands()==0 && readerSurfaceForTest(window)->property("eraserToken").toString().isEmpty();};
        QVERIFY(begin(250));QTRY_COMPARE(reader.pendingCommands(),0);QVERIFY(finish());QTRY_VERIFY_WITH_TIMEOUT(idle(),10000);QCOMPARE(entries(),original);
        QVERIFY(begin(450));QTRY_COMPARE(reader.pendingCommands(),0);
        const auto value=readerSurfaceForTest(window)->property("erasePreview");const auto preview=value.metaType()==QMetaType::fromType<QJSValue>()?value.value<QJSValue>().toVariant().toList():value.toList();QCOMPARE(preview.size(),2);
        QVERIFY(finish());QTRY_VERIFY_WITH_TIMEOUT(idle(),10000);QCOMPARE(entries().size(),2);
        for(int i=0;i<2;++i)QCOMPARE(entries()[i].toMap().value("paths"),preview[i].toMap().value("paths"));
        reader.submit("marks_undo");QTRY_COMPARE(reader.pendingCommands(),0);QCOMPARE(entries(),original);
        const auto invalid=page->paperEraserSegments(QPointF(qQNaN(),0),QPointF(0,0));QVERIFY(invalid.contains("error"));
    }

void ReaderChecks::paperSegmentsKeepPixelsTexturePayloadAndRasterDemand_data() {
        QTest::addColumn<double>("zoom");QTest::addColumn<bool>("tiles");QTest::addColumn<QString>("appearance");QTest::addColumn<bool>("paintMarks");QTest::addColumn<double>("rotation");
        QTest::newRow("100-percent")<<1.0<<false<<QString("original")<<false<<0.0;QTest::newRow("150-percent")<<1.5<<false<<QString("original")<<false<<0.0;QTest::newRow("400-percent-tiles")<<4.0<<true<<QString("original")<<false<<0.0;
        QTest::newRow("100-percent-warm")<<1.0<<false<<QString("warm")<<false<<0.0;QTest::newRow("400-percent-night-tiles")<<4.0<<true<<QString("night")<<false<<0.0;
        QTest::newRow("100-percent-annotations")<<1.0<<false<<QString("original")<<true<<0.0;QTest::newRow("150-percent-annotations")<<1.5<<false<<QString("original")<<true<<0.0;QTest::newRow("400-percent-night-annotations")<<4.0<<true<<QString("night")<<true<<0.0;
        QTest::newRow("100-percent-rotated-annotations")<<1.0<<false<<QString("original")<<true<<10.0;
    }

void ReaderChecks::paperSegmentsKeepPixelsTexturePayloadAndRasterDemand() {
        QFETCH(double,zoom);QFETCH(bool,tiles);QFETCH(QString,appearance);QFETCH(bool,paintMarks);QFETCH(double,rotation);const double paperWidth=tiles?480:160,paperHeight=tiles?720:240,split=tiles?40:84,gapLimit=tiles?30:60;QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("paper-stripes.pdf");
        {
            QPdfWriter pdf(path);pdf.setResolution(72);pdf.setPageSize(QPageSize(QSizeF(paperWidth,paperHeight),QPageSize::Point));pdf.setPageMargins(QMarginsF(0,0,0,0));
            QPainter painter(&pdf);QVERIFY(painter.isActive());
            for(int row=0;row<int(paperHeight/10);++row)painter.fillRect(QRectF(0,row*10,paperWidth,10),QColor(30+(row*37)%180,25+(row*53)%180,20+(row*71)%180));
        }
        QFile source(path);QVERIFY(source.open(QIODevice::ReadOnly));const auto originalPdf=source.readAll();source.close();
        ReaderController reader;reader.openFile(QUrl::fromLocalFile(path));QTRY_COMPARE_WITH_TIMEOUT(reader.pageCount(),1,10000);QTRY_COMPARE(reader.pendingCommands(),0);
        const auto size=reader.pages().first().toMap();QCOMPARE(size.value("width").toDouble(),paperWidth);QCOMPARE(size.value("height").toDouble(),paperHeight);
        QQuickWindow window;window.resize(420,600);window.setColor(QColor(11,19,29));window.setPersistentSceneGraph(false);
        if(QGuiApplication::platformName()!="offscreen")window.setMaximumSize(QSize(420,600));
        QQuickItem group(window.contentItem());group.setPosition(QPointF(20,20));group.setTransformOrigin(QQuickItem::TopLeft);group.setRotation(rotation);
        PageItem page;page.setParentItem(&group);page.setPosition(QPointF(0,0));page.setSize(QSizeF(paperWidth*zoom,paperHeight*zoom));page.setRasterScale(zoom);page.setPaperAppearance(appearance);page.setController(&reader);page.setPageIndex(0);page.setTilesEnabled(true);page.setVisibleRegion(QRectF(0,0,qMin(paperWidth,400/zoom),qMin(paperHeight,580/zoom)));
        AnnotationOverlay annotations;annotations.setParentItem(&group);annotations.setPosition(page.position());annotations.setSize(page.size());annotations.setZoom(zoom);annotations.setPaperAppearance(appearance);annotations.setPaperMap(&page);
        if(paintMarks)annotations.setAnnotations({
            QVariantMap{{"id","tear-highlight"},{"kind","highlight"},{"color","#FFCC4080"},{"blend","multiply"},{"quads",QVariantList{QVariantMap{{"x",5},{"y",5},{"width",145},{"height",225}}}}},
            QVariantMap{{"id","tear-ink"},{"kind","ink"},{"color","#C03030FF"},{"strokeWidth",3},{"paths",QVariantList{QVariantList{QVariantMap{{"x",20},{"y",20}},QVariantMap{{"x",140},{"y",220}}}}}}
        });
        window.show();QTRY_VERIFY2_WITH_TIMEOUT(page.refined() && page.texturesReady(),qPrintable(QString("loaded=%1 refined=%2 pending=%3 error=%4").arg(page.loaded()).arg(page.refined()).arg(reader.pendingRasters()).arg(reader.error())),15000);QTRY_COMPARE_WITH_TIMEOUT(reader.pendingRasters(),0,15000);QTest::qWait(80);
        qInfo()<<"Paper segment graphics API:"<<window.rendererInterface()->graphicsApi()<<"platform:"<<QGuiApplication::platformName();
        if(tiles)QVERIFY(page.loadedTileCount()>0);const auto before=window.grabWindow();QVERIFY(!before.isNull());const auto evidence=qEnvironmentVariable("LYRA_READER_PAPER_EVIDENCE_DIR");const auto prefix=QString("/paper-%1-%2-%3-r%4").arg(int(zoom*100)).arg(appearance).arg(paintMarks?"annotations":"plain").arg(int(rotation));if(!evidence.isEmpty()){QVERIFY(QDir().mkpath(evidence));QVERIFY(before.save(evidence+prefix+"-before.png"));}const auto completed=reader.completedRasters();const auto textureBytes=RenderBudget::statistics().value("textureBytes").toLongLong();QVERIFY(textureBytes>0);
        const auto sample=[&](const QImage &image,double x,double y){const auto scene=group.mapToScene(QPointF(x-20,y-20));return image.pixelColor(qBound(0,int(scene.x()*image.width()/window.width()),image.width()-1),qBound(0,int(scene.y()*image.height()/window.height()),image.height()-1));};
        const auto closeColour=[](const QColor &a,const QColor &b){return std::abs(a.red()-b.red())<=2 && std::abs(a.green()-b.green())<=2 && std::abs(a.blue()-b.blue())<=2;};
        QVERIFY(!closeColour(sample(before,40,20+15*zoom),window.color()));
        QSignalSpy frames(&window,&QQuickWindow::frameSwapped);qulonglong stableBuilds=0;
        for(int step=0;step<=4;++step) {
            const double gap=gapLimit*step/4;const auto previous=frames.size();QVERIFY(page.configurePaper(paperHeight,split,gap));page.setHeight((paperHeight+gap)*zoom);annotations.setHeight(page.height());window.update();
            QTRY_VERIFY_WITH_TIMEOUT(frames.size()>previous,3000);QTest::qWait(40);const auto opened=window.grabWindow();QVERIFY(!opened.isNull());if(!evidence.isEmpty())QVERIFY(opened.save(evidence+prefix+QString("-step%1.png").arg(step)));
            for(int row:{0,2,5,7,10,13,17,22}) {
                const double originalY=row*10+5,shift=originalY>=split?gap:0;
                if(20+(originalY+shift)*zoom>=window.height()-10)continue;
                QVERIFY2(closeColour(sample(before,20+80*zoom,20+originalY*zoom),sample(opened,20+80*zoom,20+(originalY+shift)*zoom)),qPrintable(QString("row %1 gap %2 before %3 after %4").arg(row).arg(gap).arg(sample(before,20+80*zoom,20+originalY*zoom).name()).arg(sample(opened,20+80*zoom,20+(originalY+shift)*zoom).name())));
            }
            if(gap>0)QVERIFY(closeColour(sample(opened,20+80*zoom,20+(split+gap/2)*zoom),window.color()));
            QCOMPARE(reader.completedRasters(),completed);QCOMPARE(reader.pendingRasters(),0);QCOMPARE(RenderBudget::statistics().value("textureBytes").toLongLong(),textureBytes);QVERIFY(page.paperGeometryError().isEmpty());
            if(step==1)stableBuilds=annotations.geometryBuildCount();else if(step>1)QCOMPARE(annotations.geometryBuildCount(),stableBuilds);
        }
        QVERIFY(!page.configurePaper(paperHeight,split,qQNaN()));QVERIFY(page.paperGeometryActive());QVERIFY(!page.paperGeometryError().isEmpty());
        QVERIFY(!page.configurePaper(paperHeight,split,1e300));QVERIFY(!page.paperGeometryError().isEmpty());
        QVERIFY(page.configurePaper(paperHeight,split,gapLimit));QVERIFY(page.paperGeometryError().isEmpty());
        page.clearPaperGeometry();page.setHeight(paperHeight*zoom);annotations.setHeight(page.height());window.update();QTest::qWait(50);const auto closed=window.grabWindow();QVERIFY(!closed.isNull());
        for(int row:{2,7,10})QVERIFY(closeColour(sample(before,20+80*zoom,20+(row*10+5)*zoom),sample(closed,20+80*zoom,20+(row*10+5)*zoom)));
        QCOMPARE(reader.completedRasters(),completed);QVERIFY(page.configurePaper(paperHeight,split,gapLimit));reader.openFile(QUrl::fromLocalFile(path));QTRY_VERIFY(!reader.loading() && reader.pendingCommands()==0);QVERIFY(!page.paperGeometryActive());
        window.hide();window.releaseResources();page.setController(nullptr);QTRY_COMPARE_WITH_TIMEOUT(RenderBudget::statistics().value("textureBytes").toLongLong(),0,10000);
        QVERIFY(source.open(QIODevice::ReadOnly));QCOMPARE(source.readAll(),originalPdf);
    }

void ReaderChecks::rasterVisibilityNotifiesForPausedBandsOwnersAndWindowVisibility() {
        ReaderController reader;reader.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));QTRY_VERIFY(reader.pageCount()==1 && !reader.loading() && !reader.pendingCommands());
        QQuickWindow window;window.resize(480,640);PageItem page;page.setParentItem(window.contentItem());page.setRasterDemandPaused(true);
        page.setController(&reader);page.setPageIndex(0);page.setSize(QSizeF(595,842));page.setTilesEnabled(true);page.setVisibleRegion(QRectF(0,0,300,400));
        QSignalSpy visibility(&page,&PageItem::rasterDemandVisibleChanged);QVERIFY(!page.rasterDemandVisible());window.show();QTRY_VERIFY(page.rasterDemandVisible());QVERIFY(visibility.count()>0);
        const auto completed=reader.completedRasters();int count=visibility.count();
        page.setVisibleRegion(QRectF(0,1000,300,400));QVERIFY(!page.rasterDemandVisible());QCOMPARE(visibility.count(),count+1);
        count=visibility.count();page.setVisibleRegion(QRectF(0,0,300,400));QVERIFY(page.rasterDemandVisible());QCOMPARE(visibility.count(),count+1);
        page.setResourceActive(false);QVERIFY(!page.rasterDemandVisible());page.setResourceActive(true);QVERIFY(page.rasterDemandVisible());
        window.hide();QTRY_VERIFY(!page.rasterDemandVisible());window.show();QTRY_VERIFY(page.rasterDemandVisible());
        page.setController(nullptr);QVERIFY(!page.rasterDemandVisible());page.setController(&reader);QVERIFY(page.rasterDemandVisible());
        page.setPageIndex(99);QVERIFY(!page.rasterDemandVisible());page.setPageIndex(0);QVERIFY(page.rasterDemandVisible());
        QTest::qWait(150);QCOMPARE(reader.completedRasters(),completed);QCOMPARE(reader.pendingRasters(),0);
    }

void ReaderChecks::retainedOffscreenPagesDoNotAnimateTheirLoadingIndicators() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("idle-pages.pdf");QVERIFY(QFile::copy(QCoreApplication::applicationDirPath()+"/fixtures/qt-nine-pages.pdf",path));
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);window->resize(1200,820);
        view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_VERIFY(reader->pageCount()==9 && !reader->loading() && !reader->pendingCommands());
        readerSurfaceForTest(window)->setProperty("reduceMotion",true);readerSurfaceForTest(window)->setProperty("fitting",false);readerSurfaceForTest(window)->setProperty("zoom",1.0);QVERIFY(settleReaderViewport(window));
        auto *list=visualItem(window->contentItem(),"pageList");QVERIFY(list);
        readerSurfaceForTest(window)->setProperty("zoom",list->height()*1.2/reader->pages().first().toMap().value("height").toDouble());QVERIFY(settleReaderViewport(window));
        QPointer<PageItem> offscreen;QTRY_VERIFY((offscreen=qobject_cast<PageItem *>(visualItem(window->contentItem(),"pdfPage1"))));
        const auto viewport=list->mapRectToScene(list->boundingRect());
        QVERIFY(offscreen->mapRectToScene(offscreen->boundingRect()).intersected(viewport).isEmpty());QVERIFY(!offscreen->loaded());
        QPointer<QQuickItem> indicator;
        for(auto *child:offscreen->parentItem()->childItems())if(child->inherits("QQuickBusyIndicator")){indicator=child;break;}
        QVERIFY(indicator);QTRY_VERIFY_WITH_TIMEOUT(!indicator->property("running").toBool(),3000);
        QVERIFY(settleRasterWork(reader));
        std::vector<std::unique_ptr<HeldRasterAdmission>> blocked;
        for(int i=0;i<RasterJobs::maximumQueued;++i){auto slot=std::make_unique<HeldRasterAdmission>();QVERIFY(slot->ticket);blocked.push_back(std::move(slot));}
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,1),Q_ARG(QVariant,0)));
        QTRY_COMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),1);QTRY_VERIFY(indicator && indicator->property("running").toBool());
        blocked.clear();QTRY_VERIFY_WITH_TIMEOUT(offscreen && offscreen->loaded() && !indicator->property("running").toBool(),15000);
        QVERIFY(settleRasterWork(reader));QTest::qWait(600);
        QSignalSpy idleFrames(window,&QQuickWindow::frameSwapped);QTest::qWait(400);
        qInfo()<<"Settled virtual-page idle scene callbacks over400ms:"<<idleFrames.count();
        QVERIFY2(idleFrames.count()<=4,"Unloaded clipped rows kept the scene animating after visible pages settled");
    }

void ReaderChecks::visibleTileWorkersAdvanceWithoutPerTileGuiHandoffs() {
        ReaderController reader;reader.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));
        QTRY_VERIFY(reader.pageCount()==1 && !reader.loading() && !reader.pendingCommands());
        QTRY_VERIFY(RasterJobs::liveCounts().running==0 && RasterJobs::liveCounts().queued==0);
        const auto before=RasterJobs::liveCounts().completed;
        const auto plan=reader.requestTilesForSurface(991,0,4.,64*1024*1024,QRectF(0,0,360,360),{});
        QVERIFY(plan.accepted && plan.tiles.size()>=4);
        // Deliberately do not pump GUI events: a small admitted tile group must
        // finish on its worker even when the GUI is waiting for the next frame.
        QElapsedTimer wait;wait.start();
        while(RasterJobs::liveCounts().completed<before+4 && wait.elapsed()<3000)QTest::qSleep(5);
        const auto completed=RasterJobs::liveCounts().completed-before;
        QVERIFY2(completed==4,qPrintable(QString("Only %1 tiles completed without a GUI handoff").arg(completed)));
        QVERIFY(reader.pendingRasters()>=4);
        QTRY_COMPARE_WITH_TIMEOUT(reader.pendingRasters(),0,15000);
        for(const auto &tile:plan.tiles)QVERIFY(!reader.cachedTile(tile.key).isNull());
        QVERIFY(reader.error().isEmpty());reader.clearRasterDemand(991);
    }

void ReaderChecks::cancellingAnAdmittedTileGroupDoesNotPublishOrStrandRequests() {
        ReaderController reader;reader.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));
        QTRY_VERIFY(reader.pageCount()==1 && !reader.loading() && !reader.pendingCommands());
        QTRY_VERIFY(RasterJobs::liveCounts().running==0 && RasterJobs::liveCounts().queued==0);
        auto entered=std::make_shared<QSemaphore>(),release=std::make_shared<QSemaphore>();auto *pool=RasterJobs::pool();const int count=pool->maxThreadCount();
        for(int i=0;i<count;++i)(void)QtConcurrent::run(pool,[entered,release]{entered->release();release->acquire();});
        auto unblock=qScopeGuard([&]{release->release(count);pool->waitForDone(10000);});QTRY_COMPARE(entered->available(),count);
        const auto plan=reader.requestTilesForSurface(992,0,4.,64*1024*1024,QRectF(0,0,360,360),{});QVERIFY(plan.accepted && plan.tiles.size()>=4);
        QCOMPARE(RasterJobs::liveCounts().queued,4);const auto cancelled=RasterJobs::liveCounts().cancelled;
        reader.clearRasterDemand(992);QCOMPARE(RasterJobs::liveCounts().interactiveQueued,0);QCOMPARE(reader.pendingRasters(),4);
        release->release(count);unblock.dismiss();QTRY_COMPARE_WITH_TIMEOUT(reader.pendingRasters(),0,15000);
        QTRY_COMPARE(RasterJobs::liveCounts().cancelled,cancelled+4);
        for(const auto &tile:plan.tiles)QVERIFY(reader.cachedTile(tile.key).isNull());
        const auto next=reader.requestTilesForSurface(992,0,3.7,64*1024*1024,QRectF(0,0,360,360),{});QVERIFY(next.accepted);
        QTRY_COMPARE_WITH_TIMEOUT(reader.pendingRasters(),0,15000);for(const auto &tile:next.tiles)QVERIFY(!reader.cachedTile(tile.key).isNull());
        QVERIFY(reader.error().isEmpty());reader.clearRasterDemand(992);
    }

void ReaderChecks::lateTileGroupsRespectDocumentGenerationAndReaderClosure_data() {
        QTest::addColumn<bool>("closeReader");QTest::newRow("document-replaced")<<false;QTest::newRow("reader-closed")<<true;
    }

void ReaderChecks::lateTileGroupsRespectDocumentGenerationAndReaderClosure() {
        QFETCH(bool,closeReader);auto reader=std::make_unique<ReaderController>();reader->openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));
        QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());
        QTRY_VERIFY(RasterJobs::liveCounts().running==0 && RasterJobs::liveCounts().queued==0);
        auto entered=std::make_shared<QSemaphore>(),release=std::make_shared<QSemaphore>();auto *pool=RasterJobs::pool();const int count=pool->maxThreadCount();
        for(int i=0;i<count;++i)(void)QtConcurrent::run(pool,[entered,release]{entered->release();release->acquire();});
        auto unblock=qScopeGuard([&]{release->release(count);pool->waitForDone(10000);});QTRY_COMPARE(entered->available(),count);
        const auto plan=reader->requestTilesForSurface(993,0,4.,64*1024*1024,QRectF(0,0,360,360),{});QVERIFY(plan.accepted && plan.tiles.size()>=4);
        QCOMPARE(RasterJobs::liveCounts().queued,4);const auto cancelled=RasterJobs::liveCounts().cancelled;
        TilePlanResult replacement;
        if(closeReader)reader.reset();
        else {
            const auto generation=reader->documentGeneration();reader->openFile(QUrl::fromLocalFile(root+"/tests/fixtures/outlined.pdf"));
            QTRY_VERIFY(reader->documentGeneration()!=generation && reader->pageCount()==3 && !reader->loading() && !reader->pendingCommands());
            replacement=reader->requestTilesForSurface(993,0,3.7,64*1024*1024,QRectF(0,0,360,360),{});QVERIFY(replacement.accepted);
        }
        QCOMPARE(RasterJobs::liveCounts().interactiveQueued,0);release->release(count);unblock.dismiss();
        QTRY_VERIFY_WITH_TIMEOUT(RasterJobs::liveCounts().cancelled>=cancelled+4,15000);
        if(reader) {
            QTRY_COMPARE_WITH_TIMEOUT(reader->pendingRasters(),0,15000);for(const auto &tile:plan.tiles)QVERIFY(reader->cachedTile(tile.key).isNull());
            for(const auto &tile:replacement.tiles)QVERIFY(!reader->cachedTile(tile.key).isNull());QVERIFY(reader->error().isEmpty());reader->clearRasterDemand(993);
        }
        QTRY_VERIFY_WITH_TIMEOUT(RasterJobs::liveCounts().running==0 && RasterJobs::liveCounts().queued==0,15000);
    }

void ReaderChecks::completedTileGroupsCannotPublishIntoAReplacementDocument() {
        ReaderController reader;reader.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));
        QTRY_VERIFY(reader.pageCount()==1 && !reader.loading() && !reader.pendingCommands());
        QTRY_VERIFY(RasterJobs::liveCounts().running==0 && RasterJobs::liveCounts().queued==0);
        const auto completed=RasterJobs::liveCounts().completed;const auto discarded=reader.discardedRasters();
        const auto plan=reader.requestTilesForSurface(994,0,4.,64*1024*1024,QRectF(0,0,360,360),{});QVERIFY(plan.accepted && plan.tiles.size()>=4);
        QElapsedTimer wait;wait.start();while(RasterJobs::liveCounts().completed<completed+4 && wait.elapsed()<3000)QTest::qSleep(5);
        QCOMPARE(RasterJobs::liveCounts().completed,completed+4);
        // These results already exist, so cancelling tickets alone is insufficient.
        // Change generation before the queued GUI completion is allowed to run.
        reader.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/outlined.pdf"));
        QTRY_VERIFY(reader.pageCount()==3 && !reader.loading() && !reader.pendingCommands() && reader.pendingRasters()==0);
        QVERIFY(reader.discardedRasters()>=discarded+4);QCOMPARE(reader.completedRasters(),qulonglong(0));
        for(const auto &tile:plan.tiles)QVERIFY(reader.cachedTile(tile.key).isNull());QVERIFY(reader.error().isEmpty());
    }

void ReaderChecks::deepZoomAcrossRetainedTabsSettlesWithoutAnAnimationLoop_data() {
        QTest::addColumn<bool>("reduceMotion");QTest::addColumn<bool>("facing");
        for(bool reduced:{false,true})for(bool facing:{false,true})QTest::newRow(qPrintable(QString(reduced ? "reduce-motion" : "motion")+(facing ? "-facing" : "-continuous")))<<reduced<<facing;
    }

void ReaderChecks::deepZoomAcrossRetainedTabsSettlesWithoutAnAnimationLoop() {
        QFETCH(bool,reduceMotion);QFETCH(bool,facing);QTemporaryDir scratch;QVERIFY(scratch.isValid());
        const auto path=scratch.filePath("deep-idle-pages.pdf");QVERIFY(QFile::copy(QCoreApplication::applicationDirPath()+"/fixtures/qt-nine-pages.pdf",path));
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);window->resize(2560,1440);readerSurfaceForTest(window)->setProperty("reduceMotion",reduceMotion);
        view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));auto *first=view.workspace.activeReader();QTRY_VERIFY(first->pageCount()==1 && !first->pendingCommands());QVERIFY(settleRasterWork(first));
        view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QVERIFY(reader!=first);QTRY_VERIFY(reader->pageCount()==9 && !reader->loading() && !reader->pendingCommands());
        if(facing){QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setPageLayout",Q_ARG(QVariant,"Facing")));QTRY_COMPARE(reader->pendingCommands(),0);}
        // This measures an idle deep-zoom scene, after initial location restoration.
        // A pending restore can otherwise replace the target page after navigation.
        QVERIFY(settleReaderViewport(window));
        readerSurfaceForTest(window)->setProperty("fitting",false);readerSurfaceForTest(window)->setProperty("zoom",3.6576/window->effectiveDevicePixelRatio());QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,7),Q_ARG(QVariant,0)));QVERIFY(settleReaderViewport(window));QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),7);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"focusReadingView"));auto *list=visualItem(window->contentItem(),"pageList");QVERIFY(list);
        const auto settle=[&]{return reader->pendingRasters()==0 && visualItem(window->contentItem(),"pdfPage7") && visualItem(window->contentItem(),"pdfPage7")->property("texturesReady").toBool();};
        const auto settleState=[&] {
            auto *target=visualItem(window->contentItem(),"pdfPage7");
            return QString("page=%1 restoring=%2 pendingRasters=%3 targetExists=%4 texturesReady=%5 zoom=%6")
                .arg(readerSurfaceForTest(window)->property("currentPage").toInt()).arg(readerSurfaceForTest(window)->property("positionRestoring").toBool())
                .arg(reader->pendingRasters()).arg(target!=nullptr).arg(target && target->property("texturesReady").toBool())
                .arg(readerSurfaceForTest(window)->property("zoom").toDouble());
        };
        QTRY_VERIFY2_WITH_TIMEOUT(settle(),qPrintable(settleState()),15000);QTest::qWait(600);
        const auto point=list->mapToScene(QPointF(list->width()/2,list->height()/2));
        for(int step=0;step<3;++step) {
            const auto previous=readerSurfaceForTest(window)->property("zoom").toDouble();
            QWheelEvent wheel(point,window->mapToGlobal(point.toPoint()),{},QPoint(0,step==2 ? -120 : 120),Qt::NoButton,step==1 ? Qt::NoModifier : Qt::ControlModifier,Qt::NoScrollPhase,false);
            QGuiApplication::sendEvent(window,&wheel);if(step!=1)QTRY_VERIFY(!qFuzzyCompare(readerSurfaceForTest(window)->property("zoom").toDouble(),previous));
            QVERIFY(settleReaderViewport(window));QTRY_VERIFY2_WITH_TIMEOUT(settle(),qPrintable(settleState()),15000);QTest::qWait(600);
            // Raster readiness can precede the vertical thumb's idle timer and fade.
            // Wait for both before counting frames, including when the thumb stays hovered.
            auto *lane=visualItem(list,"documentVerticalScrollBar");QVERIFY(lane);
            auto *capsule=visualItem(lane,"readerScrollCapsule");QVERIFY(capsule);
            QTRY_VERIFY_WITH_TIMEOUT(!lane->property("inUse").toBool(),4000);
            QTRY_COMPARE_WITH_TIMEOUT(capsule->opacity(),lane->property("hovered").toBool() ? 1.0 : 0.0,2000);
            QSignalSpy frames(window,&QQuickWindow::frameSwapped);QTest::qWait(400);
            qInfo()<<"Deep settled step"<<step<<"scene queue callbacks"<<frames.count();
            QVERIFY2(frames.count()<=4,qPrintable(QString("A settled deep-zoom scene kept animating at step %1").arg(step)));
        }
    }

void ReaderChecks::exactTilesPreserveLcdInkAtFractionalScenePlacement_data() {
        QTest::addColumn<double>("density");
        QTest::newRow("149-percent-at-2x") << 1.49 * 2;
        QTest::newRow("deep-zoom") << 3.61;
    }

void ReaderChecks::exactTilesPreserveLcdInkAtFractionalScenePlacement() {
        QFETCH(double,density);
        ReaderController reader;reader.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));
        QTRY_VERIFY(reader.pageCount()==1 && !reader.loading() && !reader.pendingCommands());
        QQuickWindow window;window.resize(1080,720);window.setColor(Qt::white);
        const auto size=reader.pages().first().toMap();const double zoom=density/window.effectiveDevicePixelRatio();
        const QRectF visible(0,0,(window.width()-32)/zoom,(window.height()-32)/zoom);
        PageItem page;page.setParentItem(window.contentItem());page.setPosition(QPointF(13.375,19.625));
        page.setController(&reader);page.setPageIndex(0);page.setSize(QSizeF(size.value("width").toDouble()*zoom,size.value("height").toDouble()*zoom));
        page.setRasterScale(zoom);page.setTilesEnabled(true);page.setVisibleRegion(visible);window.show();
        QTRY_VERIFY_WITH_TIMEOUT(page.refined() && page.texturesReady() && page.loadedTileCount()>1,15000);
        QVERIFY(settleRasterWork(&reader));
        const auto plan=reader.requestTilesForSurface(990,0,density,64*1024*1024,visible,{},true);
        const auto release=qScopeGuard([&]{reader.clearRasterDemand(990);});QVERIFY(plan.accepted);QVERIFY(!plan.tiles.isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(reader.pendingRasters(),0,10000);QTest::qWait(70);
        const auto scene=window.grabWindow();QVERIFY(!scene.isNull());const auto pageOrigin=page.mapToScene(QPointF(0,0))*window.effectiveDevicePixelRatio();
        int subpixels=0,inkTiles=0;double worstMean=0;
        for(const auto &tile:plan.tiles) {
            QCOMPARE(tile.scale,density);QVERIFY(tile.screenText);
            const auto cached=reader.cachedTile(tile.key);QVERIFY(!cached.isNull());
            QString error;const auto native=reader.renderSource()->crop(0,tile.render,density,false,false,&error,nullptr,true);
            QVERIFY2(error.isEmpty(),qPrintable(error));QCOMPARE(cached,native);
            const auto gray=reader.renderSource()->crop(0,tile.render,density,false,false,&error);
            QVERIFY2(error.isEmpty(),qPrintable(error));QCOMPARE(gray.size(),native.size());
            for(int y=0;y<native.height();++y)for(int x=0;x<native.width();++x){const auto c=native.pixelColor(x,y),g=gray.pixelColor(x,y);QCOMPARE(c.alpha(),255);if(g.red()==g.green() && g.green()==g.blue() && std::max({c.red(),c.green(),c.blue()})-std::min({c.red(),c.green(),c.blue()})>8)++subpixels;}
            const auto origin=pageOrigin+tile.render.topLeft()*density;
            const QRect interior(qCeil((tile.target.x()-tile.render.x())*density)+2,qCeil((tile.target.y()-tile.render.y())*density)+2,qFloor(tile.target.width()*density)-4,qFloor(tile.target.height()*density)-4);
            double best=1e9;quint64 used=0;
            for(int oy=-1;oy<=1;++oy)for(int ox=-1;ox<=1;++ox) {
                const int dx=qRound(origin.x())+ox,dy=qRound(origin.y())+oy;double sum=0;quint64 channels=0;
                for(int y=qMax(2,interior.top());y<=qMin(native.height()-3,interior.bottom());++y)
                    for(int x=qMax(2,interior.left());x<=qMin(native.width()-3,interior.right());++x) {
                        if(x+dx<2 || y+dy<2 || x+dx>=scene.width()-2 || y+dy>=scene.height()-2)continue;
                        const auto a=native.pixelColor(x,y),b=scene.pixelColor(x+dx,y+dy);
                        if(a.red()>245 && a.green()>245 && a.blue()>245 && b.red()>245 && b.green()>245 && b.blue()>245)continue;
                        sum+=qAbs(a.red()-b.red())+qAbs(a.green()-b.green())+qAbs(a.blue()-b.blue());channels+=3;
                    }
                if(channels>300 && sum/channels<best){best=sum/channels;used=channels;}
            }
            if(used){++inkTiles;worstMean=qMax(worstMean,best);}
        }
        qInfo()<<"Exact-tile native ink MAE"<<worstMean<<"ink tiles"<<inkTiles<<"LCD pixels"<<subpixels;
        QVERIFY(subpixels>100);QVERIFY(inkTiles>0);
        QVERIFY2(worstMean<.4,qPrintable(QString("Exact tile texels were filtered again: %1").arg(worstMean)));
        const auto completed=reader.completedRasters();for(const auto &mode:{"warm","night","original"}){page.setPaperAppearance(mode);QTest::qWait(60);QVERIFY(page.refined() && page.texturesReady());QCOMPARE(reader.completedRasters(),completed);}
    }

void ReaderChecks::sameTierExactTilesKeepPreviousPixelsUntilReplacement() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());TraceCapture capture;ReaderWindowFactory windows;windows.setRenderTraceSink(capture.sink);
        QPointer<QQuickWindow> window(windows.createWindow());QVERIFY(window);auto *workspace=readerSurfaceForTest(window)->property("session").value<WorkspaceController *>();
        const auto path=scratch.filePath("same-tier.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));workspace->openFile(QUrl::fromLocalFile(path));auto *reader=workspace->activeReader();
        QTRY_VERIFY(reader->pageCount()==1 && !reader->pendingCommands());readerSurfaceForTest(window)->setProperty("fitting",false);readerSurfaceForTest(window)->setProperty("zoom",3.61/window->effectiveDevicePixelRatio());QVERIFY(settleReaderViewport(window));
        auto *page=qobject_cast<PageItem *>(visualItem(window->contentItem(),"pdfPage0"));QVERIFY(page);QTRY_VERIFY_WITH_TIMEOUT(page->texturesReady() && page->loadedTileCount()>1,15000);QVERIFY(settleRasterWork(reader));
        std::vector<std::unique_ptr<HeldRasterAdmission>> blocked;
        for(int i=0;i<RasterJobs::maximumQueued;++i){auto slot=std::make_unique<HeldRasterAdmission>();QVERIFY(slot->ticket);blocked.push_back(std::move(slot));}
        readerSurfaceForTest(window)->setProperty("zoom",3.69/window->effectiveDevicePixelRatio());
        QTRY_COMPARE_WITH_TIMEOUT(page->loadedTileCount(),0,5000);QVERIFY(!page->refined());auto mark=capture.mark();window->update();
        const auto previous=[](const QJsonObject &r){if(r.value("kind")!="content")return false;for(const auto &p:r.value("page_sources").toArray())for(const auto &q:p.toObject().value("quads").toArray())if(q.toObject().value("source")=="previous-tile")return !r.value("sharp").toBool();return false;};
        QTRY_VERIFY_WITH_TIMEOUT(capture.has(mark,previous),5000);
        // Queue a second scale while the intermediate density has no pixels.
        // Observe a fresh frame after both the debounce and request retry timers.
        readerSurfaceForTest(window)->setProperty("zoom",3.82/window->effectiveDevicePixelRatio());
        QTest::qWait(350);
        QCOMPARE(page->loadedTileCount(),0);
        mark=capture.mark();
        window->update();
        QTRY_VERIFY_WITH_TIMEOUT(capture.has(mark,previous),5000);
        blocked.clear();mark=capture.mark();
        QTRY_VERIFY_WITH_TIMEOUT(page->refined() && page->texturesReady(),15000);
        QTRY_VERIFY_WITH_TIMEOUT(capture.has(mark,[](const QJsonObject &r){if(r.value("kind")!="content" || !r.value("sharp").toBool())return false;for(const auto &p:r.value("page_sources").toArray())for(const auto &q:p.toObject().value("quads").toArray())if(q.toObject().value("source")=="previous-tile")return false;return true;}),5000);
        QVERIFY(window->close());QTRY_VERIFY(window.isNull());const auto parsed=capture.analyze(root,scratch.path());QVERIFY2(parsed.first==0,parsed.second.constData());
    }

void ReaderChecks::surfacePlansSeparateExactDensityFromQuarterOctaveCacheKeys() {
        ReaderController reader;reader.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));
        QTRY_VERIFY(reader.pageCount()==1 && !reader.loading() && !reader.pendingCommands());
        QTRY_VERIFY(RasterJobs::statistics().value("queued").toInt()==0 && RasterJobs::statistics().value("running").toInt()==0);
        std::vector<RasterJobs::Handle> admissions;while(auto ticket=RasterJobs::enqueue())admissions.push_back(ticket);
        const auto release=qScopeGuard([&]{reader.clearRasterDemand(989);for(auto &ticket:admissions){RasterJobs::Run run(ticket);}});
        const QRectF visible(80,100,220,180);
        const auto first=reader.requestTilesForSurface(989,0,3.61,64*1024*1024,visible,{});
        const auto second=reader.requestTilesForSurface(989,0,3.69,64*1024*1024,visible,{});
        QVERIFY(first.accepted && second.accepted);QVERIFY(!first.tiles.isEmpty() && !second.tiles.isEmpty());
        QCOMPARE(first.tiles.first().level,second.tiles.first().level);
        QCOMPARE(first.tiles.first().scale,3.61);QCOMPARE(second.tiles.first().scale,3.69);
        QSet<QString> keys;for(const auto &t:first.tiles)keys.insert(t.key);
        for(const auto &t:second.tiles)QVERIFY(!keys.contains(t.key));
        const auto lcd=reader.requestTilesForSurface(989,0,3.61,64*1024*1024,visible,{},true);
        QVERIFY(lcd.accepted);for(const auto &t:lcd.tiles){QVERIFY(t.screenText);QVERIFY(!keys.contains(t.key));}
        const auto coarse=reader.requestTilesForSurface(989,0,3.61,2*1024*1024,visible,{},true);
        QVERIFY(coarse.accepted);for(const auto &t:coarse.tiles){QVERIFY(t.scale<3.61);QVERIFY(!t.screenText);}
        const auto repeated=reader.requestTilesForSurface(989,0,3.61,64*1024*1024,visible,{});
        QCOMPARE(repeated.tiles.size(),first.tiles.size());
        for(qsizetype i=0;i<first.tiles.size();++i)QCOMPARE(repeated.tiles[i].key,first.tiles[i].key);
    }

void ReaderChecks::surfaceDensityPlansKeepTheResidentBudgetAndReportRejection() {
        ReaderController reader;reader.openFile(QUrl::fromLocalFile(QCoreApplication::applicationDirPath()+"/fixtures/qt-nine-pages.pdf"));QTRY_VERIFY(reader.pageCount()==9 && !reader.loading() && reader.pendingCommands()==0);
        QTRY_VERIFY(RasterJobs::statistics().value("queued").toInt()==0 && RasterJobs::statistics().value("running").toInt()==0);
        std::vector<RasterJobs::Handle> admissions;while(auto ticket=RasterJobs::enqueue())admissions.push_back(ticket);
        const auto release=qScopeGuard([&]{reader.clearRasterDemand(987);for(auto &ticket:admissions){RasterJobs::Run run(ticket);}});
        const auto size=reader.pages().first().toMap();const QRectF visible(0,0,size.value("width").toDouble(),size.value("height").toDouble());
        const auto plan=reader.requestTilesForSurface(987,0,4.0,2*1024*1024,visible,{});QVERIFY(plan.accepted);QCOMPARE(plan.tiles.size(),1);QCOMPARE(plan.tiles.first().level,-3);
        const auto bad=reader.requestTilesForSurface(987,0,4.0,0,visible,{});QVERIFY(!bad.accepted);QVERIFY(bad.tiles.isEmpty());QVERIFY(!reader.error().isEmpty());
        const auto retried=reader.requestTilesForSurface(987,0,4.0,2*1024*1024,visible,{});QVERIFY(retried.accepted);QCOMPARE(retried.tiles.size(),1);
    }

void ReaderChecks::densityGridMatchesThePreMigrationNativeRequests() {
        QFile golden(root+"/tests/fixtures/tile-plan/native-density.json");QVERIFY(golden.open(QIODevice::ReadOnly));
        const auto frozen=QJsonDocument::fromJson(golden.readAll()).object();const auto cases=frozen.value("cases").toArray();QCOMPARE(cases.size(),20);
        ReaderController reader;reader.openFile(QUrl::fromLocalFile(QCoreApplication::applicationDirPath()+"/fixtures/qt-nine-pages.pdf"));
        QTRY_VERIFY(reader.pageCount()==9 && !reader.loading() && reader.pendingCommands()==0);
        const auto size=reader.pages().first().toMap();QCOMPARE(size.value("width").toDouble(),frozen.value("pageSize").toObject().value("width").toDouble());QCOMPARE(size.value("height").toDouble(),frozen.value("pageSize").toObject().value("height").toDouble());
        QTRY_VERIFY(RasterJobs::statistics().value("queued").toInt()==0 && RasterJobs::statistics().value("running").toInt()==0);
        std::vector<RasterJobs::Handle> admissions;while(auto ticket=RasterJobs::enqueue())admissions.push_back(ticket);
        const auto release=qScopeGuard([&]{reader.clearRasterDemand(988);for(auto &ticket:admissions){RasterJobs::Run run(ticket);}});
        QCOMPARE(admissions.size(),size_t(RasterJobs::maximumQueued));
        const auto rectangle=[](const QJsonObject &r){return QRectF(r.value("x").toDouble(qQNaN()),r.value("y").toDouble(qQNaN()),r.value("width").toDouble(qQNaN()),r.value("height").toDouble(qQNaN()));};
        const auto near=[](const QRectF &a,const QRectF &b){return std::abs(a.x()-b.x())<1e-8 && std::abs(a.y()-b.y())<1e-8 && std::abs(a.width()-b.width())<1e-8 && std::abs(a.height()-b.height())<1e-8;};
        for(const auto &item:cases){const auto c=item.toObject();const auto name=c.value("name").toString();const auto visible=rectangle(c.value("visible").toObject());
            const auto actual=reader.requestTiles(988,c.value("page").toInt(),c.value("requestedLevel").toInt(),visible,{});const auto expected=c.value("tiles").toArray();
            QCOMPARE(actual.size(),expected.size());QMap<QString,QJsonObject> byKey;for(const auto &e:expected)byKey.insert(e.toObject().value("key").toString(),e.toObject());
            double previous=-1;
            for(const auto &tile:actual){QVERIFY2(byKey.contains(tile.key),qPrintable(name+": "+tile.key));const auto e=byKey.take(tile.key);
                QCOMPARE(tile.page,e.value("page").toInt());QCOMPARE(tile.level,e.value("level").toInt());QCOMPARE(tile.column,e.value("column").toInt());QCOMPARE(tile.row,e.value("row").toInt());
                QVERIFY(std::abs(tile.scale-e.value("scale").toDouble())<1e-12);QVERIFY2(near(tile.target,rectangle(e.value("target").toObject())),qPrintable(name));QVERIFY2(near(tile.render,rectangle(e.value("render").toObject())),qPrintable(name));
                const auto clipped=visible.intersected(QRectF(0,0,size.value("width").toDouble(),size.value("height").toDouble()));const double distance=QLineF(tile.target.center(),clipped.center()).length();QVERIFY(distance+1e-8>=previous);previous=distance;
            }
            QVERIFY(byKey.isEmpty());QVERIFY(reader.error().isEmpty());reader.clearTileDemand(988);
        }
    }

void ReaderChecks::deepZoomRefinesVisibleTilesWithoutSeamsAndSharesTheCacheBudget() {
        ReaderController reader;QQmlApplicationEngine engine;
        engine.addImageProvider("lyrapreview",new NativeImageProvider);
        engine.rootContext()->setContextProperty("reader",&reader);engine.load(QUrl("qrc:/qml/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
        reader.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/alpha-crop.pdf"));
        QTRY_COMPARE_WITH_TIMEOUT(reader.pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);
        QTest::qWait(150); // Let the initial layout and saved-position restore finish.
        auto *view=visualItem(window->contentItem(),"pageList");QVERIFY(view);
        readerSurfaceForTest(window)->setProperty("fitting",false);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"changeZoom",Q_ARG(QVariant,3.7),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));
        QTest::qWait(100);
        const auto refined=[&] {const auto *page=visualItem(window->contentItem(),"pdfPage0");return page && page->property("refined").toBool() && page->property("loadedTileCount").toInt()>0;};
        QTRY_VERIFY(visualItem(window->contentItem(),"pdfPage0"));
        auto *page=visualItem(window->contentItem(),"pdfPage0");
        const double zoom=readerSurfaceForTest(window)->property("zoom").toDouble();
        // Qt can clamp zoom differently at each DPR. Pan from the actual page
        // geometry so the sampled patch and its tile seams land inside the viewport.
        const auto patchStart=page->mapToScene(QPointF(416*zoom,200*zoom));
        const auto delta=patchStart-view->mapToScene(QPointF(40,100));
        view->setProperty("contentX",view->property("contentX").toDouble()+delta.x());
        view->setProperty("contentY",view->property("contentY").toDouble()+delta.y());
        QTRY_VERIFY_WITH_TIMEOUT(refined(),10000);QTRY_COMPARE_WITH_TIMEOUT(reader.pendingRasters(),0,10000);QTest::qWait(100);
        page=visualItem(window->contentItem(),"pdfPage0");QVERIFY(page);
        const auto first=page->mapToScene(QPointF(416*zoom,200*zoom));
        const auto last=page->mapToScene(QPointF(520*zoom,200*zoom));
        const auto visible=view->mapRectToScene(QRectF(0,0,view->width(),view->height()));
        QVERIFY2(visible.contains(first) && visible.contains(last),"The whole sample line must be inside the PDF viewport");
        const double native=zoom*window->effectiveDevicePixelRatio();const int level=int(std::ceil(std::log2(native)*4));
        const auto tiles=reader.requestTiles(1,0,level,QRectF(400,180,130,70),{});QVERIFY(!tiles.isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(reader.pendingRasters(),0,10000);
        // One sample border per edge; irrational density tiers may ceil one extra pixel.
        for(const auto &tile:tiles){const auto image=reader.cachedTile(tile.key);QVERIFY(!image.isNull());QVERIFY(image.width()<=515 && image.height()<=515);QVERIFY(image.sizeInBytes()<=515*515*4);QVERIFY(tile.scale>=native);}
        reader.clearTileDemand(1);
        const auto checkBlack=[&](const QImage &frame,const QColor &expected) {
            const double sx=double(frame.width())/window->width(),sy=double(frame.height())/window->height();
            const int start=qCeil(first.x()*sx),end=qFloor(last.x()*sx),row=qRound(first.y()*sy);
            if(start<0 || end>=frame.width() || row<0 || row>=frame.height() || end-start<10)return false;
            for(int x=start;x<=end;++x) {
                const auto color=frame.pixelColor(x,row);
                if(qAbs(color.red()-expected.red())>3 || qAbs(color.green()-expected.green())>3 || qAbs(color.blue()-expected.blue())>3) {
                    qInfo()<<"Deep zoom patch mismatch at device pixel"<<QPoint(x,row)<<"for scale"<<native<<color;
                    return false;
                }
            }
            return true;
        };
        const auto original=window->grabWindow();QVERIFY2(checkBlack(original,QColor(0,0,0)),"The black patch must stay solid across tile boundaries");
        const auto completed=reader.completedRasters();readerSurfaceForTest(window)->setProperty("paperAppearance","night");QTest::qWait(150);
        QVERIFY(checkBlack(window->grabWindow(),QColor(201,197,189)));QCOMPARE(reader.completedRasters(),completed);
        for(int i=0;i<8;++i){view->setProperty("contentX",double(i*80));view->setProperty("contentY",double(500+i*100));}
        QTRY_VERIFY_WITH_TIMEOUT(refined(),10000);QTRY_COMPARE_WITH_TIMEOUT(reader.pendingRasters(),0,10000);
        QVERIFY(ReaderController::cpuCacheKiB()<=96*1024);
        ReaderController another,third;
        const auto longPdf=QUrl::fromLocalFile(QCoreApplication::applicationDirPath()+"/fixtures/qt-nine-pages.pdf");
        another.openFile(longPdf);third.openFile(longPdf);QTRY_COMPARE_WITH_TIMEOUT(another.pageCount(),9,10000);QTRY_COMPARE_WITH_TIMEOUT(third.pageCount(),9,10000);
        for(int i=0;i<9;++i){another.requestPage(i,4);third.requestPage(i,4);}
        QTRY_COMPARE_WITH_TIMEOUT(another.pendingRasters(),0,15000);QTRY_COMPARE_WITH_TIMEOUT(third.pendingRasters(),0,15000);
        QVERIFY(ReaderController::cpuCacheKiB()<=96*1024);QVERIFY(refined());
        const auto snapshots=qEnvironmentVariable("LYRA_READER_CHECK_SNAPSHOTS");if(!snapshots.isEmpty())QVERIFY(window->grabWindow().save(snapshots+"/lyrareader-deep-zoom.png"));
    }

void ReaderChecks::contentsLinksNavigateWhileChapterReferencesKeepTheirLocalPreviews() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());
        for(const auto &name:{"navigation-notes.pdf","chapter-previews.pdf"})
            QVERIFY(QFile::copy(root+"/tests/fixtures/"+name,scratch.path()+"/"+name));
        WorkspaceController workspace;QQmlApplicationEngine engine;
        engine.addImageProvider("lyrapreview",new NativeImageProvider);
        engine.rootContext()->setContextProperty("workspace",&workspace);
        engine.rootContext()->setContextProperty("reader",workspace.activeReader());
        engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
        auto *preview=workspace.preview();
        workspace.openFile(QUrl::fromLocalFile(scratch.path()+"/navigation-notes.pdf"));
        auto *reader=workspace.activeReader();
        QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),3,10000);
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QTRY_VERIFY(!readerSurfaceForTest(window)->property("positionRestoring").toBool());
        reader->submit("links",{{"page",0}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        const auto links=reader->data().value("links").toList();QCOMPARE(links.size(),2);
        const auto click=[&](const QVariantMap &hit) {
            return QMetaObject::invokeMethod(readerSurfaceForTest(window),"pageClicked",Q_ARG(QVariant,0),
                Q_ARG(QVariant,hit.value("x_pt").toDouble()+hit.value("width_pt").toDouble()-2),
                Q_ARG(QVariant,hit.value("y_pt").toDouble()+hit.value("height_pt").toDouble()/2),
                Q_ARG(QVariant,320),Q_ARG(QVariant,200));
        };
        for(const auto &value:links) {
            const auto link=value.toMap();QVERIFY(link.value("navigation").toBool());
            QVERIFY(click(link));
            QTRY_COMPARE_WITH_TIMEOUT(readerSurfaceForTest(window)->property("currentPage").toInt(),link.value("page").toInt(),10000);
            QVERIFY(!preview->visible());QVERIFY(!preview->loading());
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"goBack"));
            QTRY_COMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),0);
        }
        workspace.openFile(QUrl::fromLocalFile(scratch.path()+"/chapter-previews.pdf"));reader=workspace.activeReader();
        QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),4,10000);
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        reader->submit("caption_mentions",{{"page",0}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        const auto mentions=reader->data().value("caption_mentions").toList();QCOMPARE(mentions.size(),4);
        for(const auto &value:mentions) {
            const auto mention=value.toMap();QVERIFY(click(mention));
            QTRY_VERIFY_WITH_TIMEOUT(preview->visible(),10000);
            QCOMPARE(preview->model().value("kind").toString(),QString("figure"));
            QCOMPARE(preview->model().value("title").toString(),mention.value("kind").toString()+" "+mention.value("label").toString());
            const auto region=preview->model().value("region").toMap();
            QVERIFY(region.value("height_pt").toDouble()>0 && region.value("height_pt").toDouble()<180);
            if(mention.value("kind").toString()=="Equation")QVERIFY(region.value("height_pt").toDouble()<50);
            preview->close();
        }
        reader->submit("citations",{{"page",0}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        const auto citations=reader->data().value("citations").toList();QVariantMap group;
        for(const auto &value:citations)if(value.toMap().value("labels").toList().size()==6)group=value.toMap();
        QVERIFY(!group.isEmpty());QVERIFY(click(group));QTRY_VERIFY_WITH_TIMEOUT(preview->visible(),10000);
        QCOMPARE(preview->model().value("kind").toString(),QString("reference"));
        QCOMPARE(preview->model().value("entries").toList().size(),6);
    }

void ReaderChecks::singleAndTwoAuthorNamesOpenReferenceTextOnTheFirstClick() {
        QTest::failOnWarning(QRegularExpression(QStringLiteral(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign).*")));
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("synthetic-author-year-preview.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/author-year-names.pdf",path));
        QFile source(path);QVERIFY(source.open(QIODevice::ReadOnly));const auto before=source.readAll();source.close();
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_VERIFY_WITH_TIMEOUT(reader->pageCount()==2 && !reader->loading() && !reader->pendingCommands(),10000);QTRY_VERIFY(!readerSurfaceForTest(window)->property("positionRestoring").toBool());
        reader->submit("citations",{{"page",0}});QTRY_COMPARE(reader->pendingCommands(),0);const auto citations=reader->data().value("citations").toList();QCOMPARE(citations.size(),4);
        reader->submit("links",{{"page",0}});QTRY_COMPARE(reader->pendingCommands(),0);const auto links=reader->data().value("links").toList();QCOMPARE(links.size(),2);
        const QStringList expectedTitles{"Prediction with a Synthetic Model.","An Autonomous Synthetic System.","Do Synthetic Models Need Observations.","An Imitation Baseline."};
        const QList<QStringList> expected{{"Hart 1951"},{"Reed 1988"},{"Quinn 2023","Lane 2024"},{"Vale 2010"}};auto *preview=view.workspace.preview();
        for(qsizetype i=0;i<citations.size();++i){
            const auto hit=citations[i].toMap();const auto x=hit.value("x_pt").toDouble()+hit.value("width_pt").toDouble()/2,y=hit.value("y_pt").toDouble()+hit.value("height_pt").toDouble()/2;
            if(i==1 || i==2){const auto link=links[int(i-1)].toMap();QVERIFY(QRectF(link.value("x_pt").toDouble(),link.value("y_pt").toDouble(),link.value("width_pt").toDouble(),link.value("height_pt").toDouble()).contains(QPointF(x,y)));QVERIFY(!link.value("navigation").toBool());}
            // The real page-click route must prefer complete reference text to
            // an internal PDF destination on the first click, including cold links.
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"pageClicked",Q_ARG(QVariant,0),Q_ARG(QVariant,x),Q_ARG(QVariant,y),Q_ARG(QVariant,320),Q_ARG(QVariant,200)));
            QTRY_VERIFY_WITH_TIMEOUT(preview->visible() && !preview->loading(),10000);QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),0);QCOMPARE(preview->model().value("kind").toString(),QString("reference"));QCOMPARE(preview->model().value("entries").toList().first().toMap().value("heading").toString(),expectedTitles[int(i)]);
            const auto entries=preview->model().value("entries").toList();QCOMPARE(entries.size(),expected[i].size());
            for(qsizetype n=0;n<entries.size();++n){const auto entry=entries[n].toMap();QCOMPARE(entry.value("label").toString(),expected[i][n]);QCOMPARE(entry.value("page").toInt(),1);QVERIFY(entry.value("text").toString().contains("Example"));}
            preview->close();QVERIFY(!preview->visible());
        }
        QVERIFY(!reader->hasUnsavedChanges());QVERIFY(source.open(QIODevice::ReadOnly));QCOMPARE(source.readAll(),before);
    }

void ReaderChecks::referencesFiguresAndSectionsUseRealAsynchronousPreviews() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());
        for(const auto &name:{"numeric-citations.pdf","cross-references.pdf","section-references.pdf"})
            QVERIFY(QFile::copy(root+"/tests/fixtures/"+name,scratch.path()+"/"+name));
        WorkspaceController workspace;QQmlApplicationEngine engine;
        engine.addImageProvider("lyrapreview",new NativeImageProvider);
        engine.rootContext()->setContextProperty("workspace",&workspace);
        engine.rootContext()->setContextProperty("reader",workspace.activeReader());
        engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
        auto *preview=workspace.preview();
        workspace.openFile(QUrl::fromLocalFile(scratch.path()+"/numeric-citations.pdf"));
        auto *reader=workspace.activeReader();QTRY_VERIFY_WITH_TIMEOUT(reader->pageCount()>1,10000);
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        reader->submit("citations",{{"page",0}});
        QTRY_VERIFY_WITH_TIMEOUT(reader->data().contains("citations"),10000);
        QVariantMap group;
        for(const auto &value:reader->data().value("citations").toList())if(value.toMap().value("labels").toList().size()>1){group=value.toMap();break;}
        QVERIFY(!group.isEmpty());
        auto click=[&](const QVariantMap &hit) {
            const double x=hit.value("x_pt").toDouble()+hit.value("width_pt").toDouble()/2;
            const double y=hit.value("y_pt").toDouble()+hit.value("height_pt").toDouble()/2;
            return QMetaObject::invokeMethod(readerSurfaceForTest(window),"pageClicked",Q_ARG(QVariant,0),Q_ARG(QVariant,x),Q_ARG(QVariant,y),Q_ARG(QVariant,320),Q_ARG(QVariant,200));
        };
        const auto offset=readerSurfaceForTest(window)->property("pageList").value<QObject *>()->property("contentY").toDouble();
        QVERIFY(click(group));QTRY_VERIFY_WITH_TIMEOUT(preview->visible(),10000);
        QCOMPARE(preview->model().value("kind").toString(),QString("reference"));
        QCOMPARE(preview->model().value("entries").toList().size(),group.value("labels").toList().size());
        QCOMPARE(preview->model().value("page").toInt(),1); // The bibliography, not the source citation page.
        const QMap<QString,QString> headings{{"1","A First Work on Motion."},{"2","A Second Work on Shape."},{"3","A Third Work on Light."},{"4","A Fourth Work on Sound."},{"5","A Fifth Work on Colour."},{"6","A Sixth Work on Texture."},{"7","A Seventh Work on Flow."},{"8","An Eighth Work on Depth."},{"9","A Ninth Work on Edges."},{"10","A Tenth Work on Style."},{"11","An Eleventh Work on Shape."},{"12","The Cited Baseline Method."},{"13","A Thirteenth Work on Pose."},{"14","A Final Work on Motion."}};
        const auto entries=preview->model().value("entries").toList();
        for(const auto &entry:entries) {
            const auto row=entry.toMap();QVERIFY(!row.value("text").toString().isEmpty());QVERIFY(headings.contains(row.value("label").toString()));QCOMPARE(row.value("heading").toString(),headings.value(row.value("label").toString()));
            QVERIFY(!row.value("text").toString().contains(row.value("heading").toString()));
        }
        QQuickItem *heading=nullptr;QTRY_VERIFY((heading=visualItem(window->contentItem(),"referenceEntryHeading0")));QCOMPARE(heading->property("text").toString(),entries.first().toMap().value("heading").toString());QVERIFY(visibleReadOnlyText(window->contentItem(),entries.first().toMap().value("text").toString()));
        QCOMPARE(readerSurfaceForTest(window)->property("pageList").value<QObject *>()->property("contentY").toDouble(),offset);
        auto *surface=readerSurfaceForTest(window);QVERIFY(settleReaderViewport(window));
        const auto frozenPreview=preview->model();const double sourceOffset=surface->property("pageList").value<QObject *>()->property("contentY").toDouble();
        auto *history=window->findChild<NavigationController *>("navigationController");QVERIFY(history);
        const int initialDepth=history->state().value("back").toList().size();
        preview->navigatePage(1);QCOMPARE(surface->property("currentPage").toInt(),1);QCOMPARE(preview->model(),frozenPreview);QVERIFY(preview->visible());
        QCOMPARE(history->state().value("back").toList().size(),initialDepth+1);
        preview->navigatePage(1);QCOMPARE(history->state().value("back").toList().size(),initialDepth+1);
        preview->navigatePage(0);QCOMPARE(surface->property("currentPage").toInt(),0);QCOMPARE(history->state().value("back").toList().size(),initialDepth);
        QVERIFY(std::abs(surface->property("pageList").value<QObject *>()->property("contentY").toDouble()-sourceOffset)<2);
        preview->navigatePage(-1);preview->navigatePage(400);QCOMPARE(surface->property("currentPage").toInt(),0);QCOMPARE(preview->model(),frozenPreview);
        auto *status=window->findChild<QObject *>("operationStatusLabel");QVERIFY(status);readerSurfaceForTest(window)->setProperty("operationStatus","Earlier export completed");
        preview->togglePin();const auto pinned=preview->model();preview->openAt(reader,0,10,10,100,100,1);QCOMPARE(preview->model(),pinned);
        QVERIFY(status->property("text").toString().contains("pinned"));QCOMPARE(readerSurfaceForTest(window)->property("operationStatus").toString(),QString("Earlier export completed"));
        readerSurfaceForTest(window)->setProperty("operationStatus","A newer export completed");QCOMPARE(status->property("text").toString(),QString("A newer export completed"));
        preview->togglePin();QCOMPARE(status->property("text").toString(),QString("A newer export completed"));preview->showEntry(0);
        const auto ready=[&] {const auto *image=visualItem(window->contentItem(),"referencePreviewImage");return image && image->property("status").toInt()==1;};
        QTRY_VERIFY_WITH_TIMEOUT(ready(),10000);
        const auto cropFrame=window->grabWindow();auto *crop=visualItem(window->contentItem(),"referencePreviewImage");QVERIFY(crop);
        const auto bounds=crop->mapRectToScene(QRectF(0,0,crop->width(),crop->height()));
        const double cropDprX=double(cropFrame.width())/window->width(),cropDprY=double(cropFrame.height())/window->height();
        const auto area=QRectF(bounds.x()*cropDprX,bounds.y()*cropDprY,bounds.width()*cropDprX,bounds.height()*cropDprY).toAlignedRect().intersected(cropFrame.rect());
        int black=0,white=0;for(int y=area.top();y<area.bottom();++y)for(int x=area.left();x<area.right();++x){const auto c=cropFrame.pixelColor(x,y);if(c.red()<80 && c.green()<80 && c.blue()<80)++black;if(c.red()>245 && c.green()>245 && c.blue()>245)++white;}
        QVERIFY2(black>20 && white>100,"The budgeted region must render real bibliography ink and paper");
        const auto firstSource=crop->property("source").toUrl();preview->showEntry(1);
        QTRY_VERIFY_WITH_TIMEOUT(visualItem(window->contentItem(),"referencePreviewImage") && visualItem(window->contentItem(),"referencePreviewImage")->property("source").toUrl()!=firstSource,10000);
        QTRY_VERIFY_WITH_TIMEOUT(ready(),10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingRasters(),0,10000);QTest::qWait(100);
        const auto beforePaperJobs=RasterJobs::statistics().value("completed").toLongLong();
        readerSurfaceForTest(window)->setProperty("paperAppearance","warm");QTest::qWait(200);
        QCOMPARE(RasterJobs::statistics().value("completed").toLongLong(),beforePaperJobs);
        readerSurfaceForTest(window)->setProperty("paperAppearance","original");QTest::qWait(50);
        QVERIFY(!preview->imageUrl(450,1.5,"original").isEmpty());
        const auto snapshotDirectory=qEnvironmentVariable("LYRA_READER_CHECK_SNAPSHOTS");
        if(!snapshotDirectory.isEmpty())QVERIFY(window->grabWindow().save(snapshotDirectory+"/lyrareader-preview.png"));
        preview->jump();QTRY_VERIFY(readerSurfaceForTest(window)->property("canGoBack").toBool());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"goBack"));
        QTRY_VERIFY(qAbs(readerSurfaceForTest(window)->property("pageList").value<QObject *>()->property("contentY").toDouble()-offset)<.1);
        const auto target=preview->model();QSignalSpy ordinaryWindow(&workspace,&WorkspaceController::newWindowRequested);preview->openWindow();QCOMPARE(ordinaryWindow.size(),0);
        auto *auxiliary=window->findChild<QQuickWindow *>("pdfPreviewWindow");QVERIFY(auxiliary);QTRY_VERIFY(auxiliary->isVisible());QCOMPARE(readerSurfaceForTest(auxiliary)->property("requestedPage").toInt(),target.value("page").toInt());QCOMPARE(auxiliary->property("targetRegion").toMap().value("y_pt"),target.value("region").toMap().value("y_pt"));if(qEnvironmentVariableIsSet("LYRA_READER_CHECK_PDF_AUX_OBSERVE"))QTest::qWait(1800);QVERIFY(auxiliary->close());if(qEnvironmentVariableIsSet("LYRA_READER_CHECK_PDF_AUX_OBSERVE"))QTest::qWait(800);
        workspace.openFile(QUrl::fromLocalFile(scratch.path()+"/cross-references.pdf"));
        QVERIFY(!preview->visible());reader=workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),3,10000);
        reader->submit("caption_mentions",{{"page",0}});QTRY_VERIFY_WITH_TIMEOUT(reader->data().contains("caption_mentions"),10000);
        const auto mentions=reader->data().value("caption_mentions").toList();QVERIFY(!mentions.isEmpty());
        for(const auto &mention:mentions) {
            QVERIFY(click(mention.toMap()));QTRY_VERIFY_WITH_TIMEOUT(preview->visible(),10000);
            QCOMPARE(preview->model().value("kind").toString(),QString("figure"));
            QTRY_VERIFY_WITH_TIMEOUT(ready(),10000);
            QVERIFY(!preview->model().value("caption").toString().isEmpty());preview->close();
        }
        workspace.openFile(QUrl::fromLocalFile(scratch.path()+"/section-references.pdf"));reader=workspace.activeReader();
        QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),3,10000);reader->submit("links",{{"page",0}});
        QTRY_VERIFY_WITH_TIMEOUT(reader->data().contains("links"),10000);
        const auto links=reader->data().value("links").toList();QCOMPARE(links.size(),2);
        for(int i=0;i<links.size();++i) {
            QVERIFY(click(links.at(i).toMap()));QTRY_VERIFY_WITH_TIMEOUT(preview->visible(),10000);
            QCOMPARE(preview->model().value("kind").toString(),QString("section"));
            if(i==0)QCOMPARE(preview->model().value("section_title").toString(),QString("2 Method"));
            else QVERIFY(preview->model().value("section_title").toString().isEmpty());
            auto *sectionText=visualItem(window->contentItem(),i==0?"previewSectionHeading":"previewSectionReference");
            verifyReadOnlyKeyboard(window,sectionText);QVERIFY(!QTest::currentTestFailed());
            QTest::keyClick(window,Qt::Key_Escape);QTRY_VERIFY(!preview->visible());
        }
    }

void ReaderChecks::resizingEditablePdfTextKeepsItsFontSizeAndReflowsTheWords() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("text-reflow.pdf");
        {QPdfWriter pdf(path);pdf.setResolution(72);pdf.setPageSize(QPageSize(QSizeF(500,600),QPageSize::Point));pdf.setPageMargins(QMarginsF(0,0,0,0));QPainter painter(&pdf);QVERIFY(painter.isActive());painter.fillRect(QRect(0,0,500,600),Qt::white);QVERIFY(painter.end());}
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());QVERIFY(settleReaderViewport(window));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setSecondaryRow",Q_ARG(QVariant,"edit"),Q_ARG(QVariant,false)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        const QString words="alpha beta gamma delta epsilon zeta";
        const auto revision=reader->data().value("content_objects").toMap().value("revision");
        reader->submit("content_stage",{{"page",0},{"command",QVariantMap{{"InsertText",QVariantMap{{"revision",revision},{"text",words},{"bounds",QVariantMap{{"x",70},{"y",80},{"width",320},{"height",30}}},{"font","Helvetica"},{"size",12},{"colour",QVariantList{48,43,37,255}},{"alignment",0}}}}}});
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"saveDocument",Q_ARG(QVariant,false)));QTRY_VERIFY_WITH_TIMEOUT(!reader->pendingCommands() && !reader->hasUnsavedChanges(),15000);
        QFile source(path);QVERIFY(source.open(QIODevice::ReadOnly));const auto original=source.readAll();source.close();
        reader->submit("content_objects",{{"page",0}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVariantMap item;for(const auto &v:reader->data().value("content_objects").toMap().value("items").toList())if(v.toMap().value("kind")=="text"){item=v.toMap();break;}
        QVERIFY(!item.isEmpty());QVERIFY(item.value("can_edit_text").toBool());const auto size=item.value("size").toDouble();QVERIFY(qAbs(size-12)<.01);
        auto *editor=window->findChild<QObject *>("contentEditing");QVERIFY(editor);QVERIFY(QMetaObject::invokeMethod(editor,"select",Q_ARG(QVariant,item),Q_ARG(QVariant,0)));
        const QVariantMap requested{{"x",70},{"y",80},{"width",90},{"height",140}};
        const auto generation=reader->documentGeneration();QVERIFY(QMetaObject::invokeMethod(editor,"applyGeometry",Q_ARG(QVariant,item),Q_ARG(QVariant,requested)));
        QTRY_VERIFY_WITH_TIMEOUT(reader->documentGeneration()!=generation && !reader->pendingCommands(),15000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));
        reader->requestText(0);reader->submit("content_objects",{{"page",0}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(reader->textPages().contains("0"));
        const auto text=reader->textPages().value("0").toMap().value("text").toString();QCOMPARE(text.simplified(),words);QVERIFY(text.trimmed().split(QRegularExpression("[\\r\\n]+"),Qt::SkipEmptyParts).size()>1);
        int lines=0;for(const auto &v:reader->data().value("content_objects").toMap().value("items").toList()){const auto line=v.toMap();if(line.value("kind")=="text"){++lines;QVERIFY(qAbs(line.value("size").toDouble()-size)<.01);}}
        QVERIFY(lines>0);QVERIFY(source.open(QIODevice::ReadOnly));QCOMPARE(source.readAll(),original);source.close();
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"undo"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);reader->requestText(0);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QCOMPARE(reader->textPages().value("0").toMap().value("text").toString().trimmed().split(QRegularExpression("[\\r\\n]+"),Qt::SkipEmptyParts).size(),1);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"redo"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"saveDocument",Q_ARG(QVariant,false)));QTRY_VERIFY_WITH_TIMEOUT(!reader->pendingCommands() && !reader->hasUnsavedChanges(),15000);reader->openFile(QUrl::fromLocalFile(path));QTRY_VERIFY(!reader->loading() && !reader->pendingCommands());reader->requestText(0);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);const auto reopened=reader->textPages().value("0").toMap().value("text").toString();QCOMPARE(reopened.simplified(),words);QVERIFY(reopened.trimmed().split(QRegularExpression("[\\r\\n]+"),Qt::SkipEmptyParts).size()>1);
    }

void ReaderChecks::contentCornersResizeOneSharedRevisionAndSave_data() {
        QTest::addColumn<int>("corner");QTest::addColumn<QString>("kind");QTest::addColumn<bool>("paper");for(const auto &kind:QStringList{"text","image","graphic","link"})for(int i=0;i<4;++i)QTest::newRow(qPrintable(kind+QString::number(i)))<<i<<kind<<false;QTest::newRow("text-across-paper-offset")<<3<<QString("text")<<true;QTest::newRow("graphic-across-paper-offset")<<0<<QString("graphic")<<true;QTest::newRow("link-across-paper-offset")<<1<<QString("link")<<true;
    }

void ReaderChecks::contentCornersResizeOneSharedRevisionAndSave() {
        QFETCH(int,corner);QFETCH(QString,kind);QFETCH(bool,paper);QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("resize-content.pdf");const auto fixture=kind=="graphic"?QString("form-text-pages.pdf"):kind=="link"?QString("link-borders.pdf"):QString("text-page.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/"+fixture,path));QFile file(path);QVERIFY(file.open(QIODevice::ReadOnly));auto original=file.readAll();file.close();NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;if(qEnvironmentVariableIsSet("LYRA_READER_CORNER_DARK_NARROW")){readerSurfaceForTest(window)->setProperty("appearance","dark");window->resize(kind=="image" ? 1000 : 700,600);}view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(!reader->loading() && reader->pageCount()==(kind=="graphic"?2:1) && !reader->pendingCommands());QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setSecondaryRow",Q_ARG(QVariant,"edit"),Q_ARG(QVariant,false)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);if(kind=="image"){const auto png=scratch.filePath("corner-pixels.png");QImage pixels(8,8,QImage::Format_RGBA8888);pixels.fill(Qt::red);{QPainter painter(&pixels);painter.fillRect(QRect(4,0,4,8),Qt::blue);}QVERIFY(pixels.save(png));reader->submit("content_stage",{{"page",0},{"command",QVariantMap{{"InsertImage",QVariantMap{{"revision",reader->data().value("content_objects").toMap().value("revision")},{"bounds",QVariantMap{{"x",200},{"y",300},{"width",120},{"height",120}}},{"image_path",png}}}}}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"saveDocument",Q_ARG(QVariant,false)));QTRY_VERIFY_WITH_TIMEOUT(!reader->pendingCommands() && !reader->hasUnsavedChanges(),15000);QVERIFY(file.open(QIODevice::ReadOnly));original=file.readAll();file.close();reader->submit("content_objects",{{"page",0}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);}const auto model=reader->data().value("content_objects").toMap();QVariantMap item;for(const auto &v:model.value("items").toList()){const auto candidate=v.toMap(),r=candidate.value("bounds").toMap();if((kind=="text" && candidate.value("text").toString().contains("LyraReader fixture")) || (kind=="image" && candidate.value("kind")=="image") || (kind=="graphic" && candidate.value("kind")=="graphic") || (kind=="link" && candidate.value("kind")=="link")){item=candidate;break;}}QVERIFY2(!item.isEmpty(),qPrintable(QString::fromUtf8(QJsonDocument::fromVariant(model).toJson(QJsonDocument::Compact))));auto *editor=window->findChild<QObject *>("contentEditing");QVERIFY(editor);if(kind=="link")QVERIFY(QMetaObject::invokeMethod(editor,"arm",Q_ARG(QVariant,"link")));QVERIFY(QMetaObject::invokeMethod(editor,"select",Q_ARG(QVariant,item),Q_ARG(QVariant,0)));QVERIFY(settleReaderViewport(window));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"applyFit",Q_ARG(QVariant,"page"),Q_ARG(QVariant,0)));QVERIFY(settleReaderViewport(window));if(paper){auto *map=qobject_cast<PageItem *>(visualItem(window->contentItem(),"pdfPage0"));QVERIFY(map);QVERIFY(map->configurePaper(reader->pages().first().toMap().value("height").toDouble(),20,80));}QVERIFY(settleRasterWork(reader));auto *grip=visualItem(window->contentItem(),"contentResizeHandle"+QString::number(corner));auto *pointer=visualItem(window->contentItem(),"contentPointer0");QVERIFY(grip && pointer && grip->isVisible());const auto r=item.value("bounds").toMap();const double z=readerSurfaceForTest(window)->property("zoom").toDouble();const auto start=grip->mapToScene(grip->boundingRect().center()).toPoint();const bool left=corner%2==0,top=corner<2;const auto target=start+QPoint(left?-20:20,top?-15:15);const auto display=pointer->mapFromScene(QPointF(target))/z;const QPointF mapped(display.x(),display.y()-(paper?80:0));const auto pageSize=reader->pages().first().toMap();const QPointF end(qBound(0.0,mapped.x(),pageSize.value("width").toDouble()),qBound(0.0,mapped.y(),pageSize.value("height").toDouble()));const double x1=left?end.x():r.value("x").toDouble(),y1=top?end.y():r.value("y").toDouble(),x2=left?r.value("x").toDouble()+r.value("width").toDouble():end.x(),y2=top?r.value("y").toDouble()+r.value("height").toDouble():end.y();const QRectF expected(x1,y1,x2-x1,y2-y1);auto *drag=window->findChild<ContentDragItem *>("contentDragPreview");QVERIFY(drag);const auto snapshots=qEnvironmentVariable("LYRA_READER_CONTENT_GEOMETRY_SNAPSHOTS");if(!snapshots.isEmpty() && corner==0 && !paper){QVERIFY(QDir().mkpath(snapshots));QVERIFY(window->grabWindow().save(snapshots+"/"+kind+"-handles.png"));}const auto requests=drag->requests(),rasters=reader->completedRasters();QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,start);auto *handles=visualItem(window->contentItem(),"contentResizeHandles0");QVERIFY(handles);const int pressedCorner=handles->property("corner").toInt();if(pressedCorner!=corner){QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,start);QCOMPARE(pressedCorner,corner);}QTest::mouseMove(window,target,20);QTest::qWait(40);QCOMPARE(reader->completedRasters(),rasters);QCOMPARE(drag->requests(),requests);QVERIFY(!reader->hasUnsavedChanges());QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,target);QTRY_VERIFY_WITH_TIMEOUT(!reader->pendingCommands() && reader->hasUnsavedChanges(),15000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));
        const bool reflow=kind=="text" && item.value("can_edit_text").toBool();
        const auto textLayout=[](ReaderController *source){QVariantList result;for(const auto &v:source->data().value("content_objects").toMap().value("items").toList()){const auto entry=v.toMap();if(entry.value("kind")=="text"){QVariantMap run;for(const auto &key:QStringList{"bounds","baseline","text","size","colour"})run.insert(key,entry.value(key));result.append(run);}}return result;};
        QVariantList expectedTextLayout;
        if(reflow) {
            // A reflow frame differs from glyph ink bounds. Use the public typed
            // writer as the layout oracle, independently of the Qt command adapter.
            const auto oraclePath=scratch.filePath("typed-text-oracle.pdf");QSaveFile oracleFile(oraclePath);QVERIFY(oracleFile.open(QIODevice::WriteOnly));const auto bytes=original+"\n% independent-geometry-oracle\n";QCOMPARE(oracleFile.write(bytes),bytes.size());QVERIFY(oracleFile.commit());
            ReaderController oracle;oracle.openFile(QUrl::fromLocalFile(oraclePath));QTRY_VERIFY(!oracle.loading() && oracle.pageCount()==1 && !oracle.pendingCommands());oracle.submit("content_objects",{{"page",0}});QTRY_COMPARE_WITH_TIMEOUT(oracle.pendingCommands(),0,10000);const auto oracleModel=oracle.data().value("content_objects").toMap();
            QVariantMap target;for(const auto &v:oracleModel.value("items").toList())if(v.toMap().value("text")==item.value("text")){target=v.toMap();break;}QVERIFY(!target.isEmpty());
            const QVariantMap bounds{{"x",expected.x()},{"y",expected.y()},{"width",expected.width()},{"height",expected.height()}};
            oracle.submit("content_stage",{{"page",0},{"command",QVariantMap{{"ReplaceText",QVariantMap{{"revision",oracleModel.value("revision")},{"target",target.value("id")},{"text",target.value("text")},{"bounds",bounds},{"font","Original"},{"size",target.value("size")},{"colour",target.value("colour")},{"alignment",0}}}}}});QTRY_COMPARE_WITH_TIMEOUT(oracle.pendingCommands(),0,15000);QVERIFY2(oracle.error().isEmpty(),qPrintable(oracle.error()));oracle.submit("content_objects",{{"page",0}});QTRY_COMPARE_WITH_TIMEOUT(oracle.pendingCommands(),0,10000);expectedTextLayout=textLayout(&oracle);QVERIFY(!expectedTextLayout.isEmpty());
        }
        const auto find=[&](ReaderController *source){QVariantMap found;for(const auto &v:source->data().value("content_objects").toMap().value("items").toList())if(v.toMap().value("id")==item.value("id")){found=v.toMap();break;}return found;};const auto matches=[&](const QVariantMap &value,const QRectF &box){const auto b=value.value("bounds").toMap();return qAbs(b.value("x").toDouble()-box.x())<.1 && qAbs(b.value("y").toDouble()-box.y())<.1 && qAbs(b.value("width").toDouble()-box.width())<.1 && qAbs(b.value("height").toDouble()-box.height())<.1;};reader->submit("content_objects",{{"page",0}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);if(reflow)QCOMPARE(textLayout(reader),expectedTextLayout);else QVERIFY2(matches(find(reader),expected),qPrintable(QString::fromUtf8(QJsonDocument::fromVariant(find(reader)).toJson(QJsonDocument::Compact))));if(kind=="link"){QCOMPARE(find(reader).value("link_uri"),item.value("link_uri"));QCOMPARE(find(reader).value("link_page"),item.value("link_page"));}QVERIFY(file.open(QIODevice::ReadOnly));QCOMPARE(file.readAll(),original);file.close();const auto snapshot=qEnvironmentVariable("LYRA_READER_CORNER_SNAPSHOT");if(!snapshot.isEmpty() && kind=="image" && corner==3)QVERIFY(window->grabWindow().save(snapshot));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"undo"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(!reader->hasUnsavedChanges());QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"redo"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"saveDocument",Q_ARG(QVariant,false)));QTRY_VERIFY_WITH_TIMEOUT(!reader->pendingCommands() && !reader->hasUnsavedChanges(),15000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));ReaderController reopened;reopened.openFile(QUrl::fromLocalFile(path));QTRY_VERIFY(!reopened.loading() && reopened.pageCount()==(kind=="graphic"?2:1) && !reopened.pendingCommands());reopened.submit("content_objects",{{"page",0}});QTRY_COMPARE_WITH_TIMEOUT(reopened.pendingCommands(),0,10000);if(reflow)QCOMPARE(textLayout(&reopened),expectedTextLayout);else QVERIFY(matches(find(&reopened),expected));if(kind=="link"){QCOMPARE(find(&reopened).value("link_uri"),item.value("link_uri"));QCOMPARE(find(&reopened).value("link_page"),item.value("link_page"));}
    }

void ReaderChecks::contentCornerCancelRejectsLateReleases_data() {
        QTest::addColumn<QString>("action");for(const auto &name:QStringList{"escape","zoom","scroll","mode","tab","reopen","gap","paper-change","minimum","link-tool","link-escape"})QTest::newRow(qPrintable(name))<<name;
    }

void ReaderChecks::contentCornerCancelRejectsLateReleases() {
        QFETCH(QString,action);QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("cancel-resize.pdf");const bool link=action.startsWith("link-");QVERIFY(QFile::copy(root+"/tests/fixtures/"+(link?QString("link-borders.pdf"):QString("text-page.pdf")),path));NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(!reader->loading() && reader->pageCount()==1 && !reader->pendingCommands());QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setSecondaryRow",Q_ARG(QVariant,"edit"),Q_ARG(QVariant,false)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVariantMap title;for(const auto &v:reader->data().value("content_objects").toMap().value("items").toList())if((link && v.toMap().value("kind")=="link") || (!link && v.toMap().value("text").toString().contains("LyraReader fixture"))){title=v.toMap();break;}QVERIFY(!title.isEmpty());auto *editor=window->findChild<QObject *>("contentEditing");QVERIFY(editor);if(link)QVERIFY(QMetaObject::invokeMethod(editor,"arm",Q_ARG(QVariant,"link")));QVERIFY(QMetaObject::invokeMethod(editor,"select",Q_ARG(QVariant,title),Q_ARG(QVariant,0)));QVERIFY(settleReaderViewport(window));auto *page=qobject_cast<PageItem *>(visualItem(window->contentItem(),"pdfPage0"));QVERIFY(page);if(action=="gap" || action=="paper-change")QVERIFY(page->configurePaper(reader->pages().first().toMap().value("height").toDouble(),action=="gap"?160:20,100));auto *grip=visualItem(window->contentItem(),"contentResizeHandle0");QVERIFY(grip && grip->isVisible());const auto start=grip->mapToScene(grip->boundingRect().center()).toPoint();QPoint end=start-QPoint(20,15);QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,start);QTest::mouseMove(window,end,20);const auto value=[](const QVariant &v){return v.metaType()==QMetaType::fromType<QJSValue>()?v.value<QJSValue>().toVariant():v;};QVERIFY(!value(editor->property("gesture")).toMap().isEmpty());
        if(action=="escape" || action=="link-escape")QTest::keyClick(window,Qt::Key_Escape);
        else if(action=="link-tool")QVERIFY(QMetaObject::invokeMethod(editor,"arm",Q_ARG(QVariant,"link")));
        else if(action=="zoom")QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"changeZoom",Q_ARG(QVariant,.8),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));
        else if(action=="scroll"){auto *list=window->findChild<QObject *>("pageList");QVERIFY(list);list->setProperty("contentY",list->property("contentY").toDouble()+10);}
        else if(action=="mode")QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setSecondaryRow",Q_ARG(QVariant,"annotate"),Q_ARG(QVariant,false)));
        else if(action=="tab")view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/multipage.pdf"));
        else if(action=="reopen")reader->openFile(QUrl::fromLocalFile(path));
        else if(action=="paper-change")QVERIFY(page->configurePaper(reader->pages().first().toMap().value("height").toDouble(),20,20));
        else if(action=="gap")end=page->mapToScene(QPointF(100,210)*readerSurfaceForTest(window)->property("zoom").toDouble()).toPoint();
        else {const auto b=title.value("bounds").toMap();end=page->mapToScene(QPointF(b.value("x").toDouble()+b.value("width").toDouble()+50,b.value("y").toDouble()+b.value("height").toDouble()+50)*readerSurfaceForTest(window)->property("zoom").toDouble()).toPoint();QTest::mouseMove(window,end,20);const auto patch=value(editor->property("gesture")).toMap();const double minimum=2/readerSurfaceForTest(window)->property("zoom").toDouble();QVERIFY(qAbs(patch.value("width").toDouble()-minimum)<.001);QVERIFY(qAbs(patch.value("height").toDouble()-minimum)<.001);QTest::keyClick(window,Qt::Key_Escape);}
        QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,end);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QTest::qWait(80);QVERIFY(!reader->hasUnsavedChanges());QVERIFY(!reader->hasEditDrafts());QVERIFY(value(editor->property("gesture")).toMap().isEmpty());
    }

void ReaderChecks::contentGuideCacheRejectsDenseTargetsAndClearsOnNavigation() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("guide-cache.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setSecondaryRow",Q_ARG(QVariant,"edit"),Q_ARG(QVariant,false)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(settleReaderViewport(window));
        const auto model=reader->data().value("content_objects").toMap();QVariantMap moving;for(const auto &v:model.value("items").toList())if(v.toMap().value("text").toString().contains("LyraReader fixture")){moving=v.toMap();break;}QVERIFY(!moving.isEmpty());
        auto *editor=window->findChild<QObject *>("contentEditing");auto *guides=visualItem(window->contentItem(),"contentAlignmentGuides0");QVERIFY(editor && guides);QVERIFY(QMetaObject::invokeMethod(editor,"select",Q_ARG(QVariant,moving),Q_ARG(QVariant,0)));
        QVariantList dense;for(int i=0;i<4097;++i)dense.append(QVariantMap{{"id",QString::number(i)},{"bounds",QVariantMap{{"x",40},{"y",40},{"width",20},{"height",20}}}});
        QVariant prepared;QVERIFY(QMetaObject::invokeMethod(guides,"prepare",Q_RETURN_ARG(QVariant,prepared),Q_ARG(QVariant,dense)));QVERIFY(!prepared.toBool());QVERIFY(!guides->property("active").toBool());QVERIFY(readerSurfaceForTest(window)->property("operationStatus").toString().contains("dense"));QVERIFY(!reader->hasUnsavedChanges());
        QVERIFY(QMetaObject::invokeMethod(guides,"prepare",Q_RETURN_ARG(QVariant,prepared),Q_ARG(QVariant,model.value("items"))));QVERIFY(prepared.toBool());QVERIFY(guides->property("active").toBool());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"changeZoom",Q_ARG(QVariant,.8),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));QTRY_VERIFY(!guides->property("active").toBool());
        const auto value=[](const QVariant &v){return v.metaType()==QMetaType::fromType<QJSValue>()?v.value<QJSValue>().toVariant():v;};QVERIFY(value(guides->property("xTargets")).toList().isEmpty());QVERIFY(value(guides->property("yTargets")).toList().isEmpty());
        QVERIFY(!reader->hasUnsavedChanges());
    }

void ReaderChecks::contentObjectMoveRejectsStaleGesturesBeforeLateRelease_data() {
        QTest::addColumn<bool>("initialPaper");QTest::addColumn<QString>("action");QTest::newRow("existing-paper")<<true<<QString("paper");QTest::newRow("paper-inserted-during-drag")<<false<<QString("paper");
        for(const auto &action:QStringList{"escape","zoom","scroll","mode","tab","reopen"})QTest::newRow(qPrintable(action))<<false<<action;
    }

void ReaderChecks::contentObjectMoveRejectsStaleGesturesBeforeLateRelease() {
        QFETCH(bool,initialPaper);QFETCH(QString,action);QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("late-paper-drag.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setSecondaryRow",Q_ARG(QVariant,"edit"),Q_ARG(QVariant,false)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(settleReaderViewport(window));
        const auto model=reader->data().value("content_objects").toMap();QVariantMap moving;for(const auto &v:model.value("items").toList())if(v.toMap().value("text").toString().contains("LyraReader fixture")){moving=v.toMap();break;}QVERIFY(!moving.isEmpty());
        auto *editor=window->findChild<QObject *>("contentEditing");auto *page=qobject_cast<PageItem *>(visualItem(window->contentItem(),"pdfPage0"));auto *pointer=visualItem(window->contentItem(),"contentPointer0");auto *drag=window->findChild<ContentDragItem *>("contentDragPreview");QVERIFY(editor && page && pointer && drag);
        QVERIFY(QMetaObject::invokeMethod(editor,"select",Q_ARG(QVariant,moving),Q_ARG(QVariant,0)));const double height=reader->pages().first().toMap().value("height").toDouble();if(initialPaper)QVERIFY(page->configurePaper(height,20,80));
        const auto b=moving.value("bounds").toMap();const double zoom=readerSurfaceForTest(window)->property("zoom").toDouble();const QPointF centre(b.value("x").toDouble()+b.value("width").toDouble()/2,b.value("y").toDouble()+b.value("height").toDouble()/2+(initialPaper?80:0));const auto start=pointer->mapToScene(centre*zoom).toPoint(),end=start+QPoint(35,40);
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,start);QTest::mouseMove(window,end,30);QTRY_VERIFY(drag->active());
        const auto value=[](const QVariant &v){return v.metaType()==QMetaType::fromType<QJSValue>()?v.value<QJSValue>().toVariant():v;};QVERIFY(!value(editor->property("gesture")).toMap().isEmpty());
        if(action=="paper")QVERIFY(page->configurePaper(height,20,40));
        else if(action=="escape")QTest::keyClick(window,Qt::Key_Escape);
        else if(action=="zoom")QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"changeZoom",Q_ARG(QVariant,.8),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));
        else if(action=="scroll"){auto *list=window->findChild<QObject *>("pageList");list->setProperty("contentY",list->property("contentY").toDouble()+10);}
        else if(action=="mode")QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setSecondaryRow",Q_ARG(QVariant,"annotate"),Q_ARG(QVariant,false)));
        else if(action=="tab")view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/multipage.pdf"));
        else reader->openFile(QUrl::fromLocalFile(path));
        QTRY_VERIFY(value(editor->property("gesture")).toMap().isEmpty());QTRY_VERIFY(!drag->active());
        QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,end);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QTRY_VERIFY(!reader->loading());QTest::qWait(80);QVERIFY(!reader->hasUnsavedChanges());QVERIFY(!reader->hasEditDrafts());QVERIFY(window->findChild<QObject *>("pageList")->property("interactive").toBool());
    }

void ReaderChecks::contentDragAlignmentGuidesSnapAndKeepOneSharedUndo_data() {
        QTest::addColumn<double>("zoom");QTest::addColumn<bool>("freeMove");QTest::addColumn<bool>("outside");QTest::addColumn<int>("rotation");QTest::addColumn<bool>("paper");
        QTest::newRow("snap-80")<<.8<<false<<false<<0<<false;
        QTest::newRow("snap-125")<<1.25<<false<<false<<0<<false;
        QTest::newRow("shift-free")<<1.0<<true<<false<<0<<false;
        QTest::newRow("shift-free-125")<<1.25<<true<<false<<0<<false;
        QTest::newRow("outside-four-pixels-125")<<1.25<<false<<true<<0<<false;
        QTest::newRow("outside-four-pixels")<<1.0<<false<<true<<0<<false;
        for(int r=1;r<4;++r)QTest::newRow(qPrintable(QString("rotation-%1").arg(r*90)))<<1.0<<false<<false<<r<<false;
        QTest::newRow("paper-gap")<<1.0<<false<<false<<0<<true;
    }

void ReaderChecks::contentDragAlignmentGuidesSnapAndKeepOneSharedUndo() {
        QFETCH(double,zoom);QFETCH(bool,freeMove);QFETCH(bool,outside);QFETCH(int,rotation);QFETCH(bool,paper);
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("alignment.pdf");
        {QPdfWriter pdf(path);pdf.setResolution(72);pdf.setPageSize(QPageSize(QSizeF(500,600),QPageSize::Point));pdf.setPageMargins(QMarginsF(0,0,0,0));QPainter p(&pdf);QVERIFY(p.isActive());p.setFont(QFont("DejaVu Sans",16));p.drawText(QPointF(80,150),"Move 111");p.drawText(QPointF(300,180),"Move 222");p.drawText(QPointF(80,360),"Move 333");QVERIFY(p.end());}
        QFile file(path);QVERIFY(file.open(QIODevice::ReadOnly));const auto original=file.readAll();file.close();
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;window->resize(1100,900);if(qEnvironmentVariableIsSet("LYRA_READER_DRAG_DARK_NARROW")){readerSurfaceForTest(window)->setProperty("appearance","dark");readerSurfaceForTest(window)->setProperty("paperAppearance","night");window->resize(900,850);}view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());
        if(rotation){reader->submit("page_stage",{{"operation",QVariantMap{{"Rotate",QVariantMap{{"pages",QVariantList{0}},{"quarter_turns",rotation}}}}}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));}
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setSecondaryRow",Q_ARG(QVariant,"edit"),Q_ARG(QVariant,false)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        readerSurfaceForTest(window)->setProperty("fitting",false);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"changeZoom",Q_ARG(QVariant,zoom),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));QVERIFY(settleReaderViewport(window));
        const auto model=reader->data().value("content_objects").toMap();QVariantMap moving,target,targetY;
        for(const auto &v:model.value("items").toList()){const auto item=v.toMap();if(item.value("text").toString().contains("1"))moving=item;if(item.value("text").toString().contains("2"))target=item;if(item.value("text").toString().contains("3"))targetY=item;}
        QVERIFY2(!moving.isEmpty() && !target.isEmpty() && !targetY.isEmpty(),qPrintable(QString::fromUtf8(QJsonDocument::fromVariant(model).toJson(QJsonDocument::Compact))));
        const auto rect=[](const QVariantMap &item){const auto b=item.value("bounds").toMap();return QRectF(b.value("x").toDouble(),b.value("y").toDouble(),b.value("width").toDouble(),b.value("height").toDouble());};
        const auto source=rect(moving);const QRectF destination(rect(target).x(),rect(targetY).y(),rect(target).width(),rect(targetY).height());auto *editor=window->findChild<QObject *>("contentEditing");QVERIFY(editor);
        QVERIFY(QMetaObject::invokeMethod(editor,"select",Q_ARG(QVariant,moving),Q_ARG(QVariant,0)));
        auto *pointer=visualItem(window->contentItem(),"contentPointer0");auto *guides=visualItem(window->contentItem(),"contentAlignmentGuides0");auto *drag=window->findChild<ContentDragItem *>("contentDragPreview");QVERIFY(pointer && guides && drag);
        const auto value=[](const QVariant &v){return v.metaType()==QMetaType::fromType<QJSValue>()?v.value<QJSValue>().toVariant():v;};
        auto *page=qobject_cast<PageItem *>(visualItem(window->contentItem(),"pdfPage0"));QVERIFY(page);if(paper)QVERIFY(page->configurePaper(600,20,80));
        if(zoom==1.25)window->findChild<QObject *>("pageList")->setProperty("contentY",1.25);
        QVERIFY(settleReaderViewport(window));
        const QPointF paperOffset(0,paper?80:0);
        const auto start=pointer->mapToScene((source.center()+paperOffset)*zoom).toPoint();const double near=outside?25:2;
        const auto end=pointer->mapToScene((source.center()+destination.topLeft()-source.topLeft()+paperOffset)*zoom+QPointF(near,near)).toPoint();
        const auto modifiers=freeMove?Qt::ShiftModifier:Qt::NoModifier;
        QTest::mousePress(window,Qt::LeftButton,modifiers,start);QTest::mouseMove(window,end,30);
        QVariant gestureCurrent;QMetaObject::invokeMethod(pointer,"currentGesture",Q_RETURN_ARG(QVariant,gestureCurrent));
        qInfo()<<"Alignment input"<<window->size()<<start<<end<<"zoom"<<readerSurfaceForTest(window)->property("zoom")<<"current"<<gestureCurrent<<"pressed"<<pointer->property("pressed")<<"began"<<pointer->property("began")<<"dragging"<<pointer->property("dragging")<<"gesture"<<value(editor->property("gesture"))<<"requests"<<drag->requests()<<"error"<<drag->error()<<"viewport"<<pointer->property("pressViewport")<<"scroll"<<pointer->property("pressScroll")<<"nowScroll"<<window->findChild<QObject *>("pageList")->property("contentY")<<"paper"<<pointer->property("pressPaperRevision")<<"revision"<<pointer->property("pressRevision")<<model.value("revision");
        QVERIFY(QRect(QPoint(0,0),window->size()).contains(start) && QRect(QPoint(0,0),window->size()).contains(end));
        QVERIFY2(drag->requests()>0,"A settled object press must survive the Flickable press adjustment");
        QVERIFY(!window->findChild<QObject *>("pageList")->property("interactive").toBool());
        QTRY_COMPARE_WITH_TIMEOUT(drag->status(),1,15000);QCOMPARE(drag->requests(),qulonglong(1));
        const auto patch=value(editor->property("gesture")).toMap();QVERIFY(!patch.isEmpty());
        const QPointF proposed=source.topLeft()+QPointF(end-start)/zoom,actual(patch.value("x").toDouble(),patch.value("y").toDouble());
        if(freeMove || outside)QVERIFY2(QLineF(actual,proposed).length()<.01,"Shift and out-of-range drags must remain free");
        else {
            double dx=1e9,dy=1e9;
            for(double a:{actual.x(),actual.x()+source.width()/2,actual.x()+source.width()})for(double b:{destination.left(),destination.center().x(),destination.right()})dx=qMin(dx,qAbs(a-b));
            for(double a:{actual.y(),actual.y()+source.height()/2,actual.y()+source.height()})for(double b:{destination.top(),destination.center().y(),destination.bottom()})dy=qMin(dy,qAbs(a-b));
            QVERIFY2(dx<.00001 && dy<.00001,"One vertical and horizontal object edge must align exactly");QVERIFY(qAbs(actual.x()-proposed.x())*zoom<4 && qAbs(actual.y()-proposed.y())*zoom<4);
        }
        const auto expected=actual;
        QCOMPARE(guides->property("hasGuides").toBool(),!freeMove && !outside);
        if(paper){QVariant pieces;QVERIFY(QMetaObject::invokeMethod(guides,"verticalSegments",Q_RETURN_ARG(QVariant,pieces)));const auto list=value(pieces).toList();QVERIFY(list.size()>=2);for(const auto &v:list){const auto segment=v.toMap();const double top=segment.value("y").toDouble(),bottom=top+segment.value("height").toDouble();QVERIFY(bottom<=20*zoom+.001 || top>=100*zoom-.001);}}
        const auto snapshot=qEnvironmentVariable("LYRA_READER_CHECK_SNAPSHOTS");if(!snapshot.isEmpty() && !freeMove && !outside){QTest::qWait(80);QVERIFY(window->grabWindow().save(snapshot+"/lyrareader-content-guides-"+QTest::currentDataTag()+"-"+QGuiApplication::platformName()+"-"+QString::number(int(window->rendererInterface()->graphicsApi()))+".png"));}
        for(int i=0;i<8;++i)QTest::mouseMove(window,end,10);QCOMPARE(drag->requests(),qulonglong(1));
        QVERIFY(file.open(QIODevice::ReadOnly));QCOMPARE(file.readAll(),original);file.close();
        QTest::mouseRelease(window,Qt::LeftButton,modifiers,end);QTRY_VERIFY_WITH_TIMEOUT(!reader->pendingCommands() && reader->hasUnsavedChanges(),15000);
        QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));QVERIFY(!guides->property("active").toBool());QVERIFY(window->findChild<QObject *>("pageList")->property("interactive").toBool());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"undo"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);reader->submit("content_objects",{{"page",0}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QCOMPARE(reader->data().value("content_objects").toMap().value("revision"),model.value("revision"));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"redo"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"saveDocument",Q_ARG(QVariant,false)));QTRY_VERIFY_WITH_TIMEOUT(!reader->pendingCommands() && !reader->hasUnsavedChanges(),15000);
        ReaderController reopened;reopened.openFile(QUrl::fromLocalFile(path));QTRY_VERIFY(!reopened.loading() && !reopened.pendingCommands());reopened.submit("content_objects",{{"page",0}});QTRY_COMPARE_WITH_TIMEOUT(reopened.pendingCommands(),0,10000);bool found=false;
        for(const auto &v:reopened.data().value("content_objects").toMap().value("items").toList()){const auto item=v.toMap();if(item.value("text").toString().contains("1")){QVERIFY(QLineF(rect(item).topLeft(),expected).length()<.1);found=true;}}QVERIFY2(found,qPrintable(QString::fromUtf8(QJsonDocument::fromVariant(reopened.data().value("content_objects")).toJson(QJsonDocument::Compact))));
    }

void ReaderChecks::objectDragRendersPixelsOnceAndKeepsTheSharedTransform() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/drag.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));QFile file(path);QVERIFY(file.open(QIODevice::ReadOnly));const auto original=file.readAll();file.close();
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;readerSurfaceForTest(window)->setProperty("paperAppearance","original");readerSurfaceForTest(window)->setProperty("appearance",qEnvironmentVariableIsSet("LYRA_READER_DRAG_DARK_NARROW") ? "dark" : "light");if(qEnvironmentVariableIsSet("LYRA_READER_DRAG_DARK_NARROW"))window->resize(700,600);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());QVERIFY(settleReaderViewport(window));readerSurfaceForTest(window)->setProperty("fitting",false);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"changeZoom",Q_ARG(QVariant,1.0),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setSecondaryRow",Q_ARG(QVariant,"edit"),Q_ARG(QVariant,false)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(settleReaderViewport(window));const auto model=reader->data().value("content_objects").toMap();QVariantMap title;for(const auto &v:model.value("items").toList())if(v.toMap().value("text").toString().contains("LyraReader fixture")){title=v.toMap();break;}QVERIFY(!title.isEmpty());auto *editor=window->findChild<QObject *>("contentEditing");QVERIFY(editor);QVERIFY(QMetaObject::invokeMethod(editor,"select",Q_ARG(QVariant,title),Q_ARG(QVariant,0)));auto *drag=window->findChild<ContentDragItem *>("contentDragPreview");auto *canvas=window->findChild<QQuickItem *>("documentCanvas");QVERIFY(drag && canvas);QCOMPARE(drag->parent(),canvas);
        auto *pointer=visualItem(window->contentItem(),"contentPointer0");QVERIFY(pointer);const auto b=title.value("bounds").toMap();const QRectF bounds(b.value("x").toDouble(),b.value("y").toDouble(),b.value("width").toDouble(),b.value("height").toDouble());const double viewZoom=readerSurfaceForTest(window)->property("zoom").toDouble();const auto start=pointer->mapToScene(bounds.center()*viewZoom).toPoint();const QPoint delta(0,qRound(300*viewZoom));const QPointF localDelta=QPointF(delta)/viewZoom;QTest::mousePress(window,Qt::LeftButton,Qt::ShiftModifier,start);QTest::mouseMove(window,start+delta,30);QVariant current;QMetaObject::invokeMethod(pointer,"currentGesture",Q_RETURN_ARG(QVariant,current));qInfo()<<"Drag input diagnostics"<<QVariantMap{{"gestureCurrent",current},{"began",pointer->property("began")},{"pressed",pointer->property("pressed")},{"dragging",pointer->property("dragging")},{"pressZoom",pointer->property("pressZoom")},{"zoom",readerSurfaceForTest(window)->property("zoom")},{"pressScroll",pointer->property("pressScroll")},{"pressViewport",pointer->property("pressViewport")},{"active",drag->active()},{"requests",drag->requests()},{"status",drag->status()},{"error",drag->error()}};QTRY_COMPARE_WITH_TIMEOUT(drag->status(),1,15000);QVERIFY(drag->active());QVERIFY(drag->residentBytes()>0 && drag->residentBytes()<=RenderBudget::maximumJobBytes);const auto requests=drag->requests();QCOMPARE(requests,qulonglong(1));QVERIFY(QLineF(drag->offset(),localDelta).length()<1.0/viewZoom);QVERIFY(!readerSurfaceForTest(window)->property("editInspectorVisible").toBool());
        const auto ink=[&](const QRectF &local){const auto image=window->grabWindow();if(image.isNull())return -1;const auto at=pointer->mapRectToScene(QRectF(local.topLeft()*viewZoom,local.size()*viewZoom));const double scale=double(image.width())/window->width();const QRect pixels(qFloor(at.x()*scale),qFloor(at.y()*scale),qCeil(at.width()*scale),qCeil(at.height()*scale));int n=0;for(int y=qMax(0,pixels.top());y<=qMin(image.height()-1,pixels.bottom());++y)for(int x=qMax(0,pixels.left());x<=qMin(image.width()-1,pixels.right());++x){const auto c=image.pixelColor(x,y);if(c.red()<90 && c.green()<90 && c.blue()<90)++n;}return n;};
        QTRY_VERIFY_WITH_TIMEOUT(ink(bounds.adjusted(1,1,-1,-1))<5,10000);QTRY_VERIFY_WITH_TIMEOUT(ink(bounds.translated(localDelta))>40,10000);const auto shot=window->grabWindow();const double pixelScale=double(shot.width())/window->width()*viewZoom;QVERIFY2(ink(bounds.translated(localDelta))<bounds.width()*bounds.height()*pixelScale*pixelScale*.8,"Transparent object pixels must not become a solid black rectangle");
        const auto snapshot=qEnvironmentVariable("LYRA_READER_DRAG_SNAPSHOT");if(!snapshot.isEmpty())QVERIFY(window->grabWindow().save(snapshot));
        for(int i=1;i<=12;++i)QTest::mouseMove(window,start+delta+QPoint(i,0),10);QVERIFY2(pointer->property("pressed").toBool(),"The page Flickable must not steal an active object gesture");QCOMPARE(drag->requests(),requests);QMetaObject::invokeMethod(pointer,"currentGesture",Q_RETURN_ARG(QVariant,current));qInfo()<<"Drag release diagnostics"<<current<<"pressed"<<pointer->property("pressed")<<"scroll"<<window->findChild<QObject *>("pageList")->property("contentY")<<"active"<<drag->active();QTest::mouseRelease(window,Qt::LeftButton,Qt::ShiftModifier,start+delta+QPoint(12,0));qInfo()<<"Released drag"<<"active"<<drag->active()<<"pending"<<reader->pendingCommands()<<"error"<<reader->error();QTRY_VERIFY_WITH_TIMEOUT(!reader->pendingCommands() && reader->hasUnsavedChanges(),15000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));QTRY_VERIFY_WITH_TIMEOUT(!drag->active() && drag->residentBytes()==0,15000);
        reader->submit("content_objects",{{"page",0}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVariantMap moved;for(const auto &v:reader->data().value("content_objects").toMap().value("items").toList())if(v.toMap().value("text").toString().contains("LyraReader fixture")){moved=v.toMap();break;}QVERIFY(!moved.isEmpty());const auto mb=moved.value("bounds").toMap();QVERIFY(qAbs(mb.value("x").toDouble()-bounds.x()-12/viewZoom)<.1);QVERIFY(qAbs(mb.value("y").toDouble()-bounds.y()-localDelta.y())<.1);QVERIFY(file.open(QIODevice::ReadOnly));QCOMPARE(file.readAll(),original);file.close();
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"undo"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);reader->submit("content_objects",{{"page",0}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QCOMPARE(reader->data().value("content_objects").toMap().value("revision"),model.value("revision"));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"redo"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"saveDocument",Q_ARG(QVariant,false)));QTRY_VERIFY_WITH_TIMEOUT(!reader->pendingCommands() && !reader->hasUnsavedChanges(),15000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));
        ReaderController reopened;reopened.openFile(QUrl::fromLocalFile(path));QTRY_VERIFY(!reopened.loading() && reopened.pageCount()==1 && !reopened.pendingCommands());reopened.submit("content_objects",{{"page",0}});QTRY_COMPARE_WITH_TIMEOUT(reopened.pendingCommands(),0,10000);bool saved=false;for(const auto &v:reopened.data().value("content_objects").toMap().value("items").toList()){const auto item=v.toMap();if(item.value("text").toString().contains("LyraReader fixture")){const auto r=item.value("bounds").toMap();QVERIFY(qAbs(r.value("x").toDouble()-mb.value("x").toDouble())<.1);QVERIFY(qAbs(r.value("y").toDouble()-mb.value("y").toDouble())<.1);saved=true;}}QVERIFY(saved);
    }

void ReaderChecks::objectDragCancelsOnNavigationModeReaderAndLateResults_data() {
        QTest::addColumn<QString>("action");for(const auto &name:QStringList{"escape","zoom","scroll","resize","hide","mode","tab","reopen","close","late"})QTest::newRow(qPrintable(name))<<name;
    }

void ReaderChecks::objectDragCancelsOnNavigationModeReaderAndLateResults() {
        QFETCH(QString,action);QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/cancel-drag.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));QFile file(path);QVERIFY(file.open(QIODevice::ReadOnly));const auto original=file.readAll();file.close();NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());QVERIFY(settleReaderViewport(window));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setSecondaryRow",Q_ARG(QVariant,"edit"),Q_ARG(QVariant,false)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);const auto model=reader->data().value("content_objects").toMap();QVariantMap title;for(const auto &v:model.value("items").toList())if(v.toMap().value("text").toString().contains("LyraReader fixture")){title=v.toMap();break;}QVERIFY(!title.isEmpty());auto *drag=window->findChild<ContentDragItem *>("contentDragPreview");QVERIFY(drag);const auto b=title.value("bounds").toMap();drag->prepare(0,title.value("id").toString(),model.value("revision").toString(),QRectF(b.value("x").toDouble(),b.value("y").toDouble(),b.value("width").toDouble(),b.value("height").toDouble()));QVERIFY(drag->active());
        if(action!="late")QTRY_COMPARE_WITH_TIMEOUT(drag->status(),1,15000);
        if(action=="escape"){auto *pointer=visualItem(window->contentItem(),"contentPointer0");auto *editor=window->findChild<QObject *>("contentEditing");QVERIFY(pointer && editor);QVERIFY(QMetaObject::invokeMethod(editor,"select",Q_ARG(QVariant,title),Q_ARG(QVariant,0)));const auto start=pointer->mapToScene(QPointF(b.value("x").toDouble()+b.value("width").toDouble()/2,b.value("y").toDouble()+b.value("height").toDouble()/2)*readerSurfaceForTest(window)->property("zoom").toDouble()).toPoint();QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,start);QTest::mouseMove(window,start+QPoint(0,15),20);QTRY_VERIFY(drag->active());QTest::keyClick(window,Qt::Key_Escape);QTest::mouseMove(window,start+QPoint(0,25),20);QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,start+QPoint(0,25));}
        else if(action=="zoom")QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"changeZoom",Q_ARG(QVariant,.8),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));
        else if(action=="scroll"){auto *list=window->findChild<QObject *>("pageList");QVERIFY(list);list->setProperty("contentY",list->property("contentY").toDouble()+10);}
        else if(action=="resize")window->resize(window->width()-50,window->height()-30);
        else if(action=="hide")window->hide();
        else if(action=="mode")QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setSecondaryRow",Q_ARG(QVariant,"annotate"),Q_ARG(QVariant,false)));
        else if(action=="tab")view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/multipage.pdf"));
        else if(action=="reopen")reader->openFile(QUrl::fromLocalFile(path));
        else if(action=="close")window->close();
        else drag->cancel();
        QTRY_VERIFY_WITH_TIMEOUT(!drag->active() && drag->residentBytes()==0,10000);QTest::qWait(80);QVERIFY(!drag->active() && drag->residentBytes()==0);QVERIFY(!reader->hasUnsavedChanges());QVERIFY(file.open(QIODevice::ReadOnly));QCOMPARE(file.readAll(),original);
    }

void ReaderChecks::failedObjectMoveReleasesItsPreviewWithoutChangingThePdf() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/failed-drag.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());QVERIFY(settleReaderViewport(window));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setSecondaryRow",Q_ARG(QVariant,"edit"),Q_ARG(QVariant,false)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);const auto model=reader->data().value("content_objects").toMap();QVariantMap title;for(const auto &v:model.value("items").toList())if(v.toMap().value("text").toString().contains("LyraReader fixture")){title=v.toMap();break;}QVERIFY(!title.isEmpty());auto *drag=window->findChild<ContentDragItem *>("contentDragPreview");QVERIFY(drag);const auto b=title.value("bounds").toMap();drag->prepare(0,title.value("id").toString(),model.value("revision").toString(),QRectF(b.value("x").toDouble(),b.value("y").toDouble(),b.value("width").toDouble(),b.value("height").toDouble()));QTRY_COMPARE_WITH_TIMEOUT(drag->status(),1,15000);drag->hold(reader->submit("content_stage",{{"page",0},{"command",QVariantMap{{"Delete",QVariantMap{{"revision",model.value("revision")},{"target","missing-drag-target"}}}}}}));QTRY_VERIFY_WITH_TIMEOUT(!reader->pendingCommands() && !reader->error().isEmpty(),10000);QTRY_VERIFY(!drag->active() && drag->residentBytes()==0);QVERIFY(!reader->hasUnsavedChanges());
    }

void ReaderChecks::objectDragPublishesBothTexturesOrKeepsTheOriginalPage() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/budget-drag.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;readerSurfaceForTest(window)->setProperty("paperAppearance","original");view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(!reader->loading() && reader->pageCount()==1 && !reader->pendingCommands());QVERIFY(settleReaderViewport(window));readerSurfaceForTest(window)->setProperty("fitting",false);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"changeZoom",Q_ARG(QVariant,1.0),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setSecondaryRow",Q_ARG(QVariant,"edit"),Q_ARG(QVariant,false)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(settleReaderViewport(window));const auto model=reader->data().value("content_objects").toMap();QVariantMap title;for(const auto &v:model.value("items").toList())if(v.toMap().value("text").toString().contains("LyraReader fixture")){title=v.toMap();break;}QVERIFY(!title.isEmpty());const auto b=title.value("bounds").toMap();const QRectF bounds(b.value("x").toDouble(),b.value("y").toDouble(),b.value("width").toDouble(),b.value("height").toDouble());auto *drag=window->findChild<ContentDragItem *>("contentDragPreview");auto *pointer=visualItem(window->contentItem(),"contentPointer0");QVERIFY(drag && pointer);const auto ink=[&](const QRectF &r){const auto image=window->grabWindow();if(image.isNull())return -1;const auto z=readerSurfaceForTest(window)->property("zoom").toDouble();const auto at=pointer->mapRectToScene(QRectF(r.topLeft()*z,r.size()*z));const double dpr=double(image.width())/window->width();const QRect px(qFloor(at.x()*dpr),qFloor(at.y()*dpr),qCeil(at.width()*dpr),qCeil(at.height()*dpr));int count=0;for(int y=qMax(0,px.top());y<=qMin(image.height()-1,px.bottom());++y)for(int x=qMax(0,px.left());x<=qMin(image.width()-1,px.right());++x){const auto c=image.pixelColor(x,y);if(c.red()<90 && c.green()<90 && c.blue()<90)++count;}return count;};QTRY_VERIFY(ink(bounds)>40);
        const auto region=bounds.adjusted(-2,-2,2,2);const auto one=qint64(std::ceil(region.width()*drag->zoom()*window->devicePixelRatio()))*qint64(std::ceil(region.height()*drag->zoom()*window->devicePixelRatio()))*4;const auto before=RenderBudget::statistics();auto block=RenderBudget::reserve(RenderBudget::Kind::Texture,RenderBudget::textureLimit-before.value("textureBytes").toLongLong()-one);QVERIFY(block);drag->prepare(0,title.value("id").toString(),model.value("revision").toString(),bounds);drag->setOffset(QPointF(0,300));QTRY_COMPARE_WITH_TIMEOUT(drag->status(),1,15000);QTRY_VERIFY_WITH_TIMEOUT(RenderBudget::statistics().value("textureDenied").toLongLong()>before.value("textureDenied").toLongLong(),10000);QVERIFY(ink(bounds)>40);const auto requests=drag->requests();block.reset();QTRY_VERIFY_WITH_TIMEOUT(ink(bounds.adjusted(1,1,-1,-1))<5,10000);qInfo()<<"Drag texture diagnostics"<<QVariantMap{{"active",drag->active()},{"status",drag->status()},{"residentBytes",drag->residentBytes()},{"offset",drag->offset()},{"zoom",drag->zoom()},{"requests",drag->requests()},{"error",drag->error()},{"budget",RenderBudget::statistics()}};QTRY_VERIFY_WITH_TIMEOUT(ink(bounds.translated(0,300))>40,10000);QCOMPARE(drag->requests(),requests);drag->cancel();QTRY_COMPARE(drag->residentBytes(),qint64(0));QVERIFY(!reader->hasUnsavedChanges());
    }

void ReaderChecks::objectDragBridgeKeepsRotatedWorkingRevisionsAfterUndo() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/working-drag.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));ReaderController reader;reader.openFile(QUrl::fromLocalFile(path));QTRY_VERIFY(!reader.loading() && reader.pageCount()==1 && !reader.pendingCommands());
        for(int turn=0;turn<4;++turn){if(turn){reader.submit("page_stage",{{"operation",QVariantMap{{"Rotate",QVariantMap{{"pages",QVariantList{0}},{"quarter_turns",turn}}}}}});QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);QVERIFY2(reader.error().isEmpty(),qPrintable(reader.error()));}reader.submit("content_objects",{{"page",0}});QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);const auto model=reader.data().value("content_objects").toMap();QVariantMap title;for(const auto &v:model.value("items").toList())if(v.toMap().value("text").toString().contains("LyraReader fixture")){title=v.toMap();break;}QVERIFY(!title.isEmpty());const auto b=title.value("bounds").toMap();const QRectF region(b.value("x").toDouble(),b.value("y").toDouble(),b.value("width").toDouble(),b.value("height").toDouble());auto source=reader.renderSource();QVERIFY(source);if(turn){reader.submit("page_undo");QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);QVERIFY(!reader.hasUnsavedChanges());}QString error;const auto pair=source->dragPreview(0,title.value("id").toString(),model.value("revision").toString(),region,1.25,&error);QVERIFY2(error.isEmpty(),qPrintable(error));QVERIFY(!pair.background.isNull() && !pair.foreground.isNull());int ink=0;for(int y=0;y<pair.foreground.height();++y)for(int x=0;x<pair.foreground.width();++x)if(pair.foreground.pixelColor(x,y).alpha()>100)++ink;QVERIFY2(ink>20,qPrintable(QString("rotation %1 lost its object").arg(turn)));}
    }

void ReaderChecks::objectDragBridgeUsesPinnedBytesAcrossAtomicReplacement() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/frozen-drag.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));ReaderController reader;reader.openFile(QUrl::fromLocalFile(path));QTRY_VERIFY(reader.pageCount()==1 && !reader.loading() && !reader.pendingCommands());reader.submit("content_objects",{{"page",0}});QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);const auto model=reader.data().value("content_objects").toMap();QVariantMap title;for(const auto &v:model.value("items").toList())if(v.toMap().value("text").toString().contains("LyraReader fixture")){title=v.toMap();break;}QVERIFY(!title.isEmpty());const auto source=reader.renderSource();QVERIFY(source);const auto b=title.value("bounds").toMap();const QRectF box(b.value("x").toDouble(),b.value("y").toDouble(),b.value("width").toDouble(),b.value("height").toDouble());
        QFile replacement(root+"/tests/fixtures/form-text-pages.pdf");QVERIFY(replacement.open(QIODevice::ReadOnly));QSaveFile swap(path);QVERIFY(swap.open(QIODevice::WriteOnly));const auto bytes=replacement.readAll();QCOMPARE(swap.write(bytes),qint64(bytes.size()));QVERIFY(swap.commit());
        QString error;const auto pair=source->dragPreview(0,title.value("id").toString(),model.value("revision").toString(),box,2,&error);QVERIFY2(error.isEmpty(),qPrintable(error));QVERIFY(!pair.background.isNull() && !pair.foreground.isNull());QCOMPARE(pair.background.size(),pair.foreground.size());int opaque=0,transparent=0;for(int y=0;y<pair.foreground.height();++y)for(int x=0;x<pair.foreground.width();++x){const auto alpha=pair.foreground.pixelColor(x,y).alpha();if(alpha==0)++transparent;else++opaque;}QVERIFY(opaque>20 && transparent>20);
        const auto rejected=source->dragPreview(0,title.value("id").toString(),QString(64,'0'),box,2,&error);QVERIFY(rejected.background.isNull() && !error.isEmpty());
    }

void ReaderChecks::selectedTextWaitsForACaretAndOnlySelectOffersHover() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/content-hover.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;if(qEnvironmentVariableIsSet("LYRA_READER_EDIT_PANELS_DARK_NARROW")){readerSurfaceForTest(window)->setProperty("appearance","dark");window->resize(700,600);}view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());QVERIFY(settleReaderViewport(window));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setSecondaryRow",Q_ARG(QVariant,"edit"),Q_ARG(QVariant,false)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        const auto snapshot=reader->data().value("content_objects").toMap();QVariantMap text;for(const auto &v:snapshot.value("items").toList()){const auto item=v.toMap();if(text.isEmpty() && item.value("kind")=="text" && item.value("can_edit_text").toBool())text=item;}QVERIFY(!text.isEmpty());
        auto *editor=window->findChild<QObject *>("contentEditing");auto *canvas=window->findChild<QQuickItem *>("documentCanvas");QVERIFY(editor && canvas);const double originalWidth=canvas->width();
        QVERIFY(QMetaObject::invokeMethod(editor,"select",Q_ARG(QVariant,text),Q_ARG(QVariant,0)));QVERIFY(!readerSurfaceForTest(window)->property("editInspectorVisible").toBool());QTest::qWait(40);QCOMPARE(canvas->width(),originalWidth);
        auto *pointer=visualItem(window->contentItem(),"contentPointer0"),*layer=visualItem(window->contentItem(),"contentPageLayer0"),*hover=visualItem(window->contentItem(),"contentHoverFrame0");QVERIFY(pointer && layer && hover);
        const auto map=[](const QVariant &v){return v.metaType()==QMetaType::fromType<QJSValue>() ? v.value<QJSValue>().toVariant().toMap() : v.toMap();};
        const auto bounds=text.value("bounds").toMap();const auto point=pointer->mapToScene(QPointF(bounds.value("x").toDouble()+bounds.value("width").toDouble()/2,bounds.value("y").toDouble()+bounds.value("height").toDouble()/2)*readerSurfaceForTest(window)->property("zoom").toDouble()).toPoint();
        editor->setProperty("selected",QVariant::fromValue(static_cast<QObject *>(nullptr)));QSignalSpy commands(reader,&ReaderController::commandFinished);QTest::mouseMove(window,point+QPoint(1,0),20);QTest::mouseMove(window,point,20);QTRY_COMPARE(map(layer->property("hovered")).value("id"),text.value("id"));QVERIFY(hover->isVisible());const auto snapshotPrefix=qEnvironmentVariable("LYRA_READER_EDIT_PANELS_SNAPSHOT");if(!snapshotPrefix.isEmpty())QVERIFY(window->grabWindow().save(snapshotPrefix+"-hover.png"));for(const auto &row:commands)QVERIFY(row[1].toString()!="content_objects" && row[1].toString()!="content_drag_preview");
        QVERIFY(QMetaObject::invokeMethod(editor,"arm",Q_ARG(QVariant,"image")));QVERIFY(!pointer->property("hoverEnabled").toBool());QVERIFY(map(layer->property("hovered")).isEmpty());QVERIFY(!hover->isVisible());QTest::mouseMove(window,point+QPoint(3,0),20);QVERIFY(map(layer->property("hovered")).isEmpty());
        QVERIFY(QMetaObject::invokeMethod(editor,"arm",Q_ARG(QVariant,"image")));QVERIFY(QMetaObject::invokeMethod(editor,"select",Q_ARG(QVariant,text),Q_ARG(QVariant,0)));pointer->forceActiveFocus();QTest::keyClick(window,Qt::Key_Return);QTRY_VERIFY(editor->property("inlineEditing").toBool());QTRY_VERIFY(readerSurfaceForTest(window)->property("editInspectorVisible").toBool());QVERIFY(reader->hasEditDrafts());if(!snapshotPrefix.isEmpty())QVERIFY(window->grabWindow().save(snapshotPrefix+"-caret.png"));
        // A preserved draft still owns its recovery controls after the inline caret leaves.
        editor->setProperty("inlineEditing",false);QVERIFY(readerSurfaceForTest(window)->property("editInspectorVisible").toBool());QVERIFY(QMetaObject::invokeMethod(editor,"discard"));QTRY_VERIFY(!reader->hasEditDrafts());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setSecondaryRow",Q_ARG(QVariant,"annotate"),Q_ARG(QVariant,false)));QVERIFY(!readerSurfaceForTest(window)->property("editInspectorVisible").toBool());QVERIFY(map(layer->property("hovered")).isEmpty());QVERIFY(!reader->hasUnsavedChanges());
        const auto next=scratch.path()+"/graphic.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/form-text-pages.pdf",next));view.workspace.openFile(QUrl::fromLocalFile(next));reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==2 && !reader->loading() && !reader->pendingCommands());QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setSecondaryRow",Q_ARG(QVariant,"edit"),Q_ARG(QVariant,false)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVariantMap graphic;for(const auto &v:reader->data().value("content_objects").toMap().value("items").toList())if(v.toMap().value("kind")=="graphic"){graphic=v.toMap();break;}QVERIFY(!graphic.isEmpty());QVERIFY(QMetaObject::invokeMethod(editor,"select",Q_ARG(QVariant,graphic),Q_ARG(QVariant,0)));QVERIFY(readerSurfaceForTest(window)->property("editInspectorVisible").toBool());auto *graphicHandle=visualItem(window->contentItem(),"contentResizeHandle0");QVERIFY(graphicHandle && graphicHandle->isVisible());QVERIFY(!reader->hasUnsavedChanges());
    }

void ReaderChecks::textGeometryKeepsTheInspectorClosedUntilARecoverableFailure() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/content-move-error.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));QFile file(path);QVERIFY(file.open(QIODevice::ReadOnly));const auto original=file.readAll();file.close();
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;if(qEnvironmentVariableIsSet("LYRA_READER_EDIT_PANELS_DARK_NARROW")){readerSurfaceForTest(window)->setProperty("appearance","dark");window->resize(700,600);}view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());QVERIFY(settleReaderViewport(window));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setSecondaryRow",Q_ARG(QVariant,"edit"),Q_ARG(QVariant,false)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVariantMap text;for(const auto &v:reader->data().value("content_objects").toMap().value("items").toList())if(v.toMap().value("kind")=="text"){text=v.toMap();break;}QVERIFY(!text.isEmpty());auto *editor=window->findChild<QObject *>("contentEditing");QVERIFY(editor);QVERIFY(QMetaObject::invokeMethod(editor,"select",Q_ARG(QVariant,text),Q_ARG(QVariant,0)));
        auto stale=text;stale["id"]="missing-object-for-recovery-check";auto bounds=text.value("bounds").toMap();bounds["x"]=bounds.value("x").toDouble()+8;QVERIFY(QMetaObject::invokeMethod(editor,"applyGeometry",Q_ARG(QVariant,stale),Q_ARG(QVariant,bounds)));QVERIFY(reader->hasEditDrafts());QVERIFY(!readerSurfaceForTest(window)->property("editInspectorVisible").toBool());
        QTRY_VERIFY_WITH_TIMEOUT(!reader->error().isEmpty() && !reader->pendingCommands(),10000);QVERIFY(readerSurfaceForTest(window)->property("editInspectorVisible").toBool());QVERIFY(reader->hasEditDrafts());QVERIFY(reader->editDrafts().value("content").toMap().contains("error"));QVERIFY(readerSurfaceForTest(window)->property("operationStatus").toString().contains("Your draft is preserved"));QVERIFY(QMetaObject::invokeMethod(editor,"discard"));reader->dismissError();QVERIFY(!reader->hasEditDrafts() && !reader->hasUnsavedChanges());QVERIFY(file.open(QIODevice::ReadOnly));QCOMPARE(file.readAll(),original);
    }

void ReaderChecks::everyLyraRowExitClosesItsDrawerAndRetainsTheWorkspace() {
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;if(qEnvironmentVariableIsSet("LYRA_READER_EDIT_PANELS_DARK_NARROW")){readerSurfaceForTest(window)->setProperty("appearance","dark");window->resize(700,600);}view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());QVERIFY(settleReaderViewport(window));reader->setAiInput("question","Synthetic retained draft");reader->setAiInput("view","translation");
        for(const auto &row:QStringList{"","annotate","edit","fill","export"}) {
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setSecondaryRow",Q_ARG(QVariant,"lyra"),Q_ARG(QVariant,false)));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showAiPanelMode",Q_ARG(QVariant,true),Q_ARG(QVariant,"notes")));QVERIFY(readerSurfaceForTest(window)->property("aiPanelVisible").toBool());
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setSecondaryRow",Q_ARG(QVariant,row),Q_ARG(QVariant,false)));QVERIFY2(!readerSurfaceForTest(window)->property("aiPanelVisible").toBool(),qPrintable(row));QCOMPARE(readerSurfaceForTest(window)->property("aiPanelMode").toString(),QString("notes"));QCOMPARE(reader->aiState().value("input").toMap().value("question").toString(),QString("Synthetic retained draft"));QCOMPARE(reader->aiState().value("input").toMap().value("view").toString(),QString("translation"));
        }
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setSecondaryRow",Q_ARG(QVariant,"lyra"),Q_ARG(QVariant,false)));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showAiPanelMode",Q_ARG(QVariant,true),Q_ARG(QVariant,"notes")));QVERIFY(readerSurfaceForTest(window)->setProperty("secondaryRow",QString("export")));QVERIFY(!readerSurfaceForTest(window)->property("aiPanelVisible").toBool());QCOMPARE(readerSurfaceForTest(window)->property("aiPanelMode").toString(),QString("notes"));QVERIFY(!reader->hasEditDrafts() && !reader->hasUnsavedChanges());
    }

void ReaderChecks::fiveSecondaryRowsAndNativeContentEditingUseTheSharedTransaction() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/content.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));QFile file(path);QVERIFY(file.open(QIODevice::ReadOnly));const auto original=file.readAll();file.close();
        WorkspaceController workspace;QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
        workspace.openFile(QUrl::fromLocalFile(path));auto *reader=workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        auto *rows=window->findChild<QQuickItem *>("secondaryTools");QVERIFY(rows);
        auto *area=visualItem(window->contentItem(),"readingArea");QVERIFY(area);
        auto *list=visualItem(area,"pageList");QVERIFY(list);
        QVERIFY(settleReaderViewport(window));
        const auto viewport=list->mapRectToScene(list->boundingRect());
        for(const auto &row:{"annotate","edit","fill","export","lyra"}) {
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setSecondaryRow",Q_ARG(QVariant,row),Q_ARG(QVariant,false)));QTRY_COMPARE(readerSurfaceForTest(window)->property("secondaryRow").toString(),QString(row));QTRY_VERIFY(rows->isVisible());QTRY_COMPARE(rows->height(),46.0);
            QCOMPARE(rows->mapRectToItem(area,rows->boundingRect()),QRectF(0,0,area->width(),46));
            QCOMPARE(list->mapRectToScene(list->boundingRect()),viewport);
            for(const auto &name:{"editTextTool","fillTooldate","exportCommandsaveAs","lyraRegionTool","lyraWorkspacesummary"}) {
                auto *button=visualItem(rows,name);QVERIFY(button);
                if(button->isVisible() && button->width()>34)
                    QTRY_VERIFY(button->property("implicitContentWidth").toDouble()<=button->property("availableWidth").toDouble());
            }
            int visible=0;for(const auto &name:{"annotationToolRow","editToolRow","fillSignToolRow","exportToolRow","lyraToolRow"}){auto *item=rows->findChild<QQuickItem *>(name);QVERIFY(item);if(item->isVisible())++visible;}QCOMPARE(visible,1);
            if(qEnvironmentVariableIsSet("LYRA_READER_QT_UI_CAPTURE")) {const auto directory=qEnvironmentVariable("LYRA_READER_QT_UI_CAPTURE");QVERIFY(QDir().mkpath(directory));QTest::qWait(80);const auto image=window->grabWindow();QVERIFY(!image.isNull());QVERIFY(image.save(directory+"/row-"+row+".png"));}
        }
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setSecondaryRow",Q_ARG(QVariant,"edit"),Q_ARG(QVariant,false)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(!readerSurfaceForTest(window)->property("editInspectorVisible").toBool());auto *editor=window->findChild<QObject *>("contentEditing");QVERIFY(editor);
        QVERIFY(QMetaObject::invokeMethod(editor,"arm",Q_ARG(QVariant,"text")));QTRY_VERIFY(readerSurfaceForTest(window)->property("editInspectorVisible").toBool());
        const auto snapshot=reader->data().value("content_objects").toMap();QVERIFY(!snapshot.value("revision").toString().isEmpty());QVariantMap item;for(const auto &v:snapshot.value("items").toList()){const auto value=v.toMap();if(value.value("kind")=="text" && value.value("can_edit_text").toBool()){item=value;break;}}QVERIFY(!item.isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(visualItem(window->contentItem(),"pdfPage0") && visualItem(window->contentItem(),"pdfPage0")->property("texturesReady").toBool(),10000);
        auto *page=visualItem(window->contentItem(),"pdfPage0");const auto bounds=item.value("bounds").toMap();const auto zoom=readerSurfaceForTest(window)->property("zoom").toDouble();const auto point=page->mapToScene(QPointF((bounds.value("x").toDouble()+5)*zoom,(bounds.value("y").toDouble()+bounds.value("height").toDouble()/2)*zoom)).toPoint();
        QTest::mouseDClick(window,Qt::LeftButton,Qt::NoModifier,point);QTRY_VERIFY(editor->property("inlineEditing").toBool());auto *text=visualItem(window->contentItem(),"contentInlineText0");QVERIFY(text);QTRY_VERIFY(text->isVisible());QTRY_VERIFY(text->hasActiveFocus());if(qEnvironmentVariableIsSet("LYRA_READER_QT_UI_CAPTURE")){QTest::qWait(80);QVERIFY(window->grabWindow().save(qEnvironmentVariable("LYRA_READER_QT_UI_CAPTURE")+"/content-inline.png"));}QTest::keyClick(window,Qt::Key_A,Qt::ControlModifier);for(const auto ch:QByteArray("Linux edit"))QTest::keyClick(window,ch);QCOMPARE(text->property("text").toString(),QString("Linux edit"));QTest::keyClick(window,Qt::Key_Return,Qt::ControlModifier);
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);QTRY_VERIFY(!reader->hasEditDrafts());QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));QVERIFY(reader->hasUnsavedChanges());reader->requestText(0);QTRY_VERIFY2_WITH_TIMEOUT(reader->textPages().value("0").toMap().value("text").toString().contains("Linux edit"),qPrintable(reader->textPages().value("0").toMap().value("text").toString()),10000);
        QVERIFY(file.open(QIODevice::ReadOnly));QCOMPARE(file.readAll(),original);file.close();QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"undo"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);reader->requestText(0);QTRY_VERIFY_WITH_TIMEOUT(!reader->textPages().value("0").toMap().value("text").toString().contains("Linux edit"),10000);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"redo"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"saveDocument",Q_ARG(QVariant,false)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));QVERIFY(!reader->hasUnsavedChanges());
        ReaderController reopened;reopened.openFile(QUrl::fromLocalFile(path));QTRY_COMPARE_WITH_TIMEOUT(reopened.pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reopened.pendingCommands(),0,10000);reopened.requestText(0);QTRY_VERIFY_WITH_TIMEOUT(reopened.textPages().value("0").toMap().value("text").toString().contains("Linux edit"),10000);
    }

void ReaderChecks::reduceFileSizeSavesOnlyTheMeasuredCopy() {
    // Same two independent 800 x 600 RGB streams at 2 x 1.5 inches as the Mac checks.
    QByteArray pixels(800*600*3, Qt::Uninitialized);
    for (int i=0; i<pixels.size(); ++i) pixels[i]=char((i*37) ^ (i>>8));
    const QByteArray image="<< /Type /XObject /Subtype /Image /Width 800 /Height 600 /ColorSpace /DeviceRGB "
                           "/BitsPerComponent 8 /Length 1440000 >>\nstream\n"+pixels+"\nendstream";
    const QByteArray commands="q 144 0 0 108 0 0 cm /A Do Q q 144 0 0 108 144 0 cm /B Do Q";
    const QList<QByteArray> objects{
        "<< /Type /Catalog /Pages 2 0 R >>", "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
        "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 288 108] /Resources << /XObject << /A 5 0 R /B 6 0 R >> >> /Contents 4 0 R >>",
        "<< /Length "+QByteArray::number(commands.size())+" >>\nstream\n"+commands+"\nendstream",image,image};
    const auto pdf=contentFixture(objects);
    QTemporaryDir scratch;
    QVERIFY(scratch.isValid());
    QFile input(scratch.filePath("source.pdf"));
    QVERIFY(input.open(QIODevice::WriteOnly));
    QCOMPARE(input.write(pdf),pdf.size());
    input.close();
    NativeCorpus::Viewer view;
    QVERIFY(view.window);
    view.workspace.openFile(QUrl::fromLocalFile(input.fileName()));
    auto *reader=view.workspace.activeReader();
    QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),1,10000);
    QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
    auto *action=view.window->findChild<QObject *>("reduceFileSizeAction");
    auto *dialog=view.window->findChild<QObject *>("fileReductionDialog");
    QVERIFY(action && dialog && action->property("enabled").toBool());
    auto preview=[&]{return dialog->property("preview").toMap();};
    for(int choice:{1,2,3,0}) {
        QVERIFY(QMetaObject::invokeMethod(action,"trigger"));
        QTRY_VERIFY(dialog->property("visible").toBool());
        QCOMPARE(dialog->property("choice").toInt(),1);
        QTRY_VERIFY_WITH_TIMEOUT(dialog->property("smaller").toBool(),15000);
        const auto firstTicket=preview().value("ticket");
        if(choice!=1) {
            QVERIFY(QMetaObject::invokeMethod(dialog,"choose",Q_ARG(QVariant,choice)));
            QVERIFY(!dialog->property("smaller").toBool());
            QTRY_VERIFY_WITH_TIMEOUT(dialog->property("smaller").toBool(),15000);
            QVERIFY(preview().value("ticket")!=firstTicket);
        }
        const auto measured=preview();
        QCOMPARE(measured.value("original").toLongLong(),pdf.size());
        const auto copy=scratch.filePath(QString::number(choice)+".pdf");
        QVERIFY(QMetaObject::invokeMethod(dialog,"writeCopy",Q_ARG(QVariant,QUrl::fromLocalFile(copy))));
        QTRY_VERIFY_WITH_TIMEOUT(!dialog->property("visible").toBool(),15000);
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QFile output(copy);
        QVERIFY(output.open(QIODevice::ReadOnly));
        QCOMPARE(output.size(),measured.value("reduced").toLongLong());
        const auto bytes=output.readAll();
        QCOMPARE(bytes.contains("DCTDecode"),choice!=0);
        if(choice) {
            const auto widths=QList<int>{800,600,300,144};
            QVERIFY(bytes.contains("/Width "+QByteArray::number(widths.at(choice))));
        }
    }
    QVERIFY(QMetaObject::invokeMethod(action,"trigger"));
    QVERIFY(QMetaObject::invokeMethod(dialog,"reject"));
    QTest::qWait(150);
    QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
    QVERIFY(preview().isEmpty());
    QVERIFY(input.open(QIODevice::ReadOnly));
    QCOMPARE(input.readAll(),pdf);
    QVERIFY(!reader->hasUnsavedChanges());
}

void ReaderChecks::exportRowProvidesEightCommandsAndFreezesTheChosenDocument() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/export-source.pdf";
        QVERIFY(QFile::copy(root+"/tests/fixtures/flatten.pdf",path));QFile source(path);QVERIFY(source.open(QIODevice::ReadOnly));const auto original=source.readAll();source.close();
        NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"setSecondaryRow",Q_ARG(QVariant,"export"),Q_ARG(QVariant,false)));
        QTRY_VERIFY(reader->data().contains("document_info") && reader->data().contains("forms"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        auto *row=visualItem(view.window->contentItem(),"exportToolRow");QVERIFY(row);QCOMPARE(row->height(),46.0);
        const QStringList ids{"save","saveAs","annotated","flattened","filledForm","formValues","annotations","print"};
        for(int width:{1200,700}) {
            view.window->setWidth(width);QTest::qWait(80);double previous=-1;
            for(const auto &id:ids) {
                auto *button=visualItem(view.window->contentItem(),"exportCommand"+id);QVERIFY(button && button->isVisible());
                const auto frame=button->mapRectToItem(view.window->contentItem(),button->boundingRect());QVERIFY(frame.left()>previous);QVERIFY(frame.left()>=0 && frame.right()<=width+1);previous=frame.left();
                auto *accessible=QAccessible::queryAccessibleInterface(button);QVERIFY(accessible && !accessible->text(QAccessible::Name).isEmpty());
            }
            const auto capture=qEnvironmentVariable("LYRA_READER_EXPORT_SNAPSHOT");
            if(!capture.isEmpty())QVERIFY(view.window->grabWindow().save(capture+QString::number(width)+".png"));
        }
        auto *flatten=visualItem(view.window->contentItem(),"exportCommandflattened");QVERIFY(flatten && flatten->isEnabled());
        auto *notice=view.window->findChild<QObject *>("flattenExportNotice"),*save=view.window->findChild<QObject *>("documentSaveDialog");QVERIFY(notice && save);
        QVERIFY(QMetaObject::invokeMethod(flatten,"clicked"));QTRY_VERIFY(notice->property("visible").toBool());QVERIFY(QMetaObject::invokeMethod(notice,"reject"));QVERIFY(!save->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(flatten,"clicked"));QVERIFY(QMetaObject::invokeMethod(notice,"accept"));QTRY_VERIFY(save->property("visible").toBool());
        const auto copy=scratch.path()+"/flattened.pdf";QSignalSpy completed(reader,&ReaderController::commandFinished);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"exportTo",Q_ARG(QVariant,QUrl::fromLocalFile(copy))));QVERIFY(QMetaObject::invokeMethod(save,"reject"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));
        QVariantMap report;for(const auto &event:completed)if(event.at(1).toString()=="save_flattened_copy")report=event.at(2).toMap();QCOMPARE(report.value("flattened_annotations").toInt(),6);QVERIFY(QFileInfo::exists(copy));QVERIFY(readerSurfaceForTest(view.window)->property("operationStatus").toString().contains("Original unchanged"));
        reader->submit("mark_create",{{"entry",QVariantMap{{"kind","textBox"},{"version",1},{"page",0},{"rect",QVariantMap{{"x",20},{"y",20},{"width",100},{"height",30}}},{"fontSize",14},{"color","#000000ff"},{"note","Frozen export before"}}}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        const auto entry=reader->data().value("marks").toMap().value("annotations").toList().last().toMap();QVariant expected;
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"annotationExport",Q_RETURN_ARG(QVariant,expected),Q_ARG(QVariant,"csv")));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"performExportAction",Q_ARG(QVariant,"annotations")));QTRY_VERIFY(save->property("visible").toBool());QCOMPARE(save->property("nameFilters").toStringList().size(),2);
        reader->submit("mark_update",{{"id",entry.value("id")},{"patch",QVariantMap{{"note","Changed after preview"}}}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"setAnnotationExportFormat",Q_ARG(QVariant,1)));const auto csv=scratch.path()+"/annotations.csv";
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"exportTo",Q_ARG(QVariant,QUrl::fromLocalFile(csv))));QVERIFY(QMetaObject::invokeMethod(save,"reject"));QFile exported(csv);QVERIFY(exported.open(QIODevice::ReadOnly));QCOMPARE(exported.readAll(),expected.toString().toUtf8());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"chooseExport",Q_ARG(QVariant,"annotations")));QTRY_VERIFY(save->property("visible").toBool());
        reader->openFile(QUrl::fromLocalFile(path));QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && reader->pendingCommands()==0);const auto stale=scratch.path()+"/stale.pdf";
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"exportTo",Q_ARG(QVariant,QUrl::fromLocalFile(stale))));QVERIFY(!QFileInfo::exists(stale));QVERIFY(QMetaObject::invokeMethod(save,"reject"));
        QVERIFY(source.open(QIODevice::ReadOnly));QCOMPARE(source.readAll(),original);source.close();
        view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/xfa-refusal.pdf"));auto *xfa=view.workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(xfa->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(xfa->pendingCommands(),0,10000);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"setSecondaryRow",Q_ARG(QVariant,"export"),Q_ARG(QVariant,false)));QTRY_COMPARE_WITH_TIMEOUT(xfa->pendingCommands(),0,10000);
        for(const auto &id:{"save","saveAs","annotated","flattened","filledForm","formValues"})QVERIFY(!visualItem(view.window->contentItem(),QString("exportCommand")+id)->isEnabled());
        QVERIFY(visualItem(view.window->contentItem(),"exportCommandprint")->isEnabled());
    }

void ReaderChecks::formValuesActionSavesWithVerifiedBackupAndKeepsTheReaderUsable() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/form-values.pdf";
        QVERIFY(QFile::copy(root+"/tests/fixtures/form-fields.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),2,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"setSecondaryRow",Q_ARG(QVariant,"export"),Q_ARG(QVariant,false)));QTRY_VERIFY(reader->data().contains("forms"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVariantMap field;for(const auto &v:reader->data().value("forms").toMap().value("fields").toList())if(v.toMap().value("kind")=="text" && v.toMap().value("editable").toBool()){field=v.toMap();break;}QVERIFY(!field.isEmpty());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"updateFormValue",Q_ARG(QVariant,field.value("id")),Q_ARG(QVariant,QVariantMap({{"text","Saved through unified form action"}}))));
        auto *button=visualItem(view.window->contentItem(),"exportCommandformValues");QVERIFY(button);QTRY_VERIFY(button->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(button,"clicked"));auto *confirmation=view.window->findChild<QObject *>("originalReplaceConfirmation");QVERIFY(confirmation);QTRY_VERIFY(confirmation->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(confirmation,"accept"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));QVERIFY(!reader->hasUnsavedChanges());
        QVERIFY(readerSurfaceForTest(view.window)->property("operationStatus").toString().contains("Verified backup"));
        reader->submit("forms");QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        bool found=false;for(const auto &v:reader->data().value("forms").toMap().value("fields").toList())if(v.toMap().value("id")==field.value("id"))found=v.toMap().value("value")=="Saved through unified form action";QVERIFY(found);
        reader->submit("bookmark_create",{{"page",0},{"title","Cache identity remains usable"}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));QVERIFY(reader->hasUnsavedChanges());
    }

void ReaderChecks::formReplacementConfirmationRejectsAReopenedReader() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/forms-source.pdf",other=scratch.path()+"/other.pdf";
        QVERIFY(QFile::copy(root+"/tests/fixtures/form-fields.pdf",path));QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",other));
        QFile source(path);QVERIFY(source.open(QIODevice::ReadOnly));const auto original=source.readAll();source.close();QFile next(other);QVERIFY(next.open(QIODevice::ReadOnly));const auto otherBytes=next.readAll();next.close();
        NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),2,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"setSecondaryRow",Q_ARG(QVariant,"export"),Q_ARG(QVariant,false)));QTRY_VERIFY(reader->data().contains("forms"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVariantMap field;for(const auto &v:reader->data().value("forms").toMap().value("fields").toList())if(v.toMap().value("kind")=="text" && v.toMap().value("editable").toBool()){field=v.toMap();break;}QVERIFY(!field.isEmpty());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"updateFormValue",Q_ARG(QVariant,field.value("id")),Q_ARG(QVariant,QVariantMap({{"text","Reviewed form value"}}))));
        auto *button=visualItem(view.window->contentItem(),"exportCommandformValues");QVERIFY(button);QTRY_VERIFY(button->isEnabled());QVERIFY(QMetaObject::invokeMethod(button,"clicked"));
        auto *confirmation=view.window->findChild<QObject *>("originalReplaceConfirmation");QVERIFY(confirmation);QTRY_VERIFY(confirmation->property("visible").toBool());
        reader->openFile(QUrl::fromLocalFile(other));QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && reader->pendingCommands()==0);
        QVERIFY(QMetaObject::invokeMethod(confirmation,"accept"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(readerSurfaceForTest(view.window)->property("operationStatus").toString().contains("Review the replacement again"));
        QVERIFY(source.open(QIODevice::ReadOnly));QCOMPARE(source.readAll(),original);QVERIFY(next.open(QIODevice::ReadOnly));QCOMPARE(next.readAll(),otherBytes);
    }

void ReaderChecks::contentEditorReflowsIndentedParagraphs() {
    const QByteArray commands="BT /F1 12 Tf 72 720 Td (Previous paragraph ends here.) Tj "
        "18 -15 Td (First line has a normal paragraph indent.) Tj "
        "-18 -15 Td (Second line continues the same paragraph.) Tj "
        "0 -15 Td (Last line.) Tj 18 -15 Td (Another paragraph starts on this line.) Tj "
        "-18 -15 Td (Another continuation.) Tj ET";
    const auto pdf=contentFixture({
        "<< /Type /Catalog /Pages 2 0 R >>","<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
        "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Resources << /Font << /F1 5 0 R >> >> /Contents 4 0 R >>",
        "<< /Length "+QByteArray::number(commands.size())+" >>\nstream\n"+commands+"\nendstream",
        "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>"});
    QTemporaryDir scratch;
    QFile input(scratch.filePath("paragraph.pdf"));
    QVERIFY(input.open(QIODevice::WriteOnly));
    QCOMPARE(input.write(pdf),pdf.size());
    input.close();
    NativeCorpus::Viewer view;
    QVERIFY(view.window);
    view.workspace.openFile(QUrl::fromLocalFile(input.fileName()));
    auto *reader=view.workspace.activeReader();
    QTRY_COMPARE(reader->pageCount(),1);
    QTRY_COMPARE(reader->pendingCommands(),0);
    QVERIFY(settleReaderViewport(view.window));
    auto *pane=readerSurfaceForTest(view.window);
    QVERIFY(QMetaObject::invokeMethod(pane,"setSecondaryRow",Q_ARG(QVariant,"edit"),Q_ARG(QVariant,false)));
    QTRY_COMPARE(reader->pendingCommands(),0);
    auto *editor=view.window->findChild<QObject *>("contentEditing");
    QVERIFY(editor);
    QVariantMap item;
    for(const auto &entry:reader->data().value("content_objects").toMap().value("items").toList())
        if(entry.toMap().value("text").toString().startsWith("First line"))item=entry.toMap();
    const auto indent=item.value("first_line_indent").toDouble();
    QVERIFY(qAbs(indent-18)<1);
    const auto original=item.value("text").toString();
    QCOMPARE(original.count('\n'),2);
    QVERIFY(original.endsWith("Last line."));
    QVERIFY(QMetaObject::invokeMethod(editor,"editText",Q_ARG(QVariant,item),Q_ARG(QVariant,0)));
    auto *text=visualItem(view.window->contentItem(),"contentInlineText0");
    QVERIFY(text);
    QTRY_VERIFY(text->isVisible() && text->hasActiveFocus());
    QCOMPARE(text->property("text").toString(),QString(original).replace('\n',' '));
    auto *quick=text->property("textDocument").value<QQuickTextDocument *>();
    QVERIFY(quick);
    auto *doc=quick->textDocument();
    QTRY_COMPARE(doc->blockCount(),1);
    QTRY_COMPARE(doc->begin().blockFormat().textIndent(),indent*pane->property("zoom").toDouble());
    QTRY_VERIFY(doc->begin().layout()->lineCount()>=2);
    QVERIFY(doc->begin().layout()->lineAt(0).x()>doc->begin().layout()->lineAt(1).x());
    const auto revision=reader->data().value("document_revision");
    QTest::keyClick(view.window,Qt::Key_Return,Qt::ControlModifier);
    QTRY_COMPARE(reader->pendingCommands(),0);
    QTRY_VERIFY(!reader->hasEditDrafts());
    QCOMPARE(reader->data().value("document_revision"),revision);
    QVERIFY(!reader->hasUnsavedChanges());
    QVERIFY(QMetaObject::invokeMethod(editor,"editText",Q_ARG(QVariant,item),Q_ARG(QVariant,0)));
    QTRY_VERIFY(text->isVisible() && text->hasActiveFocus());
    QTest::keyClick(view.window,Qt::Key_End,Qt::ControlModifier);
    QTest::keyClick(view.window,Qt::Key_Return);
    QTest::keyClick(view.window,Qt::Key_A);
    QTRY_VERIFY(text->property("text").toString().endsWith("\na"));
    QTest::keyClick(view.window,Qt::Key_Escape);
    QTRY_VERIFY(!reader->hasEditDrafts());
    QVERIFY(!reader->hasUnsavedChanges());
}

void ReaderChecks::longContentDraftsStayScrollableAndGeometryFieldsKeepTheirIdentity() {
        QTemporaryDir scratch;
        QVERIFY(scratch.isValid());
        const auto path=scratch.path()+"/content-long-draft.pdf";
        QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",path));
        QFile source(path);QVERIFY(source.open(QIODevice::ReadOnly));const auto original=source.readAll();source.close();
        NativeCorpus::Viewer view;QVERIFY(view.window);
        view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),3,10000);
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"setSecondaryRow",Q_ARG(QVariant,"edit"),Q_ARG(QVariant,false)));
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        auto *editor=view.window->findChild<QObject *>("contentEditing");QVERIFY(editor);
        const auto objects=reader->data().value("content_objects").toMap();QVariantMap item;
        for(const auto &v:objects.value("items").toList())if(v.toMap().value("can_edit_text").toBool()){item=v.toMap();break;}
        QVERIFY(!item.isEmpty());
        QVERIFY(QMetaObject::invokeMethod(editor,"editText",Q_ARG(QVariant,item),Q_ARG(QVariant,0)));
        auto *text=visualItem(view.window->contentItem(),"contentInlineText0");QVERIFY(text);
        QTRY_VERIFY(text->isVisible() && text->hasActiveFocus());
        const auto oldHeight=text->height();
        const QString longText=QString("A visible multiline PDF title and preserved draft. ").repeated(80);
        QTest::keyClick(view.window,Qt::Key_A,Qt::ControlModifier);
        QInputMethodEvent input;input.setCommitString(longText);QCoreApplication::sendEvent(view.window,&input);
        QTRY_COMPARE(text->property("text").toString(),longText);
        auto *scroll=visualItem(view.window->contentItem(),"contentInlineScroll0");
        QVERIFY2(scroll,"Long actual-PDF drafts need a bounded native scrolling editor");
        QTRY_VERIFY(scroll->height()>oldHeight);
        QTRY_VERIFY(scroll->property("contentHeight").toDouble()>scroll->property("availableHeight").toDouble());
        const auto cursorVisible=[&]{const auto cursor=text->mapRectToItem(scroll,text->property("cursorRectangle").toRectF());return cursor.top()>=-1 && cursor.bottom()<=scroll->height()+1;};
        QTRY_VERIFY2(cursorVisible(),"Typing at the end of a long draft must scroll the native caret into view");
        const auto frame=scroll->mapRectToItem(view.window->contentItem(),scroll->boundingRect());
        QVERIFY(frame.bottom()<=view.window->height()+1);
        const auto savedDraft=reader->editDrafts().value("content").toMap();
        QCOMPARE(savedDraft.value("command").toMap().value("ReplaceText").toMap().value("text").toString(),longText);
        QCOMPARE(savedDraft.value("command").toMap().value("ReplaceText").toMap().value("bounds"),item.value("bounds"));
        const auto evidence=qEnvironmentVariable("LYRA_READER_CONTENT_LONG_SNAPSHOT");
        if(!evidence.isEmpty()){QTest::qWait(80);QVERIFY(view.window->grabWindow().save(evidence));}
        QPointer<QQuickItem> retained=text;
        QVERIFY(QMetaObject::invokeMethod(text,"selectAll"));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"setPageLayout",Q_ARG(QVariant,"Facing")));
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY2(retained && retained==visualItem(view.window->contentItem(),"contentInlineText0"),"Page layout replacement must retain the native content editor");
        QTRY_VERIFY(retained->hasActiveFocus());
        QCOMPARE(retained->property("selectedText").toString(),longText);
        QVERIFY(QMetaObject::invokeMethod(editor,"commitDraft"));
        QVERIFY(reader->pendingCommands()>0);
        QVERIFY(QMetaObject::invokeMethod(editor,"discard"));
        QVERIFY(reader->hasEditDrafts());
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);
        QVERIFY2(!reader->error().isEmpty(),"The shared writer must reject a title that cannot fit its unchanged PDF bounds");
        QCOMPARE(reader->editDrafts().value("content").toMap().value("command").toMap().value("ReplaceText").toMap().value("text").toString(),longText);
        QTest::keyClick(view.window,Qt::Key_Escape);
        QTRY_VERIFY(!reader->hasEditDrafts());QTRY_VERIFY(!text->isVisible());
        QVERIFY(!text->hasActiveFocus());QVERIFY(!reader->hasUnsavedChanges());
        reader->dismissError();
        // Cancel returns to implicit selection, whose text inspector is intentionally
        // closed. An explicitly armed Text tool still offers object geometry controls.
        QVERIFY(QMetaObject::invokeMethod(editor,"arm",Q_ARG(QVariant,"text")));QVERIFY(QMetaObject::invokeMethod(editor,"select",Q_ARG(QVariant,item),Q_ARG(QVariant,0)));QTRY_VERIFY(readerSurfaceForTest(view.window)->property("editInspectorVisible").toBool());
        const auto oldLocale=QLocale();QLocale::setDefault(QLocale(QLocale::German,QLocale::Germany));
        const auto restoreLocale=qScopeGuard([oldLocale]{QLocale::setDefault(oldLocale);});
        auto *x=visualItem(view.window->contentItem(),"contentGeometryX"),*y=visualItem(view.window->contentItem(),"contentGeometryY");
        auto *width=visualItem(view.window->contentItem(),"contentGeometryWidth"),*height=visualItem(view.window->contentItem(),"contentGeometryHeight");
        auto *apply=visualItem(view.window->contentItem(),"applyContentGeometry");QVERIFY(x && y && width && height && apply);
        for(const auto &name:{"contentGeometryXLabel","contentGeometryYLabel","contentGeometryWidthLabel","contentGeometryHeightLabel"}) {
            auto *label=visualItem(view.window->contentItem(),name);QVERIFY(label && label->isVisible());QVERIFY(!label->property("text").toString().isEmpty());
        }
        x->setProperty("text","1,234");QTRY_VERIFY(!apply->isEnabled());
        x->setProperty("text","nan");QTRY_VERIFY(!apply->isEnabled());
        const auto oldBounds=item.value("bounds").toMap();const auto newX=oldBounds.value("x").toDouble()+3.25;
        x->setProperty("text",QString::number(newX,'g',16));width->setProperty("text","0");QTRY_VERIFY(!apply->isEnabled());
        width->setProperty("text",QString::number(oldBounds.value("width").toDouble(),'g',16));QTRY_VERIFY(apply->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(apply,"clicked"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);
        QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));QVERIFY(!reader->hasEditDrafts());QVERIFY(reader->hasUnsavedChanges());
        const auto changed=reader->data().value("content_objects").toMap();QVERIFY(changed.value("revision")!=objects.value("revision"));
        bool moved=false;for(const auto &v:changed.value("items").toList())if(v.toMap().value("text")==item.value("text"))moved=qAbs(v.toMap().value("bounds").toMap().value("x").toDouble()-newX)<.1;
        QVERIFY(moved);QVERIFY(source.open(QIODevice::ReadOnly));QCOMPARE(source.readAll(),original);source.close();
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"undo"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(!reader->hasUnsavedChanges());
    }

void ReaderChecks::percentageImageCropUsesTheSharedRevisionUndoAndSave() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/crop.pdf",png=scratch.path()+"/pixels.png";QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));QImage pixels(4,2,QImage::Format_RGBA8888);pixels.fill(Qt::blue);for(int y=0;y<2;++y)for(int x=0;x<2;++x)pixels.setPixelColor(x,y,Qt::red);QVERIFY(pixels.save(png));QFile file(path);QVERIFY(file.open(QIODevice::ReadOnly));const auto original=file.readAll();file.close();
        WorkspaceController workspace;QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);workspace.openFile(QUrl::fromLocalFile(path));auto *reader=workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setSecondaryRow",Q_ARG(QVariant,"edit"),Q_ARG(QVariant,false)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        const auto revision=reader->data().value("content_objects").toMap().value("revision");reader->submit("content_stage",{{"page",0},{"command",QVariantMap{{"InsertImage",QVariantMap{{"revision",revision},{"bounds",QVariantMap{{"x",72},{"y",500},{"width",100},{"height",50}}},{"image_path",png}}}}}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));reader->submit("content_objects",{{"page",0}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        auto imageFrom=[](const QVariantMap &snapshot){for(const auto &v:snapshot.value("items").toList())if(v.toMap().value("kind")=="image")return v.toMap();return QVariantMap{};};const auto before=reader->data().value("content_objects").toMap();const auto image=imageFrom(before);QVERIFY(!image.isEmpty());auto *editor=window->findChild<QObject *>("contentEditing");QVERIFY(editor);QVERIFY(QMetaObject::invokeMethod(editor,"select",Q_ARG(QVariant,image),Q_ARG(QVariant,0)));QTRY_VERIFY(readerSurfaceForTest(window)->property("editInspectorVisible").toBool());auto *toggle=visualItem(window->contentItem(),"toggleContentCrop");auto *apply=visualItem(window->contentItem(),"applyContentCrop");auto *left=visualItem(window->contentItem(),"contentCropLeft");auto *right=visualItem(window->contentItem(),"contentCropRight");QVERIFY(toggle && apply && left && right);QTRY_VERIFY(toggle->isVisible());auto *thumbnail=qobject_cast<CropItem *>(visualItem(window->contentItem(),"contentImagePreview"));QVERIFY(thumbnail);QTRY_COMPARE_WITH_TIMEOUT(thumbnail->status(),1,15000);QCOMPARE(thumbnail->pixelSize(),QSize(4,2));const auto previewUrl=thumbnail->source();QVERIFY(previewUrl.toString().contains("kind=bitmap"));QString previewError;const auto onePixel=NativeImageProvider::rawImage(previewUrl,4,&previewError);QVERIFY2(previewError.isEmpty(),qPrintable(previewError));QCOMPARE(onePixel.size(),QSize(1,1));QVERIFY(onePixel.sizeInBytes()<=4);
        QUrl invalidPreview=previewUrl;QUrlQuery invalidQuery(invalidPreview);invalidQuery.removeAllQueryItems("revision");invalidQuery.addQueryItem("revision","stale");invalidPreview.setQuery(invalidQuery);thumbnail->setSource(invalidPreview);QTRY_COMPARE_WITH_TIMEOUT(thumbnail->status(),3,10000);QVERIFY(!thumbnail->error().isEmpty());thumbnail->setSource(previewUrl);QTRY_COMPARE_WITH_TIMEOUT(thumbnail->status(),1,10000);
        const auto previewFrame=window->grabWindow();const auto redPoint=thumbnail->mapToScene(QPointF(thumbnail->width()*.2,thumbnail->height()*.5));const auto color=previewFrame.pixelColor(qRound(redPoint.x()*previewFrame.width()/window->width()),qRound(redPoint.y()*previewFrame.height()/window->height()));QVERIFY(color.red()>200 && color.blue()<40);
        auto *exportButton=visualItem(window->contentItem(),"exportContentImage");auto *exportDialog=window->findChild<QObject *>("contentImageExportDialog");QVERIFY(exportButton && exportDialog);QVERIFY(QMetaObject::invokeMethod(exportButton,"clicked"));QTRY_VERIFY(exportDialog->property("visible").toBool());QVERIFY(QMetaObject::invokeMethod(exportDialog,"reject"));QVERIFY(editor->property("imageExportRequest").isNull() || editor->property("imageExportRequest").value<QJSValue>().isNull());
        QVERIFY(QMetaObject::invokeMethod(exportButton,"clicked"));const auto output=scratch.path()+"/export.png";QVERIFY(QMetaObject::invokeMethod(editor,"exportImageTo",Q_ARG(QVariant,QUrl::fromLocalFile(output))));QMetaObject::invokeMethod(exportDialog,"reject");QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));QImage exported(output);QCOMPARE(exported.size(),QSize(4,2));QCOMPARE(exported.pixelColor(0,0),QColor(Qt::red));QCOMPARE(exported.pixelColor(3,0),QColor(Qt::blue));QCOMPARE(reader->data().value("content_objects").toMap().value("revision"),before.value("revision"));
        QVERIFY(QMetaObject::invokeMethod(exportButton,"clicked"));editor->setProperty("imageExportRequest",QVariantMap{{"reader",QVariant::fromValue(reader)},{"revision","stale"},{"page",0},{"target",image.value("id")}});const auto staleOutput=scratch.path()+"/stale.png";QVERIFY(QMetaObject::invokeMethod(editor,"exportImageTo",Q_ARG(QVariant,QUrl::fromLocalFile(staleOutput))));QMetaObject::invokeMethod(exportDialog,"reject");QVERIFY(!QFileInfo::exists(staleOutput));QCOMPARE(reader->pendingCommands(),0);
        QVERIFY(QMetaObject::invokeMethod(toggle,"clicked"));QTRY_VERIFY(left->isVisible());left->setProperty("text","110");QTRY_VERIFY(!apply->isEnabled());left->setProperty("text","50");right->setProperty("text","40");QTRY_VERIFY(!apply->isEnabled());right->setProperty("text","100");QTRY_VERIFY(apply->isEnabled());QVERIFY(QMetaObject::invokeMethod(toggle,"clicked"));QVERIFY(!reader->hasEditDrafts());QCOMPARE(reader->data().value("content_objects").toMap().value("revision"),before.value("revision"));QVERIFY(QMetaObject::invokeMethod(toggle,"clicked"));
        // File dialogs can stop/restart the scene graph. Require the visible thumbnail again,
        // rather than taking evidence while its replacement texture is still pending.
        QTRY_COMPARE_WITH_TIMEOUT(thumbnail->status(),1,10000);
        auto previewIsRed=[&]{const auto frame=window->grabWindow();if(frame.isNull())return false;const auto point=thumbnail->mapToScene(QPointF(thumbnail->width()*.2,thumbnail->height()*.5));const auto pixel=frame.pixelColor(qRound(point.x()*frame.width()/window->width()),qRound(point.y()*frame.height()/window->height()));return pixel.red()>200 && pixel.blue()<40;};
        QTRY_VERIFY_WITH_TIMEOUT(previewIsRed(),10000);
        const auto evidence=qEnvironmentVariable("LYRA_READER_CONTENT_CROP_SNAPSHOT");if(!evidence.isEmpty())QVERIFY(window->grabWindow().save(evidence));QVERIFY(QMetaObject::invokeMethod(apply,"clicked"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));QTRY_VERIFY(!reader->hasEditDrafts());QTRY_VERIFY(reader->data().value("content_objects").toMap().value("revision")!=before.value("revision"));const auto cropped=imageFrom(reader->data().value("content_objects").toMap()).value("bounds").toMap();QVERIFY(qAbs(cropped.value("width").toDouble()-50)<.1);QVERIFY(qAbs(cropped.value("x").toDouble()-122)<.1);QVERIFY(file.open(QIODevice::ReadOnly));QCOMPARE(file.readAll(),original);file.close();
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"undo"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);reader->submit("content_objects",{{"page",0}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(qAbs(imageFrom(reader->data().value("content_objects").toMap()).value("bounds").toMap().value("width").toDouble()-100)<.1);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"redo"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"saveDocument",Q_ARG(QVariant,false)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));QVERIFY(!reader->hasUnsavedChanges());
        ReaderController reopened;reopened.openFile(QUrl::fromLocalFile(path));QTRY_COMPARE_WITH_TIMEOUT(reopened.pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reopened.pendingCommands(),0,10000);reopened.submit("content_objects",{{"page",0}});QTRY_COMPARE_WITH_TIMEOUT(reopened.pendingCommands(),0,10000);QVERIFY(qAbs(imageFrom(reopened.data().value("content_objects").toMap()).value("bounds").toMap().value("width").toDouble()-50)<.1);reopened.requestText(0);QTRY_VERIFY_WITH_TIMEOUT(reopened.textPages().value("0").toMap().value("text").toString().contains("LyraReader fixture"),10000);
    }

void ReaderChecks::largeBitmapPreviewHonorsSizeAndBudgetAndRetiresWithTheReader() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/large-preview.pdf",png=scratch.path()+"/large-preview.png";QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));QImage pixels(2048,1024,QImage::Format_RGBA8888);pixels.fill(Qt::red);{QPainter painter(&pixels);painter.fillRect(QRect(1024,0,1024,1024),Qt::blue);}QVERIFY(pixels.save(png));
        ReaderController reader;reader.openFile(QUrl::fromLocalFile(path));QTRY_COMPARE_WITH_TIMEOUT(reader.pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);reader.submit("content_objects",{{"page",0}});QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);const auto revision=reader.data().value("content_objects").toMap().value("revision");reader.submit("content_stage",{{"page",0},{"command",QVariantMap{{"InsertImage",QVariantMap{{"revision",revision},{"bounds",QVariantMap{{"x",72},{"y",500},{"width",100},{"height",50}}},{"image_path",png}}}}}});QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,15000);QVERIFY2(reader.error().isEmpty(),qPrintable(reader.error()));reader.submit("content_objects",{{"page",0}});QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);const auto snapshot=reader.data().value("content_objects").toMap();QVariantMap image;for(const auto &v:snapshot.value("items").toList())if(v.toMap().value("kind")=="image"){image=v.toMap();break;}QVERIFY(!image.isEmpty());
        const auto url=reader.contentPreviewUrl(0,image.value("id").toString(),snapshot.value("revision").toString(),600,300,1);QVERIFY(!url.isEmpty());QString error;QElapsedTimer timer;timer.start();const auto thumbnail=NativeImageProvider::rawImage(url,256*1024,&error);QVERIFY2(!thumbnail.isNull(),qPrintable(error));QVERIFY(thumbnail.width()<=608 && thumbnail.height()<=320);QVERIFY(thumbnail.sizeInBytes()<=256*1024);QCOMPARE(thumbnail.width(),thumbnail.height()*2);QVERIFY(thumbnail.pixelColor(thumbnail.width()/5,thumbnail.height()/2).red()>200);QVERIFY(thumbnail.pixelColor(thumbnail.width()*4/5,thumbnail.height()/2).blue()>200);const auto onePixel=NativeImageProvider::rawImage(url,4,&error);QCOMPARE(onePixel.size(),QSize(1,1));qInfo()<<"content-preview synthetic 2048x1024; two memory PNG decode paths ms"<<timer.elapsed()<<"thumbnail payload bytes"<<thumbnail.sizeInBytes();
        const auto pinned=reader.renderSource();reader.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/multipage.pdf"));QTRY_COMPARE_WITH_TIMEOUT(reader.pageCount(),3,10000);QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);QVERIFY(NativeImageProvider::rawImage(url).isNull());const auto frozen=pinned->contentImage(0,image.value("id").toString(),snapshot.value("revision").toString(),{300,150},256*1024,&error);QVERIFY2(!frozen.isNull(),qPrintable(error));
    }

void ReaderChecks::graphicContentPreviewUsesTheWorkingSourceAndReleasesHiddenPixels() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/graphic.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/form-text-pages.pdf",path));
        WorkspaceController workspace;QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);workspace.openFile(QUrl::fromLocalFile(path));auto *reader=workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),2,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setSecondaryRow",Q_ARG(QVariant,"edit"),Q_ARG(QVariant,false)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);const auto snapshot=reader->data().value("content_objects").toMap();QVariantMap graphic;for(const auto &v:snapshot.value("items").toList())if(v.toMap().value("kind")=="graphic"){graphic=v.toMap();break;}QVERIFY(!graphic.isEmpty());
        auto *editor=window->findChild<QObject *>("contentEditing");QVERIFY(editor);QVERIFY(QMetaObject::invokeMethod(editor,"select",Q_ARG(QVariant,graphic),Q_ARG(QVariant,0)));auto *thumbnail=qobject_cast<CropItem *>(visualItem(window->contentItem(),"contentImagePreview"));QVERIFY(thumbnail);QTRY_COMPARE_WITH_TIMEOUT(thumbnail->status(),1,15000);QVERIFY(!thumbnail->pixelSize().isEmpty());const auto url=thumbnail->source();QVERIFY(!url.toString().contains("kind=bitmap"));QCOMPARE(QUrlQuery(url).queryItemValue("annotations"),QString("0"));QString error;auto pixels=NativeImageProvider::rawImage(url,1024*1024,&error);QVERIFY2(!pixels.isNull(),qPrintable(error));int ink=0,paper=0;for(int y=0;y<pixels.height();++y)for(int x=0;x<pixels.width();++x){const auto c=pixels.pixelColor(x,y);if(c.red()>110 && c.red()<170 && c.green()>50 && c.green()<110 && c.blue()<90)++ink;if(c.red()>240 && c.green()>240 && c.blue()>240)++paper;}qInfo()<<"graphic crop diagnostic"<<graphic.value("bounds")<<pixels.size()<<"ink"<<ink<<"paper"<<paper;const auto diagnostic=qEnvironmentVariable("LYRA_READER_CONTENT_GRAPHIC_DIAGNOSTIC");if(!diagnostic.isEmpty())QVERIFY(pixels.save(diagnostic));QVERIFY(ink>10 && paper>100);
        // The form inherits the page stream's 0.55/0.30/0.20 fill. Preserve that brown ink;
        // a black-only test would reject the correct preview of this fixture.
        const auto evidence=qEnvironmentVariable("LYRA_READER_CONTENT_GRAPHIC_SNAPSHOT");if(!evidence.isEmpty()){QTest::qWait(100);QVERIFY(window->grabWindow().save(evidence));}
        auto *exportButton=visualItem(window->contentItem(),"exportContentImage");auto *exportDialog=window->findChild<QObject *>("contentImageExportDialog");QVERIFY(exportButton && exportDialog);QVERIFY(exportButton->isVisible());QVERIFY(QMetaObject::invokeMethod(exportButton,"clicked"));QTRY_VERIFY(exportDialog->property("visible").toBool());QVERIFY(QMetaObject::invokeMethod(exportDialog,"reject"));
        QVERIFY(QMetaObject::invokeMethod(exportButton,"clicked"));const auto output=scratch.path()+"/graphic.png";QVERIFY(QMetaObject::invokeMethod(editor,"exportImageTo",Q_ARG(QVariant,QUrl::fromLocalFile(output))));QMetaObject::invokeMethod(exportDialog,"reject");QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));QImage exported(output);QVERIFY(!exported.isNull());const auto bounds=graphic.value("bounds").toMap();QVERIFY(qAbs(exported.width()-bounds.value("width").toDouble()*2)<=1);QVERIFY(qAbs(exported.height()-bounds.value("height").toDouble()*2)<=1);int exportedInk=0;for(int y=0;y<exported.height();++y)for(int x=0;x<exported.width();++x){const auto c=exported.pixelColor(x,y);if(c.red()>110 && c.red()<170 && c.green()>50 && c.green()<110 && c.blue()<90)++exportedInk;}QVERIFY(exportedInk>10);QCOMPARE(reader->data().value("content_objects").toMap().value("revision"),snapshot.value("revision"));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setSecondaryRow",Q_ARG(QVariant,""),Q_ARG(QVariant,false)));QTRY_COMPARE(thumbnail->status(),0);QVERIFY(thumbnail->pixelSize().isEmpty());
        const auto pinned=reader->renderSource();reader->openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(pinned);QVERIFY(NativeImageProvider::rawImage(url).isNull());
    }

void ReaderChecks::failedAndLateContentDraftsPreventUnintendedModeOrTabChanges() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto firstPath=scratch.path()+"/first.pdf",secondPath=scratch.path()+"/second.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",firstPath));QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",secondPath));
        WorkspaceController workspace;QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
        workspace.openFile(QUrl::fromLocalFile(firstPath));auto *first=workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(first->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(first->pendingCommands(),0,10000);workspace.openFile(QUrl::fromLocalFile(secondPath));QTRY_COMPARE_WITH_TIMEOUT(workspace.activeReader()->pageCount(),3,10000);QTRY_COMPARE_WITH_TIMEOUT(workspace.activeReader()->pendingCommands(),0,10000);workspace.selectTab(0);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setSecondaryRow",Q_ARG(QVariant,"edit"),Q_ARG(QVariant,false)));QTRY_COMPARE_WITH_TIMEOUT(first->pendingCommands(),0,10000);const auto snapshot=first->data().value("content_objects").toMap();QVariantMap item;for(const auto &v:snapshot.value("items").toList()){const auto value=v.toMap();if(value.value("kind")=="text" && value.value("can_edit_text").toBool()){item=value;break;}}QVERIFY(!item.isEmpty());auto *editor=window->findChild<QObject *>("contentEditing");QVERIFY(editor);
        QVERIFY(QMetaObject::invokeMethod(editor,"editText",Q_ARG(QVariant,item),Q_ARG(QVariant,0)));QVERIFY(QMetaObject::invokeMethod(editor,"changeText",Q_ARG(QVariant,"Preserved native draft")));const QVariant badFont=QVariantMap{{"font","NoSuchPdfFont"}};QVERIFY(QMetaObject::invokeMethod(editor,"changeStyle",Q_ARG(QVariant,badFont)));QVERIFY(QMetaObject::invokeMethod(editor,"commitDraft"));QTRY_COMPARE_WITH_TIMEOUT(first->pendingCommands(),0,10000);QTRY_VERIFY(!first->editDrafts().value("content").toMap().value("error").toString().isEmpty());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"toggleSecondaryRow",Q_ARG(QVariant,"lyra")));QCOMPARE(readerSurfaceForTest(window)->property("secondaryRow").toString(),QString("edit"));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"selectReaderTab",Q_ARG(QVariant,1),Q_ARG(QVariant,false)));QCOMPARE(workspace.activeReader(),first);const auto source=QVariant::fromValue(workspace.tabs().last().toMap().value("reader").value<ReaderController *>()),before=QVariant::fromValue(first);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"reorderReaderTab",Q_ARG(QVariant,source),Q_ARG(QVariant,before),Q_ARG(QVariant,false)));QCOMPARE(workspace.activeReader(),first);QCOMPARE(workspace.tabs().first().toMap().value("reader").value<ReaderController *>(),first);
        const QVariant goodFont=QVariantMap{{"font","Helvetica"}};QVERIFY(QMetaObject::invokeMethod(editor,"changeStyle",Q_ARG(QVariant,goodFont)));first->dismissError();QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"toggleSecondaryRow",Q_ARG(QVariant,"lyra")));QVERIFY(QMetaObject::invokeMethod(editor,"changeText",Q_ARG(QVariant,"Late words after submission")));QTRY_COMPARE_WITH_TIMEOUT(first->pendingCommands(),0,15000);QCOMPARE(readerSurfaceForTest(window)->property("secondaryRow").toString(),QString("edit"));QVERIFY(first->hasEditDrafts());QCOMPARE(first->editDrafts().value("content").toMap().value("command").toMap().value("ReplaceText").toMap().value("text").toString(),QString("Late words after submission"));QTRY_VERIFY(!editor->property("canCommit").toBool());
    }

void ReaderChecks::nativeRedactionAsksBeforeRemovingAnEntirePageTextLayer() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/form.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/form-text-pages.pdf",path));
        WorkspaceController workspace;QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
        workspace.openFile(QUrl::fromLocalFile(path));auto *reader=workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),2,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setSecondaryRow",Q_ARG(QVariant,"edit"),Q_ARG(QVariant,false)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        auto *editor=window->findChild<QObject *>("contentEditing");QVERIFY(editor);auto *confirmation=window->findChild<QObject *>("contentRasterConfirmation");QVERIFY(confirmation);QVERIFY(QMetaObject::invokeMethod(editor,"arm",Q_ARG(QVariant,"blackout")));
        QVariantMap item;for(const auto &v:reader->data().value("content_objects").toMap().value("items").toList())if(v.toMap().value("text").toString().contains("In shared form")){item=v.toMap();break;}QVERIFY(!item.isEmpty());const QVariant bounds=item.value("bounds");
        QVERIFY(QMetaObject::invokeMethod(editor,"redact",Q_ARG(QVariant,bounds),Q_ARG(QVariant,0)));QTRY_VERIFY_WITH_TIMEOUT(confirmation->property("opened").toBool(),10000);QVERIFY(!reader->hasUnsavedChanges());QVERIFY(clickDialogButton(window,confirmation,"Cancel"));QTRY_VERIFY(!confirmation->property("visible").toBool());QVERIFY(!reader->hasUnsavedChanges());
        QVERIFY(QMetaObject::invokeMethod(editor,"redact",Q_ARG(QVariant,bounds),Q_ARG(QVariant,0)));QTRY_VERIFY_WITH_TIMEOUT(confirmation->property("opened").toBool(),10000);QVERIFY(clickDialogButton(window,confirmation,"OK"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));QVERIFY(reader->hasUnsavedChanges());reader->requestText(0);reader->requestText(1);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(reader->textPages().value("0").toMap().value("text").toString().trimmed().isEmpty());QVERIFY(!reader->textPages().value("1").toMap().value("text").toString().trimmed().isEmpty());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"undo"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);reader->requestText(0);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(reader->textPages().value("0").toMap().value("text").toString().contains("In shared form"));
    }

void ReaderChecks::dateFormatsUseNativeLocaleStylesWithoutChangingTheCivilDay() {
        ReaderController reader;
        const QString day="2026-10-28";
        const auto check=[&](const QString &style,const QString &locale,const QString &expected) {
            const auto result=reader.formattedDate(style,day,locale);
            QCOMPARE(result.value("text").toString(),expected);
            QVERIFY(!result.contains("error"));
            QVERIFY(result.value("width").toDouble()>16 && result.value("height").toDouble()>12);
        };
        check("medium","en_US","Oct 28, 2026");check("long","en_US","October 28, 2026");check("short","en_US","10/28/26");
        check("medium","de_DE","28.10.2026");check("medium","fr_FR","28 oct. 2026");check("long","zh_CN",QString::fromUtf8("2026年10月28日"));
        check("iso","th_TH","2026-10-28");check("iso","ar_EG","2026-10-28");
        QVERIFY(reader.formattedDate("medium",day,"th_TH").value("text").toString().contains("2569"));
        QVERIFY(reader.formattedDate("medium",day,"ar_EG").value("text").toString()!=day);
        for(const auto &bad: {QString("2026-02-30"),QString("2026-2-3"),QString(10000,'1')})QVERIFY(reader.formattedDate("iso",bad,"en_US").contains("error"));
        QVERIFY(reader.formattedDate("other",day,"en_US").contains("error"));
        QVERIFY(reader.formattedDate("medium",day,"not-a-real-locale").contains("error"));
        QVERIFY(!reader.hasUnsavedChanges());
    }

void ReaderChecks::datePicturesRotateClockwiseAndKeepTransparentSamples() {
        ReaderController reader;
        const auto decode=[](const QVariantMap &value){return QImage::fromData(QByteArray::fromBase64(value.value("image").toByteArray())).convertToFormat(QImage::Format_RGBA8888);};
        const auto base=decode(reader.datePicture("Oct 28, 2026",0));QVERIFY(!base.isNull());QVERIFY(base.width()>base.height());QCOMPARE(base.pixelColor(0,0).alpha(),0);QCOMPARE(base.pixelColor(base.width()-1,base.height()-1).alpha(),0);
        int ink=0;for(int y=0;y<base.height();++y)for(int x=0;x<base.width();++x)if(base.pixelColor(x,y).alpha()>0)++ink;QVERIFY(ink>30);
        for(int angle:{90,180,270}) {
            const auto result=reader.datePicture("Oct 28, 2026",angle);const auto image=decode(result);QVERIFY2(!image.isNull(),qPrintable(result.value("error").toString()));
            QCOMPARE(image.size(),angle==180 ? base.size() : QSize(base.height(),base.width()));QCOMPARE(result.value("heightPt").toDouble(),image.height()/2.0);
            for(int y=0;y<base.height();++y)for(int x=0;x<base.width();++x) {
                const QPoint target=angle==90 ? QPoint(base.height()-1-y,x) : angle==180 ? QPoint(base.width()-1-x,base.height()-1-y) : QPoint(y,base.width()-1-x);
                QCOMPARE(image.pixelColor(target),base.pixelColor(x,y));
            }
        }
        for(const auto &bad:{QString(),QString("\n"),QString(10000,'W')})QVERIFY(reader.datePicture(bad,90).contains("error"));
        QVERIFY(reader.datePicture("Date",45).contains("error"));
        const auto bounded=reader.datePicture(QString(256,'W'),90);
        if(!bounded.contains("error")){const auto image=decode(bounded);QVERIFY(!image.isNull());QVERIFY(image.width()<=4096 && image.height()<=4096);QVERIFY(qint64(image.width())*image.height()<=1024*1024);}
    }

void ReaderChecks::rotatedDatesUseOneImageMarkAndSurvivePdfSave() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/rotated-dates.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);readerSurfaceForTest(view.window)->setProperty("fillDateFormat","iso");
        QList<QImage> expected;
        for(int index=0;index<3;++index) {
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"setFillTool",Q_ARG(QVariant,"date")));auto *rotation=visualItem(view.window->contentItem(),"fillDateRotation");QVERIFY(rotation && rotation->isVisible());QVERIFY(QMetaObject::invokeMethod(rotation,"activated",Q_ARG(int,index+1)));
            const auto result=reader->datePicture(reader->formattedDate("iso").value("text").toString(),(index+1)*90);const auto image=QImage::fromData(QByteArray::fromBase64(result.value("image").toByteArray())).convertToFormat(QImage::Format_RGBA8888);QVERIFY(!image.isNull());expected.append(image);
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"pageClicked",Q_ARG(QVariant,0),Q_ARG(QVariant,120.0+index*160),Q_ARG(QVariant,300.0),Q_ARG(QVariant,400.0),Q_ARG(QVariant,400.0)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));const auto entries=reader->data().value("marks").toMap().value("annotations").toList();QCOMPARE(entries.size(),index+1);const auto entry=entries.last().toMap();QCOMPARE(entry.value("kind").toString(),QString("signature"));QCOMPARE(entry.value("stampStyle").toString(),QString("date"));const auto rect=entry.value("rect").toMap();QVERIFY(rect.value("x").toDouble()>=0 && rect.value("y").toDouble()>=0);QCOMPARE(rect.value("width").toDouble(),result.value("widthPt").toDouble());QCOMPARE(rect.value("height").toDouble(),result.value("heightPt").toDouble());QVERIFY(readerSurfaceForTest(view.window)->property("fillTool").toString().isEmpty());
        }
        reader->submit("marks_undo");QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QCOMPARE(reader->data().value("marks").toMap().value("annotations").toList().size(),2);reader->submit("marks_redo");QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        const auto snapshot=qEnvironmentVariable("LYRA_READER_DATE_SNAPSHOT");if(!snapshot.isEmpty()){QTest::qWait(100);QVERIFY(view.window->grabWindow().save(snapshot));}
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"saveDocument",Q_ARG(QVariant,false)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));QVERIFY(!reader->hasUnsavedChanges());
        ReaderController reopened;reopened.openFile(QUrl::fromLocalFile(path));QTRY_COMPARE_WITH_TIMEOUT(reopened.pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reopened.pendingCommands(),0,10000);const auto saved=reopened.data().value("annotations").toList();QCOMPARE(saved.size(),3);
        for(int index=0;index<saved.size();++index){const auto annotation=saved[index].toMap();QCOMPARE(annotation.value("kind").toString(),QString("stamp"));const auto png=annotation.value("stamp").toMap().value("image").toByteArray();const auto actual=QImage::fromData(QByteArray::fromBase64(png)).convertToFormat(QImage::Format_RGBA8888);QCOMPARE(actual,expected[index]);}
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"setFillTool",Q_ARG(QVariant,"date")));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"clearFillTool"));QVERIFY(!reader->hasUnsavedChanges());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"setFillTool",Q_ARG(QVariant,"date")));const auto generation=reader->documentGeneration();reader->openFile(QUrl::fromLocalFile(path));QTRY_VERIFY_WITH_TIMEOUT(reader->pageCount()==1 && !reader->loading() && reader->pendingCommands()==0,10000);QVERIFY(reader->documentGeneration()!=generation);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"pageClicked",Q_ARG(QVariant,0),Q_ARG(QVariant,200.0),Q_ARG(QVariant,200.0),Q_ARG(QVariant,400.0),Q_ARG(QVariant,400.0)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(!reader->hasUnsavedChanges());QCOMPARE(reader->data().value("annotations").toList().size(),3);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"setFillTool",Q_ARG(QVariant,"date")));const auto secondPath=scratch.path()+"/second-date-document.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",secondPath));view.workspace.openFile(QUrl::fromLocalFile(secondPath));auto *second=view.workspace.activeReader();QVERIFY(second!=reader);QTRY_COMPARE_WITH_TIMEOUT(second->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(second->pendingCommands(),0,10000);QVERIFY(readerSurfaceForTest(view.window)->property("fillTool").toString().isEmpty());QCOMPARE(readerSurfaceForTest(view.window)->property("annotationTool").toString(),QString("select"));QVERIFY(!second->hasUnsavedChanges());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"setFillTool",Q_ARG(QVariant,"date")));auto *rotation=visualItem(view.window->contentItem(),"fillDateRotation");QVERIFY(rotation);rotation->forceActiveFocus();QTRY_VERIFY(rotation->hasActiveFocus());QTest::keyClick(view.window,Qt::Key_Escape);QTRY_VERIFY(readerSurfaceForTest(view.window)->property("fillTool").toString().isEmpty());QCOMPARE(readerSurfaceForTest(view.window)->property("annotationTool").toString(),QString("select"));QVERIFY(!second->hasUnsavedChanges());
    }

void ReaderChecks::annotateRowKeepsThreeGroupsAndPlacesArtworkWithoutOpeningFillAndSign() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/annotation-row.pdf";
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"showSidebar",Q_ARG(QVariant,"thumbnails")));
        QQuickItem *tile=nullptr,*selection=nullptr;
        QTRY_VERIFY((tile=visualItem(view.window->contentItem(),"thumbnailContent0")) && (selection=visualItem(view.window->contentItem(),"thumbnailSelection0")));
        QCOMPARE(selection->mapRectToItem(tile,selection->boundingRect()),tile->boundingRect().adjusted(-4,-4,4,4));
        QVERIFY(selection->width()<visualItem(view.window->contentItem(),"pagesSidebar")->width());
        auto *miniature=visualItem(view.window->contentItem(),"thumbnailPaper0");QVERIFY(miniature);
        const auto page=reader->pages().first().toMap();
        QCOMPARE(miniature->width(),132.0);
        QVERIFY(qAbs(miniature->height()/miniature->width()-page.value("height").toDouble()/page.value("width").toDouble())<.001);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"setSecondaryRow",Q_ARG(QVariant,"annotate"),Q_ARG(QVariant,false)));
        auto *row=visualItem(view.window->contentItem(),"annotationToolRow");QVERIFY(row);QCOMPARE(row->height(),46.0);
        const QStringList groups{"annotateGroupMarkup","annotateGroupPointer","annotateGroupPlacement"};
        const QStringList buttons{"annotateToolhighlight","annotateToolunderline","annotateToolstrikeout","annotateToolink","annotateTooleraser","annotateTooltextBox","annotateShapes","annotateToolstickyNote","annotateStamp","annotateSignature"};
        for(int width:{1200,700,640}) {
            view.window->setWidth(width);QTest::qWait(80);double left=0,right=0;
            for(const auto &name:groups){auto *group=visualItem(row,name);QVERIFY(group);const auto frame=group->mapRectToItem(row,group->boundingRect());if(name==groups.first())left=frame.left();else QCOMPARE(frame.left()-right,34.0);right=frame.right();}
            for(const auto &name:buttons){auto *button=visualItem(row,name);QVERIFY(button && button->isVisible());QCOMPARE(button->width(),34.0);QCOMPARE(button->height(),32.0);const auto frame=button->mapRectToItem(row,button->boundingRect());QVERIFY(frame.left()>=0 && frame.right()<=width);QCOMPARE(frame.center().y(),23.0);auto *accessible=QAccessible::queryAccessibleInterface(button);QVERIFY(accessible && !accessible->text(QAccessible::Name).isEmpty());}
            auto *colour=visualItem(row,"annotateColour");QVERIFY(colour);
            const auto toolbarRight=colour->mapRectToItem(row,colour->boundingRect()).right();
            if(row->width()>=toolbarRight-left+28) {
                QVERIFY(qAbs(left-(row->width()-toolbarRight))<=1.0);
                QTRY_COMPARE(visualItem(view.window->contentItem(),"secondaryTools")->height(),46.0);
                const auto painted=[&] {
                    const auto frame=view.window->grabWindow();
                    const auto center=colour->mapToScene(colour->boundingRect().center());
                    const QPoint sample(qRound(center.x()*frame.width()/view.window->width()),qRound(center.y()*frame.height()/view.window->height()));
                    return frame.rect().contains(sample) && frame.pixelColor(sample)==QColor(readerSurfaceForTest(view.window)->property("brushColor").toString());
                };
                QTRY_VERIFY(painted());
            }
            const auto capture=qEnvironmentVariable("LYRA_READER_ANNOTATE_SNAPSHOT");if(!capture.isEmpty())QVERIFY(view.window->grabWindow().save(capture+QString::number(width)+".png"));
        }
        QVERIFY(QMetaObject::invokeMethod(visualItem(row,"annotateShapes"),"clicked"));
        QQuickItem *shape=nullptr;QTRY_VERIFY((shape=visualItem(view.window->contentItem(),"annotateShapearrow")) && shape->isVisible());QTest::mouseClick(view.window,Qt::LeftButton,Qt::NoModifier,shape->mapToScene(shape->boundingRect().center()).toPoint());QCOMPARE(readerSurfaceForTest(view.window)->property("annotationTool").toString(),QString("arrow"));
        QVERIFY(QMetaObject::invokeMethod(visualItem(row,"annotateStamp"),"clicked"));
        QQuickItem *stamp=nullptr;QTRY_VERIFY((stamp=visualItem(view.window->contentItem(),"annotateStampapproved")) && stamp->isVisible());QTest::mouseClick(view.window,Qt::LeftButton,Qt::NoModifier,stamp->mapToScene(stamp->boundingRect().center()).toPoint());QCOMPARE(readerSurfaceForTest(view.window)->property("annotationTool").toString(),QString("stamp"));QCOMPARE(readerSurfaceForTest(view.window)->property("secondaryRow").toString(),QString("annotate"));QVERIFY(!readerSurfaceForTest(view.window)->property("fillInspectorVisible").toBool());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"pageClicked",Q_ARG(QVariant,0),Q_ARG(QVariant,150.0),Q_ARG(QVariant,250.0),Q_ARG(QVariant,400.0),Q_ARG(QVariant,400.0)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));
        QCOMPARE(reader->data().value("marks").toMap().value("annotations").toList().last().toMap().value("stampStyle").toString(),QString("approved"));QCOMPARE(readerSurfaceForTest(view.window)->property("secondaryRow").toString(),QString("annotate"));
        QVERIFY(QMetaObject::invokeMethod(visualItem(row,"annotateSignature"),"clicked"));QQuickItem *draw=nullptr;QTRY_VERIFY((draw=visualItem(view.window->contentItem(),"annotateDrawSignature")) && draw->isVisible());QTest::mouseClick(view.window,Qt::LeftButton,Qt::NoModifier,draw->mapToScene(draw->boundingRect().center()).toPoint());QCOMPARE(readerSurfaceForTest(view.window)->property("annotationTool").toString(),QString("ink"));
        const auto imagePath=scratch.path()+"/signature.png";QImage image(4,2,QImage::Format_RGBA8888);image.fill(Qt::black);QVERIFY(image.save(imagePath));
        QVERIFY(QMetaObject::invokeMethod(row,"chooseSignature"));auto *picker=row->findChild<QObject *>("annotateSignatureImagePicker");QVERIFY(picker);QTRY_VERIFY(picker->property("visible").toBool());
        QVERIFY(picker->setProperty("selectedFile",QUrl::fromLocalFile(imagePath)));QVERIFY(QMetaObject::invokeMethod(picker,"accepted"));QVERIFY(QMetaObject::invokeMethod(picker,"close"));
        QCOMPARE(readerSurfaceForTest(view.window)->property("secondaryRow").toString(),QString("annotate"));QCOMPARE(readerSurfaceForTest(view.window)->property("annotationTool").toString(),QString("signature"));QVERIFY(!readerSurfaceForTest(view.window)->property("fillInspectorVisible").toBool());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"pageClicked",Q_ARG(QVariant,0),Q_ARG(QVariant,250.0),Q_ARG(QVariant,350.0),Q_ARG(QVariant,400.0),Q_ARG(QVariant,400.0)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));
        QCOMPARE(reader->data().value("marks").toMap().value("annotations").toList().last().toMap().value("kind").toString(),QString("signature"));
        QVERIFY(QMetaObject::invokeMethod(row,"chooseSignature"));QTRY_VERIFY(picker->property("visible").toBool());reader->openFile(QUrl::fromLocalFile(path));QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && reader->pendingCommands()==0);
        QVERIFY(picker->setProperty("selectedFile",QUrl::fromLocalFile(imagePath)));QVERIFY(QMetaObject::invokeMethod(picker,"accepted"));QVERIFY(QMetaObject::invokeMethod(picker,"close"));QCOMPARE(readerSurfaceForTest(view.window)->property("annotationTool").toString(),QString("select"));QVERIFY(readerSurfaceForTest(view.window)->property("operationStatus").toString().contains("document changed"));
    }

void ReaderChecks::ordinaryTextBoxesEditInlineAndCancelWithoutDeletingTheExistingMark() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/ordinary-text.pdf";
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        reader->submit("mark_create",{{"entry",QVariantMap{{"kind","textBox"},{"page",0},{"version",1},{"rect",QVariantMap{{"x",80},{"y",250},{"width",180},{"height",60}}},{"color","#2B2B2EFF"},{"note","Existing annotation"},{"fontSize",14}}}});
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        const auto before=reader->data().value("marks").toMap().value("annotations").toList().last().toMap();
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"selectAnnotation",Q_ARG(QVariant,before),Q_ARG(QVariant,true)));
        auto *input=visualItem(view.window->contentItem(),"placedTextInput0");
        QTRY_VERIFY2(input && input->isVisible(),"Ordinary text boxes must use the page editor, just like placed dates");
        QTRY_VERIFY(input->hasActiveFocus());QCOMPARE(input->property("selectedText").toString(),QString());
        auto *editing=view.window->findChild<QObject *>("placedTextEditing");QVERIFY(editing);QVERIFY(!editing->property("created").toBool());
        QVERIFY(QMetaObject::invokeMethod(input,"selectAll"));for(char key:QByteArray("Cancelled replacement"))QTest::keyClick(view.window,key);
        QTest::qWait(650);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QTest::keyClick(view.window,Qt::Key_Escape);QTRY_VERIFY(!editing->property("active").toBool());
        QCOMPARE(reader->data().value("marks").toMap().value("annotations").toList().last().toMap(),before);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"selectAnnotation",Q_ARG(QVariant,before),Q_ARG(QVariant,true)));
        QTRY_VERIFY(input->isVisible() && input->hasActiveFocus());QVERIFY(QMetaObject::invokeMethod(input,"selectAll"));
        for(char key:QByteArray("Committed annotation"))QTest::keyClick(view.window,key);QTest::keyClick(view.window,Qt::Key_Return,Qt::ControlModifier);
        QTRY_VERIFY(!editing->property("active").toBool());QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QCOMPARE(reader->data().value("marks").toMap().value("annotations").toList().last().toMap().value("note").toString(),QString("Committed annotation"));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"undo"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QCOMPARE(reader->data().value("marks").toMap().value("annotations").toList().last().toMap(),before);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"setSecondaryRow",Q_ARG(QVariant,"annotate"),Q_ARG(QVariant,false)));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"setAnnotationTool",Q_ARG(QVariant,"textBox")));
        readerSurfaceForTest(view.window)->setProperty("fitting",false);readerSurfaceForTest(view.window)->setProperty("zoom",1.54);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"pageClicked",Q_ARG(QVariant,0),Q_ARG(QVariant,80.0),Q_ARG(QVariant,350.0),Q_ARG(QVariant,400.0),Q_ARG(QVariant,400.0)));
        QTRY_VERIFY(editing->property("active").toBool());QTRY_VERIFY(input->isVisible() && input->hasActiveFocus());QVERIFY(editing->property("created").toBool());
        QCOMPARE(readerSurfaceForTest(view.window)->property("annotationTool").toString(),QString("select"));
        for(char key:QByteArray("New annotation"))QTest::keyClick(view.window,key);
        QTRY_COMPARE(input->property("lineCount").toInt(),1);
        QTest::keyClick(view.window,Qt::Key_Escape);
        QTRY_VERIFY(!editing->property("active").toBool());QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QCOMPARE(reader->data().value("marks").toMap().value("annotations").toList(),QVariantList{before});
        auto *page=visualItem(view.window->contentItem(),"pdfPage0");QVERIFY(page);const double zoom=readerSurfaceForTest(view.window)->property("zoom").toDouble();
        QTest::mouseClick(view.window,Qt::RightButton,Qt::NoModifier,page->mapToScene(QPointF(100*zoom,270*zoom)).toPoint());
        QQuickItem *properties=nullptr;QTRY_VERIFY((properties=visualItem(view.window->contentItem(),"annotationPropertiesAction")) && properties->isVisible() && properties->isEnabled());
        // A visible MenuItem may still be moving as the popup's ListView
        // collapses hidden rows. Wait until the hit test reaches the intended action.
        auto *menu = view.window->findChild<QObject *>("selectionContextMenu");
        QVERIFY(menu);
        auto *list = menu->property("contentItem").value<QQuickItem *>();
        QVERIFY(list);
        const auto rowCenter = [&] { return properties->mapToScene(properties->boundingRect().center()).toPoint(); };
        const auto rowReady = [&] {
            auto *rows = properties->parentItem();
            const QPoint center = rowCenter();
            if (!menu->property("opened").toBool() || !rows || !list->contains(list->mapFromScene(center))) return false;
            const QPointF hit = rows->mapFromScene(center);
            return rows->childAt(hit.x(), hit.y()) == properties && view.window->contentItem()->contains(center);
        };
        QTRY_VERIFY(rowReady());
        const QPoint target = rowCenter();
        QSignalSpy triggered(properties, SIGNAL(triggered()));
        QVERIFY(triggered.isValid());
        QTest::mouseClick(view.window, Qt::LeftButton, Qt::NoModifier, target);
        QTRY_COMPARE(triggered.count(), 1);
        auto *dialog=view.window->findChild<QObject *>("annotationEditor");QVERIFY(dialog);QTRY_VERIFY(dialog->property("visible").toBool());
        auto *font=view.window->findChild<QQuickItem *>("annotationFontSize");QVERIFY(font);font->forceActiveFocus();QTest::keyClick(view.window,Qt::Key_Up);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QCOMPARE(reader->data().value("marks").toMap().value("annotations").toList().last().toMap().value("fontSize").toInt(),15);
        QVERIFY(QMetaObject::invokeMethod(dialog,"close"));
    }

namespace {
class ScreenCoverageItem final : public QQuickItem {
public:
    explicit ScreenCoverageItem(QQuickItem *parent):QQuickItem(parent) {setFlag(ItemHasContents,true);}
    ResidentImage image;
    QRectF source{0,0,1,1};
    std::array<PaperAppearance::Quad,2> pieces;
    int pieceCount=0;
protected:
    QSGNode *updatePaintNode(QSGNode *old,UpdatePaintNodeData *)override {
        auto *node=static_cast<BudgetedTexture *>(old);
        if(!node)node=new BudgetedTexture(this);
        node->setImage(window(),image,0);
        if(pieceCount)node->setRects(pieces.data(),pieceCount);else node->setRect(boundingRect(),source);
        return node;
    }
};
}
void ReaderChecks::screenPixelSamplingKeepsEveryTexelAtFractionalOrigins_data() {
    QTest::addColumn<double>("phase");QTest::addColumn<bool>("padding");QTest::addColumn<bool>("scaled");QTest::addColumn<int>("edge");
    for(double phase:{0.,.25,.49,.5,.75,1.5})for(bool padding:{false,true})for(int edge:{8,31,127,509,922}) {
        const auto name=QString::number(phase)+(padding?"-padding-":"-full-")+QString::number(edge);
        QTest::newRow(qPrintable(name+"-native"))<<phase<<padding<<false<<edge;
        if(edge==8)QTest::newRow(qPrintable(name+"-scaled"))<<phase<<padding<<true<<edge;
    }
}
void ReaderChecks::screenPixelSamplingKeepsEveryTexelAtFractionalOrigins() {
    QFETCH(double,phase);QFETCH(bool,padding);QFETCH(bool,scaled);QFETCH(int,edge);
    QQuickWindow window;window.resize(qMax(96,edge+64),qMax(80,edge+64));window.setColor(Qt::white);
    const double dpr=window.effectiveDevicePixelRatio();
    ScreenCoverageItem item(window.contentItem());const int imageEdge=edge+(padding?1:0);
    QImage pixels(imageEdge,imageEdge,QImage::Format_ARGB32_Premultiplied);pixels.fill(Qt::white);
    for(int y=0;y<edge;++y)for(int x=0;x<edge;++x){const int value=(x*37+y*19+x*y*3)%211+20;pixels.setPixel(x,y,qRgb(value,value,value));}
    item.image=ResidentImage::retain(pixels);QVERIFY(!item.image.isNull());
    item.source=QRectF(0,0,double(edge)/imageEdge,double(edge)/imageEdge);item.setPosition(QPointF((24+phase)/dpr,(24+phase)/dpr));
    item.setSize(QSizeF((scaled?12.:edge)/dpr,double(edge)/dpr));
    window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));QTest::qWait(60);
    const auto scene=window.grabWindow();QVERIFY(!scene.isNull());
    if(scaled) {
        // True scaling must interpolate rather than apply native-pixel addressing.
        for(int y=2;y<6;++y)for(int x=2;x<10;++x) {
            const double sx=(x+.5-phase)*8./12.-.5,sy=y-phase;
            const int ix=int(std::floor(sx)),iy=int(std::floor(sy));
            const double fx=sx-ix,fy=sy-iy;
            const auto value=[&](int dx,int dy){return pixels.pixelColor(ix+dx,iy+dy).red();};
            const double expected=(1-fy)*((1-fx)*value(0,0)+fx*value(1,0))+fy*((1-fx)*value(0,1)+fx*value(1,1));
            QVERIFY2(qAbs(scene.pixelColor(24+x,24+y).red()-expected)<=2,"Scaled previews must retain bilinear filtering");
        }
        return;
    }
    QList<int> coordinates;
    for(int begin:{2,qMax(2,edge/2-8),qMax(2,edge-18)})for(int value=begin;value<qMin(begin+16,edge-2);++value)
        if(!coordinates.contains(value))coordinates.append(value);
    // At an exact half-pixel boundary either *consistent* neighboring phase is valid.
    // Repeated/dropped columns or a triangle-dependent phase is not a global translation.
    const bool tie=qAbs(phase-std::floor(phase)-.5)<1e-9;
    int best=coordinates.size()*coordinates.size()+1;QString first;
    for(int oy=tie?-1:0;oy<=0;++oy)for(int ox=tie?-1:0;ox<=0;++ox) {
        int mismatches=0;QString detail;
        for(int y:coordinates)for(int x:coordinates) {
            const int sx=int(std::floor(x+.5-phase))+ox,sy=int(std::floor(y+.5-phase))+oy;
            const auto actual=scene.pixelColor(24+x,24+y),expected=pixels.pixelColor(sx,sy);
            if(qAbs(actual.red()-expected.red())>1 || qAbs(actual.green()-expected.green())>1 || qAbs(actual.blue()-expected.blue())>1) {
                ++mismatches;if(detail.isEmpty())detail=QString("pixel (%1,%2) source (%3,%4): expected %5, got %6").arg(x).arg(y).arg(sx).arg(sy).arg(expected.red()).arg(actual.red());
            }
        }
        if(mismatches<best){best=mismatches;first=detail;}
    }
    QVERIFY2(best==0,qPrintable(QString("%1 texels changed after global phase alignment; %2").arg(best).arg(first)));
}

void ReaderChecks::rhiPixelSamplingTracksSplitPaperAndLiveTransforms_data() {
    QTest::addColumn<bool>("split");QTest::addColumn<QString>("change");
    for(bool split:{false,true})for(const auto &change:{"still","move","scale"})
        QTest::newRow(qPrintable(QString(split?"split-":"page-")+change))<<split<<QString(change);
}
void ReaderChecks::rhiPixelSamplingTracksSplitPaperAndLiveTransforms() {
    QFETCH(bool,split);QFETCH(QString,change);
    QQuickWindow window;window.resize(160,160);window.setColor(Qt::white);
    const double dpr=window.effectiveDevicePixelRatio();
    QQuickItem parent(window.contentItem());parent.setTransformOrigin(QQuickItem::TopLeft);
    ScreenCoverageItem item(&parent);item.setPosition(QPointF(24.5/dpr,24.5/dpr));
    constexpr int edge=31,imageEdge=32;constexpr double cut=15.5,gap=5.25;
    QImage pixels(imageEdge,imageEdge,QImage::Format_ARGB32_Premultiplied);pixels.fill(Qt::white);
    for(int y=0;y<edge;++y)for(int x=0;x<edge;++x){const int v=(x*37+y*19+x*y*3)%211+20;pixels.setPixel(x,y,qRgb(v,v,v));}
    item.image=ResidentImage::retain(pixels);QVERIFY(!item.image.isNull());
    item.setSize(QSizeF(edge/dpr,(edge+(split?gap:0))/dpr));
    item.pieceCount=split?2:1;
    item.pieces[0]={QRectF(0,0,edge/dpr,(split?cut:edge)/dpr),QRectF(0,0,double(edge)/imageEdge,(split?cut:edge)/imageEdge)};
    if(split)item.pieces[1]={QRectF(0,(cut+gap)/dpr,edge/dpr,(edge-cut)/dpr),QRectF(0,cut/imageEdge,double(edge)/imageEdge,(edge-cut)/imageEdge)};
    window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));QTest::qWait(60);
    const auto original = window.grabWindow();
    QVERIFY(!original.isNull());
    // Change only the ancestor's scene transform: do not update the image or child geometry.
    if(change=="move")parent.setPosition(QPointF(3.25/dpr,3.25/dpr));
    else if(change=="scale")parent.setScale(1.5);
    QTest::qWait(60);const auto scene=window.grabWindow();QVERIFY(!scene.isNull());
    if (split) {
        for (int i : {5, 15, 25}) {
            const auto gapPoint = item.mapToScene(QPointF(i/dpr,(cut+gap/2)/dpr))*dpr;
            QCOMPARE(scene.pixelColor(gapPoint.toPoint()), QColor(Qt::white));
        }
    }
    struct Sample {int x,y;double sx,sy;};
    for(int piece=0;piece<item.pieceCount;++piece) {
        const auto &q=item.pieces[piece];QList<Sample> samples;
        const QRectF source(q.source.x()*imageEdge,q.source.y()*imageEdge,q.source.width()*imageEdge,q.source.height()*imageEdge);
        for(int y=0;y<scene.height();++y)for(int x=0;x<scene.width();++x) {
            const auto point=item.mapFromScene(QPointF((x+.5)/dpr,(y+.5)/dpr));if(!q.target.contains(point))continue;
            double sx=source.x()+(point.x()-q.target.x())/q.target.width()*source.width();
            double sy=source.y()+(point.y()-q.target.y())/q.target.height()*source.height();
            // Inverse double arithmetic can represent the same exact boundary as
            // 2.999999999999998 and 3.0. Keep the tie oracle globally consistent.
            if(qAbs(sx-std::round(sx))<1e-9)sx=std::round(sx);
            if(qAbs(sy-std::round(sy))<1e-9)sy=std::round(sy);
            if(sx<source.x()+2 || sy<source.y()+2 || sx>=source.right()-2 || sy>=source.bottom()-2)continue;
            samples.append({x,y,sx,sy});
        }
        QVERIFY(samples.size()>20);
        if(change=="scale") {
            for(const auto &sample:samples) {
                const double sx=sample.sx-.5,sy=sample.sy-.5;const int ix=int(std::floor(sx)),iy=int(std::floor(sy));
                const double fx=sx-ix,fy=sy-iy;
                const auto value=[&](int dx,int dy){return pixels.pixelColor(ix+dx,iy+dy).red();};
                const double expected=(1-fy)*((1-fx)*value(0,0)+fx*value(1,0))+fy*((1-fx)*value(0,1)+fx*value(1,1));
                // The raster paint engine interpolates in fixed point. Compare
                // its 8-bit result to the nearest representable reference byte.
                const bool software = window.rendererInterface()->graphicsApi()==QSGRendererInterface::Software;
                const double reference = software ? qRound(expected) : expected;
                const int actual = scene.pixelColor(sample.x,sample.y).red();
                QVERIFY2(qAbs(actual-reference)<=2,qPrintable(QString("Scaled piece %1 (%2,%3) expected %4, got %5")
                         .arg(piece).arg(sample.x).arg(sample.y).arg(expected).arg(actual)));
            }
        }else {
            const bool xTie=qAbs(samples.first().sx-std::round(samples.first().sx))<1e-7;
            const bool yTie=qAbs(samples.first().sy-std::round(samples.first().sy))<1e-7;
            int best=samples.size();
            for(int oy=yTie?-1:0;oy<=0;++oy)for(int ox=xTie?-1:0;ox<=0;++ox) {
                int changed=0;for(const auto &sample:samples) {
                    const int sx=int(std::floor(sample.sx))+ox,sy=int(std::floor(sample.sy))+oy;
                    if(qAbs(scene.pixelColor(sample.x,sample.y).red()-pixels.pixelColor(sx,sy).red())>1)++changed;
                }
                best=qMin(best,changed);
            }
            QVERIFY2(best==0,qPrintable(QString("Paper piece %1 changed %2 native texels after %3").arg(piece).arg(best).arg(change)));
        }
    }
    if (change == "scale") {
        parent.setScale(1);
        QTest::qWait(60);
        QCOMPARE(window.grabWindow(), original);
        parent.setOpacity(0.5);
        QTest::qWait(60);
        const auto faded = window.grabWindow();
        QVERIFY(!faded.isNull());
        for (int y : {30, 50}) {
            const double half = (255 + original.pixelColor(30, y).red()) / 2.;
            QVERIFY(qAbs(faded.pixelColor(30, y).red() - half) <= 2);
        }
    }
}

void ReaderChecks::screenPixelSamplingRespectsOffscreenLayerCoordinates() {
    QQuickWindow window;window.resize(160,160);window.setColor(Qt::white);
    const double dpr=window.effectiveDevicePixelRatio();
    QQuickItem parent(window.contentItem());parent.setSize(QSizeF(64/dpr,64/dpr));
    parent.setPosition(QPointF(57.5/dpr,31.5/dpr));
    QVERIFY(QQmlProperty::write(&parent,"layer.enabled",true));
    ScreenCoverageItem item(&parent);item.setPosition(QPointF(7/dpr,11/dpr));item.setSize(QSizeF(32/dpr,32/dpr));
    QImage pixels(32,32,QImage::Format_ARGB32_Premultiplied);
    for(int y=0;y<32;++y)for(int x=0;x<32;++x){const int v=y<16?(x<16?10:80):(x<16?160:230);pixels.setPixel(x,y,qRgb(v,v,v));}
    item.image=ResidentImage::retain(pixels);QVERIFY(!item.image.isNull());
    window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));QTest::qWait(80);
    const auto scene=window.grabWindow();QVERIFY(!scene.isNull());
    // Layer framebuffers use their own camera origin. Their local fragments
    // must not be addressed as if they belonged to the full window surface.
    for(int y:{4,12,20,28})for(int x:{4,12,20,28}) {
        const auto point=item.mapToScene(QPointF(x/dpr,y/dpr))*dpr;
        const auto expected=pixels.pixelColor(x,y),actual=scene.pixelColor(qRound(point.x()),qRound(point.y()));
        QVERIFY2(qAbs(actual.red()-expected.red())<=1,qPrintable(QString("Layer pixel (%1,%2) expected %3, got %4").arg(x).arg(y).arg(expected.red()).arg(actual.red())));
    }
}
