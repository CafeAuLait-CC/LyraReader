#include "ReaderChecks.h"
#include "ReaderChecksSupport.h"

void ReaderChecks::thumbnailActivationMovesThePageSelectionBorder_data() {
        QTest::addColumn<QString>("appearance");
        QTest::newRow("light")<<QString("light");QTest::newRow("dark")<<QString("dark");
    }

void ReaderChecks::thumbnailActivationMovesThePageSelectionBorder() {
        QFETCH(QString,appearance);
        NativeCorpus::Viewer view;QVERIFY(view.window);readerSurfaceForTest(view.window)->setProperty("appearance",appearance);
        view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/multipage.pdf"));
        auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==3 && !reader->loading() && !reader->pendingCommands());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"showSidebar",Q_ARG(QVariant,"thumbnails")));
        QVERIFY(settleReaderViewport(view.window));
        QQuickItem *first=nullptr,*second=nullptr,*third=nullptr;
        QTRY_VERIFY((first=visualItem(view.window->contentItem(),"thumbnailSelection0"))
            && (second=visualItem(view.window->contentItem(),"thumbnailSelection1"))
            && (third=visualItem(view.window->contentItem(),"thumbnailSelection2")));
        readerSurfaceForTest(view.window)->setProperty("selectedPages",QVariantList{0,2});
        const auto center=second->mapToScene(QPointF(second->width()/2,second->height()/2)).toPoint();
        QTest::mouseClick(view.window,Qt::LeftButton,Qt::NoModifier,center);
        QTRY_COMPARE(readerSurfaceForTest(view.window)->property("currentPage").toInt(),1);
        QCOMPARE(readerSurfaceForTest(view.window)->property("selectedPages").toList(),QVariantList{1});
        QCOMPARE(QQmlProperty::read(first, "border.width").toInt(),0);
        QCOMPARE(QQmlProperty::read(second, "border.width").toInt(),2);
        QCOMPARE(QQmlProperty::read(third, "border.width").toInt(),0);
        auto *thirdButton=third->parentItem();QVERIFY(thirdButton);thirdButton->forceActiveFocus(Qt::TabFocusReason);
        QTest::keyClick(view.window,Qt::Key_Space);
        QTRY_COMPARE(readerSurfaceForTest(view.window)->property("currentPage").toInt(),2);
        QCOMPARE(readerSurfaceForTest(view.window)->property("selectedPages").toList(),QVariantList{2});
        QCOMPARE(QQmlProperty::read(second, "border.width").toInt(),0);
        QCOMPARE(QQmlProperty::read(third, "border.width").toInt(),2);
        // Reading navigation alone keeps the explicit page-operation selection,
        // like the Mac; it must not accidentally move a user's multi-page target.
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"navigate",Q_ARG(QVariant,0),Q_ARG(QVariant,0)));
        QCOMPARE(readerSurfaceForTest(view.window)->property("selectedPages").toList(),QVariantList{2});
    }

void ReaderChecks::sidePanelsUseDocumentWheelUnits_data() {
        QTest::addColumn<QString>("panel");
        QTest::newRow("thumbnails")<<QString("thumbnails");
        QTest::newRow("outline")<<QString("outline");
        QTest::newRow("bookmarks")<<QString("bookmarks");
        QTest::newRow("search")<<QString("search");
    }

void ReaderChecks::sidePanelsUseDocumentWheelUnits() {
        QFETCH(QString,panel);
        QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign).*"));
        const int previous=QGuiApplication::styleHints()->wheelScrollLines();
        const auto restore=qScopeGuard([&]{QGuiApplication::styleHints()->setWheelScrollLines(previous);});
        QGuiApplication::styleHints()->setWheelScrollLines(3);
        NativeCorpus::Viewer view;QVERIFY(view.window);
        view.workspace.openFile(QUrl::fromLocalFile(QCoreApplication::applicationDirPath()+"/fixtures/qt-nine-pages.pdf"));
        auto *reader=view.workspace.activeReader();
        QTRY_VERIFY(reader->pageCount()==9 && !reader->loading() && !reader->pendingCommands());
        QVERIFY(settleReaderViewport(view.window));readerSurfaceForTest(view.window)->setProperty("fitting",false);
        if(panel=="search")readerSurfaceForTest(view.window)->setProperty("searchVisible",true);
        else QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"showSidebar",Q_ARG(QVariant,panel)));
        const QString name=panel=="thumbnails"?"pagesSidebar":panel=="outline"?"outlineSidebar":
                           panel=="bookmarks"?"bookmarksSidebar":"searchResultList";
        QQuickItem *viewport=nullptr;
        QTRY_VERIFY((viewport=visualItem(view.window->contentItem(),name)) && viewport->isVisible() && viewport->height()>100);
        if(panel!="thumbnails") {
            QVariantList rows;
            for(int i=0;i<40;++i)rows.append(QVariantMap{{"title",QString("Public synthetic row %1").arg(i)},
                {"number",QString::number(i+1)},
                {"snippet","A public synthetic search result with text that can wrap."},{"page",i%9},{"depth",0}});
            if(panel=="outline") {
                auto *model=qobject_cast<OutlineSidebarModel *>(reader->outlineModel());QVERIFY(model);model->setEntries(rows);
            } else QVERIFY(QQmlProperty::write(viewport,"model",rows));
        }
        QTRY_VERIFY(viewport->property("contentHeight").toDouble()>viewport->height()+200);
        auto *drawer=visualItem(view.window->contentItem(),panel=="search"?"searchSidebarDrawer":"leftSidebarDrawer");QVERIFY(drawer);
        QTRY_VERIFY(!drawer->property("moving").toBool() && qAbs(drawer->property("reveal").toDouble()-1)<.000001);
        QVERIFY(settleReaderViewport(view.window));
        const auto position=[&]{return viewport->property("contentY").toDouble()-viewport->property("originY").toDouble();};
        auto *document=visualItem(view.window->contentItem(),"pageList");QVERIFY(document);
        const auto documentY=document->property("contentY"),zoom=readerSurfaceForTest(view.window)->property("zoom");
        const auto point=viewport->mapToScene(QPointF(viewport->width()/2,viewport->height()/2));
        QVERIFY(drawer->contains(drawer->mapFromScene(point)));
        const auto wheel=[&](QPoint pixel,QPoint angle) {
            QWheelEvent event(point,view.window->mapToGlobal(point.toPoint()),pixel,angle,
                              Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
            QGuiApplication::sendEvent(view.window,&event);
        };
        auto before=position();wheel({},QPoint(0,-120));
        QTRY_VERIFY2(qAbs(position()-before-75)<1.01,qPrintable(QString("Panel %1 moved %2").arg(panel).arg(position()-before)));
        before=position();wheel(QPoint(0,-17),QPoint(0,-120));
        QTRY_VERIFY(qAbs(position()-before-17)<1.01);
        const auto stopped=position();QTest::qWait(100);
        QVERIFY(qAbs(position()-stopped)<1.01);QVERIFY(!viewport->property("moving").toBool());
        QCOMPARE(readerSurfaceForTest(view.window)->property("zoom"),zoom);
        QVERIFY(qAbs(document->property("contentY").toDouble()-documentY.toDouble())<1.01);
        wheel({},QPoint(0,12000));
        QTRY_VERIFY(qAbs(position()+viewport->property("topMargin").toDouble())<1.01);
        wheel({},QPoint(0,-12000));
        if(panel=="thumbnails") {
            // Qt estimates unseen fractional-height rows. Check the visible final
            // thumbnail and its margin rather than that approximate atYEnd flag.
            auto *last=visualItem(viewport,"thumbnailContent8");QVERIFY(last);
            const auto frame=last->mapRectToItem(viewport,last->boundingRect());
            QVERIFY(frame.top()>=0 && frame.bottom()<=viewport->height());
            const auto gap=viewport->height()-frame.bottom();
            QVERIFY2(gap>=viewport->property("bottomMargin").toDouble()-1 && gap<=viewport->property("bottomMargin").toDouble()+8,
                qPrintable(QString("Last thumbnail bottom gap %1, margin %2").arg(gap).arg(viewport->property("bottomMargin").toDouble())));
        }else QTRY_VERIFY(viewport->property("atYEnd").toBool());
    }

void ReaderChecks::thumbnailsReduceSupersampledHairlinesBeforePublishing() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("synthetic-hairlines.pdf");
        {QPdfWriter pdf(path);pdf.setResolution(72);pdf.setPageSize(QPageSize(QSizeF(400,500),QPageSize::Point));pdf.setPageMargins(QMarginsF(0,0,0,0));
            QPainter painter(&pdf);QVERIFY(painter.isActive());painter.fillRect(QRectF(0,0,400,500),Qt::white);
            painter.setPen(QPen(Qt::black,.1));painter.drawLine(QPointF(40,100),QPointF(360,100));
            painter.setPen(QPen(Qt::black,.4));painter.drawLine(QPointF(40,200),QPointF(360,200));
            painter.setFont(QFont("DejaVu Serif",12));painter.drawText(QPointF(40,240),"Public fraction and footnote fixture");}
        ReaderController reader;reader.openFile(QUrl::fromLocalFile(path));
        QTRY_COMPARE(reader.pageCount(),1);QTRY_COMPARE(reader.pendingCommands(),0);
        constexpr double scale=.375;
        reader.requestPage(0,scale,true);QTRY_VERIFY(!reader.cachedPage(0,scale,true).isNull());
        const auto actual=reader.cachedPage(0,scale,true);
        QString error;const auto source=reader.renderSource();QVERIFY(source);
        const QRectF region(0,0,400,500);
        const auto direct=source->crop(0,region,scale,true,false,&error);
        const auto large=source->crop(0,region,scale*4,true,false,&error);
        QVERIFY2(error.isEmpty(),qPrintable(error));
        const auto expected=large.scaled(actual.size(),Qt::IgnoreAspectRatio,Qt::SmoothTransformation);
        QCOMPARE(actual,expected);QVERIFY(actual!=direct);
        const auto coverage=[](const QImage &image) {
            double ink=0;
            for(int y=35;y<41;++y)for(int x=25;x<125;++x)ink+=255-qGray(image.pixel(x,y));
            return ink;
        };
        qInfo()<<"hairline integrated coverage: direct"<<coverage(direct)<<"supersampled"<<coverage(actual);
        QVERIFY(coverage(actual)>0 && coverage(actual)<coverage(direct)*.8);
    }

void ReaderChecks::wholeWindowSurvivesTextureReplacementAndPageJump() {
        ReaderController reader;
        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("lyrapreview"),new NativeImageProvider);
        engine.rootContext()->setContextProperty("reader", &reader);
        engine.load(QUrl("qrc:/qml/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        reader.openFile(QUrl::fromLocalFile(QCoreApplication::applicationDirPath() + "/fixtures/qt-nine-pages.pdf"));
        QTRY_VERIFY_WITH_TIMEOUT(reader.completedRasters() > 0, 10000);
        QTRY_VERIFY_WITH_TIMEOUT(window->isSceneGraphInitialized(),10000);
        qInfo()<<"Qt test actual graphics:"<<window->rendererInterface()->graphicsApi();
        if(graphicsBackend=="vulkan" || (graphicsBackend.isEmpty() && qEnvironmentVariable("QSG_RHI_BACKEND")=="vulkan"))
            QCOMPARE(window->rendererInterface()->graphicsApi(),QSGRendererInterface::Vulkan);
        else if(graphicsBackend=="opengl")QCOMPARE(window->rendererInterface()->graphicsApi(),QSGRendererInterface::OpenGL);
        else if(graphicsBackend=="software")QCOMPARE(window->rendererInterface()->graphicsApi(),QSGRendererInterface::Software);
        QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);
        QTest::qWait(100); // Finish the initial asynchronous layout before testing anchored zoom.
        const auto before = reader.completedRasters();
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window), "zoomBy", Q_ARG(QVariant, 1.2)));
        QTRY_VERIFY_WITH_TIMEOUT(reader.completedRasters() > before, 10000);
        QTRY_VERIFY_WITH_TIMEOUT(visualItem(window->contentItem(),"pdfPage0") && visualItem(window->contentItem(),"pdfPage0")->property("refined").toBool(),10000);
        QTRY_COMPARE_WITH_TIMEOUT(reader.pendingRasters(),0,10000);
        QTest::qWait(150); // Give the scene graph time to replace its first texture.
        const auto frame = window->grabWindow();
        QVERIFY(!frame.isNull());
        // Check the rendered sidebar, not only its logical scroll position. A
        // backend-specific clip/translation error can hide its first two rows.
        auto *sidebar = window->findChild<QQuickItem *>("pagesSidebar");
        QVERIFY(sidebar);
        auto *current = sidebar->property("currentItem").value<QQuickItem *>();
        QVERIFY(current);
        auto *selection=visualItem(current,"thumbnailSelection0");
        QVERIFY(selection);
        const auto point = selection->mapToScene(QPointF(3, selection->height() / 2));
        const double sx = double(frame.width()) / window->width();
        const double sy = double(frame.height()) / window->height();
        const auto selected = frame.pixelColor(qRound(point.x() * sx), qRound(point.y() * sy));
        const auto following = frame.pixelColor(qRound(point.x() * sx),
            qRound((point.y() + current->height() + sidebar->property("spacing").toDouble()) * sy));
        QVERIFY2(selected != following, "The selected first page row must be visible in the captured frame");
        // Changing application appearance must repaint the chrome without
        // recoloring or rerasterizing the source PDF.
        auto *theme = window->findChild<QObject *>("lyraReaderTheme");
        QVERIFY(theme);
        QVERIFY(!theme->property("dark").toBool());
        const auto rastersBeforeAppearance = reader.completedRasters();
        QVERIFY(readerSurfaceForTest(window)->setProperty("appearance", "dark"));
        QTRY_VERIFY(theme->property("dark").toBool());
        QTest::qWait(150);
        const auto darkFrame = window->grabWindow();
        QVERIFY(!darkFrame.isNull());
        QVERIFY(frame.pixelColor(2, frame.height() / 2) != darkFrame.pixelColor(2, darkFrame.height() / 2));
        QCOMPARE(reader.completedRasters(), rastersBeforeAppearance);
        std::function<QQuickItem *(QQuickItem *)> findPage=[&](QQuickItem *item)->QQuickItem * {
            if(item->objectName()==QStringLiteral("pdfPage0"))return item;
            for(auto *child:item->childItems())if(auto *found=findPage(child))return found;
            return nullptr;
        };
        auto *page=findPage(window->contentItem());
        QVERIFY(page);
        auto *viewport=window->findChild<QQuickItem *>("pageList");
        QVERIFY(viewport);
        const auto sampleFrame=window->grabWindow();
        const auto visible=page->mapRectToScene(QRectF(0,0,page->width(),page->height()))
            .intersected(viewport->mapRectToScene(QRectF(0,0,viewport->width(),viewport->height())));
        const double sampleScaleX=double(sampleFrame.width())/window->width(),sampleScaleY=double(sampleFrame.height())/window->height();
        const QRect area=QRectF(visible.x()*sampleScaleX,visible.y()*sampleScaleY,visible.width()*sampleScaleX,visible.height()*sampleScaleY).toAlignedRect().intersected(sampleFrame.rect()).adjusted(4,4,-4,-4);
        int px=-1,py=-1;
        for(int y=area.top();y<area.bottom() && px<0;y+=8)for(int x=area.left();x<area.right();x+=8) {
            const auto c=sampleFrame.pixelColor(x,y);
            if(c.red()>252 && c.green()>252 && c.blue()>252){px=x;py=y;break;}
        }
        QVERIFY2(px>=0,"The visible PDF crop must contain paper for the display conversion check");
        const auto source=sampleFrame.pixelColor(px,py);
        for(const auto &mode: {QString("warm"),QString("night")}) {
            QVERIFY(readerSurfaceForTest(window)->setProperty("paperAppearance",mode));
            QTest::qWait(100);
            const auto paperFrame=window->grabWindow();
            const auto expected=PaperAppearance::displayColor(source,PaperAppearance::mode(mode));
            const auto actual=paperFrame.pixelColor(px,py);
            QVERIFY2(qAbs(actual.red()-expected.red())<=2 && qAbs(actual.green()-expected.green())<=2 && qAbs(actual.blue()-expected.blue())<=2,qPrintable(mode+": "+actual.name()+" expected "+expected.name()));
            QCOMPARE(reader.completedRasters(),rastersBeforeAppearance);
        }
        readerSurfaceForTest(window)->setProperty("paperAppearance","original");
        const auto snapshots = qEnvironmentVariable("LYRA_READER_CHECK_SNAPSHOTS");
        if (!snapshots.isEmpty()) {
            QVERIFY(frame.save(snapshots + "/lyrareader-light.png"));
            QVERIFY(darkFrame.save(snapshots + "/lyrareader-dark.png"));
        }
        readerSurfaceForTest(window)->setProperty("appearance", "light");
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window), "navigate", Q_ARG(QVariant, reader.pageCount() - 1), Q_ARG(QVariant, 0)));
        QTRY_COMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(), reader.pageCount() - 1);
        QTest::qWait(200);
        window->resize(720, 600);
        QVERIFY(!window->grabWindow().isNull());
    }

void ReaderChecks::realPdfRendersWithOwnedPixels() {
        ReaderController reader;
        QSignalSpy opened(&reader, &ReaderController::openFinished);
        reader.openFile(QUrl::fromLocalFile(root + "/tests/fixtures/text-page.pdf"));
        QVERIFY(opened.wait(10000));
        QVERIFY2(reader.error().isEmpty(), qPrintable(reader.error()));
        QVERIFY(reader.pageCount() > 0);
        QSignalSpy raster(&reader, &ReaderController::pageReady);
        reader.requestPage(0, 1.0);
        QVERIFY(raster.wait(10000));
        auto image = reader.cachedPage(0, 1.0);
        QVERIFY(!image.isNull());
        QVERIFY(image.width() > 100);
        // A real fixture has non-white ink, not merely a successfully allocated white page.
        bool ink = false;
        for (int y = 0; y < image.height() && !ink; y += 2)
            for (int x = 0; x < image.width(); x += 2)
                if (qGray(image.pixel(x, y)) < 200) { ink = true; break; }
        QVERIFY(ink);
        const auto before = reader.completedRasters();
        reader.requestPage(0, 1.0);
        QTest::qWait(150);
        QCOMPARE(reader.completedRasters(), before);
        // Switching documents drops the cache without invalidating a retained image.
        reader.openFile(QUrl::fromLocalFile(root + "/tests/fixtures/rotated.pdf"));
        QVERIFY(opened.wait(10000));
        QVERIFY(!image.isNull());
    }

void ReaderChecks::latestOpenWinsAndWindowsAreIndependent() {
        ReaderController first, second;
        QSignalSpy opened(&first, &ReaderController::openFinished);
        QSignalSpy otherOpened(&second, &ReaderController::openFinished);
        first.openFile(QUrl::fromLocalFile(root + "/tests/fixtures/multipage.pdf"));
        first.openFile(QUrl::fromLocalFile(root + "/tests/fixtures/text-page.pdf"));
        second.openFile(QUrl::fromLocalFile(root + "/tests/fixtures/multipage.pdf"));
        QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
        QTRY_COMPARE_WITH_TIMEOUT(otherOpened.count(), 1, 10000);
        QCOMPARE(first.pageCount(), 1);
        QVERIFY(second.pageCount() > first.pageCount());
        QCOMPARE(first.title(), QString("text-page.pdf"));
        QCOMPARE(second.title(), QString("multipage.pdf"));
    }

void ReaderChecks::badPathIsAnErrorAndClosingDuringWorkIsSafe() {
        ReaderController reader;
        QSignalSpy opened(&reader, &ReaderController::openFinished);
        reader.openFile(QUrl::fromLocalFile(root + "/tests/fixtures/not-present.pdf"));
        QVERIFY(opened.wait(10000));
        QVERIFY(!reader.error().isEmpty());
        QCOMPARE(reader.pageCount(), 0);
        auto *closing = new ReaderController;
        closing->openFile(QUrl::fromLocalFile(root + "/tests/fixtures/multipage.pdf"));
        delete closing;
        QTest::qWait(100);
    }

void ReaderChecks::multiplyHighlightPreservesBlackTextOnEveryBackend() {
        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("lyrapreview"),new NativeImageProvider);
        engine.load(QUrl("qrc:/tests/MultiplyCheck.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QTest::qWait(150);
        const auto image=window->grabWindow();
        QVERIFY(!image.isNull());
        const double sx=double(image.width())/window->width(),sy=double(image.height())/window->height();
        const auto paper=image.pixelColor(qRound(30*sx),qRound(40*sy));
        const auto ink=image.pixelColor(qRound(90*sx),qRound(40*sy));
        QVERIFY2(paper.red()>245 && paper.green()>245 && paper.blue()>115 && paper.blue()<140,qPrintable(paper.name()));
        QVERIFY2(ink.red()<3 && ink.green()<3 && ink.blue()<3,qPrintable(ink.name()));
        // Updating an unrelated item must not multiply the unchanged highlight
        // onto an already tinted backing store outside the software dirty clip.
        for(int i=0;i<12;++i){window->setProperty("pulse",double(i%2));QTest::qWait(16);const auto frame=window->grabWindow();QCOMPARE(frame.pixelColor(qRound(30*sx),qRound(40*sy)),paper);QCOMPARE(frame.pixelColor(qRound(90*sx),qRound(40*sy)),ink);}
    }

void ReaderChecks::liveTextSelectionPreservesInkAndMarkupUsesTheSameContinuousLine() {
        QTemporaryDir scratch;
        const auto path=scratch.filePath("selected-line.pdf");
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        NativeCorpus::Viewer view;
        auto *window=view.window;
        QVERIFY(window);
        readerSurfaceForTest(window)->setProperty("appearance","light");
        readerSurfaceForTest(window)->setProperty("paperAppearance","original");
        view.workspace.openFile(QUrl::fromLocalFile(path));
        auto *reader=view.workspace.activeReader();
        QTRY_VERIFY_WITH_TIMEOUT(reader->pageCount()==1 && !reader->pendingCommands(),10000);
        QVERIFY(settleReaderViewport(window));
        reader->requestText(0);
        QTRY_VERIFY_WITH_TIMEOUT(reader->textPages().contains("0"),10000);
        QQuickItem *page=nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((page=visualItem(window->contentItem(),"pdfPage0")) && page->property("texturesReady").toBool(),10000);
        auto *paint=visualItem(window->contentItem(),"paperTextSelection");
        QVERIFY(paint);
        const auto chars=reader->textPages().value("0").toMap().value("chars").toList();
        QString text;
        for(const auto &c:chars) {
            const auto u=c.toMap().value("unicode").toUInt();
            text.append(u<128 ? QChar(u) : QChar(0xfffd));
        }
        const QString phrase="The quick brown fox";
        const int start=int(text.indexOf(phrase)),end=start+int(phrase.size())-1;
        QVERIFY(start>=0);
        const auto map=[](const QVariant &v) {
            return v.metaType()==QMetaType::fromType<QJSValue>() ? v.value<QJSValue>().toVariant().toMap() : v.toMap();
        };
        const auto selectedRange=QVariantMap{{"page",0},{"start",end},{"end",start}};
        const auto plain=window->grabWindow();
        QVERIFY(!plain.isNull());
        const auto zoom=readerSurfaceForTest(window)->property("zoom").toDouble();
        const auto glyphCenter=[&](int index) {
            const auto glyph=chars.at(index).toMap();
            return page->mapToScene(QPointF((glyph.value("x_pt").toDouble()+glyph.value("width_pt").toDouble()/2)*zoom,
                                           (glyph.value("y_pt").toDouble()+glyph.value("height_pt").toDouble()/2)*zoom)).toPoint();
        };
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,glyphCenter(end));
        QTest::mouseMove(window,glyphCenter(start),20);
        QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,glyphCenter(start));
        QTRY_VERIFY(paint->isVisible());
        QCOMPARE(map(readerSurfaceForTest(window)->property("selection")),selectedRange);
        const auto selection=readerSurfaceForTest(paint)->property("annotations").toList().first().toMap();
        const auto quadList=selection.value("quads").toList();
        QCOMPARE(quadList.size(),1);
        const auto bounds=quadList.first().toMap();
        const QRectF rect=page->mapRectToScene(QRectF(bounds.value("x").toDouble()*zoom,bounds.value("y").toDouble()*zoom,
                                      bounds.value("width").toDouble()*zoom,bounds.value("height").toDouble()*zoom));
        const double sx=double(plain.width())/window->width(),sy=double(plain.height())/window->height();
        const QRect pixels=QRectF(rect.x()*sx,rect.y()*sy,rect.width()*sx,rect.height()*sy).toAlignedRect().adjusted(1,1,-1,-1);
        QVERIFY(plain.rect().contains(pixels));
        QPoint whitePixel(-1,-1);
        for(int y=pixels.top();y<=pixels.bottom() && whitePixel.x()<0;++y)
            for(int x=pixels.left();x<=pixels.right();++x)
                if(qGray(plain.pixel(x,y))>250){whitePixel=QPoint(x,y);break;}
        QVERIFY(pixels.contains(whitePixel));
        const auto readPixels=[&](const QImage &before,const QImage &after,bool night) {
            if(after.size()!=before.size())return false;
            int ink=0,paper=0;
            for(int y=pixels.top();y<=pixels.bottom();++y)for(int x=pixels.left();x<=pixels.right();++x) {
                const auto a=before.pixelColor(x,y),b=after.pixelColor(x,y);
                if(night ? qGray(a.rgb())>185 : qGray(a.rgb())<32) {
                    // At a fractional zoom the raster may contain only antialiased gray
                    // strokes. Dark ink may darken under Multiply, but must not lighten.
                    if(night ? (b.red()>=a.red()-2 && b.green()>=a.green()-2 && b.blue()>=a.blue()-2)
                             : (b.red()<=a.red()+2 && b.green()<=a.green()+2 && b.blue()<=a.blue()+2))++ink;
                } else if(night ? (qGray(a.rgb())<40 && qGray(b.rgb())>qGray(a.rgb())+10)
                                : (qGray(a.rgb())>250 && b.blue()<a.blue()-15))++paper;
            }
            return ink>5 && paper>10;
        };
        const auto capture=qEnvironmentVariable("LYRA_READER_QT_UI_CAPTURE");
        if(!capture.isEmpty()){
            QTest::qWait(80);
            QVERIFY(plain.save(capture+"/selection-plain.png"));
            QVERIFY(window->grabWindow().save(capture+"/text-selection.png"));
            qInfo()<<"Selection sample in pixels"<<pixels<<"rgba"<<selection.value("color")<<"paint"<<paint->mapRectToScene(paint->boundingRect());
        }
        QTRY_VERIFY(readPixels(plain,window->grabWindow(),false));
        readerSurfaceForTest(window)->setProperty("selection",QVariant());
        readerSurfaceForTest(window)->setProperty("paperAppearance","night");
        QImage dark;
        QTRY_VERIFY(!(dark=window->grabWindow()).isNull() && qGray(dark.pixel(whitePixel))<60);
        readerSurfaceForTest(window)->setProperty("selection",selectedRange);
        QTRY_VERIFY(readPixels(dark,window->grabWindow(),true));
        readerSurfaceForTest(window)->setProperty("selection",QVariant());
        readerSurfaceForTest(window)->setProperty("paperAppearance","original");
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setSecondaryRow",Q_ARG(QVariant,"annotate"),Q_ARG(QVariant,false)));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setAnnotationTool",Q_ARG(QVariant,"highlight")));
        readerSurfaceForTest(window)->setProperty("selection",selectedRange);
        const auto live=readerSurfaceForTest(paint)->property("annotations").toList().first().toMap();
        QCOMPARE(live.value("kind").toString(),QString("highlight"));
        QCOMPARE(live.value("color").toString(),readerSurfaceForTest(window)->property("markupColor").toString());
        QCOMPARE(live.value("quads").toList(),quadList);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"selectionFinished"));
        QCOMPARE(readerSurfaceForTest(paint)->property("annotations").toList().first().toMap(),live);
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));
        const auto marks=reader->data().value("marks").toMap().value("annotations").toList();
        QCOMPARE(marks.size(),1);
        QCOMPARE(marks.first().toMap().value("quads").toList().size(),1);
        QVERIFY(!paint->isVisible());
        QVERIFY(map(readerSurfaceForTest(window)->property("selectedAnnotation")).isEmpty());
        auto *rows=visualItem(window->contentItem(),"secondaryTools");
        QVERIFY(rows);
        QTRY_COMPARE(rows->height(),46.0);
        if(!capture.isEmpty())QVERIFY(window->grabWindow().save(capture+"/continuous-highlight.png"));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"saveDocument",Q_ARG(QVariant,false)));
        QTRY_VERIFY_WITH_TIMEOUT(!reader->pendingCommands() && !reader->hasUnsavedChanges(),15000);
        ReaderController reopened;
        reopened.openFile(QUrl::fromLocalFile(path));
        QTRY_VERIFY_WITH_TIMEOUT(reopened.pageCount()==1 && !reopened.pendingCommands(),10000);
        const auto saved=reopened.data().value("annotations").toList();
        QCOMPARE(saved.size(),1);
        const auto savedQuads=saved.first().toMap().value("quads").toList();
        QCOMPARE(savedQuads.size(),1);
        QVERIFY(qAbs(saved.first().toMap().value("opacity").toDouble()-82.0/255)<.001);
        QVERIFY(map(readerSurfaceForTest(window)->property("selection")).isEmpty());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setAnnotationTool",Q_ARG(QVariant,"select")));
        QVERIFY(settleReaderViewport(window));
        QTRY_VERIFY_WITH_TIMEOUT((page=visualItem(window->contentItem(),"pdfPage0")) && page->property("texturesReady").toBool(),10000);
        const auto next = int(text.indexOf("jumps",end));
        QVERIFY(next > end);
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,glyphCenter(next));
        QTest::mouseMove(window,glyphCenter(next+4),20);
        QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,glyphCenter(next+4));
        const QVariantMap expected{{"page",0},{"start",next},{"end",next+4}};
        QTRY_COMPARE(map(readerSurfaceForTest(window)->property("selection")),expected);
        const auto savedRect=savedQuads.first().toMap();
        QVERIFY(qAbs(savedRect.value("width_pt").toDouble()-bounds.value("width").toDouble())<0.05);
    }

void ReaderChecks::printingUsesImmutableEditedPagesAndKeepsTheSourceUntouched_data() {
        QTest::addColumn<bool>("showProgress");
        QTest::newRow("without-progress") << false;
        QTest::newRow("visible-progress") << true;
    }

void ReaderChecks::printingUsesImmutableEditedPagesAndKeepsTheSourceUntouched() {
        QFETCH(bool,showProgress);
        QTemporaryDir scratch;
        QVERIFY(scratch.isValid());
        const auto path=scratch.path()+"/original.pdf",output=scratch.path()+"/printed.pdf";
        QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",path));
        QFile originalFile(path);QVERIFY(originalFile.open(QIODevice::ReadOnly));const auto original=originalFile.readAll();originalFile.close();
        ReaderController reader;
        reader.openFile(QUrl::fromLocalFile(path));
        QTRY_COMPARE_WITH_TIMEOUT(reader.pageCount(),3,10000);
        QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);
        reader.submit("mark_create",{{"entry",QVariantMap{{"kind","highlight"},{"page",0},{"start",0},{"end",3},{"color","#FFFF0080"},{"note","Print test"}}}});
        QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);
        auto printer=std::make_shared<QPrinter>(QPrinter::HighResolution);
        printer->setOutputFormat(QPrinter::PdfFormat);
        printer->setOutputFileName(output);
        printer->setFromTo(1,2);
        printer->setPrintRange(QPrinter::PageRange);
        bool done=false;QString printError;
        PdfPrintJob::start(reader.documentHandle(),reader.pages(),printer,0,[&](QString error){printError=error;done=true;},showProgress);
        reader.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));
        QTRY_VERIFY_WITH_TIMEOUT(done,20000);
        QVERIFY2(printError.isEmpty(),qPrintable(printError));
        QVERIFY(originalFile.open(QIODevice::ReadOnly));QCOMPARE(originalFile.readAll(),original);
        ReaderController printed;
        printed.openFile(QUrl::fromLocalFile(output));
        QTRY_COMPARE_WITH_TIMEOUT(printed.pageCount(),2,10000);
        QTRY_COMPARE_WITH_TIMEOUT(printed.pendingCommands(),0,10000);
        printed.requestPage(0,1);
        QTRY_VERIFY_WITH_TIMEOUT(!printed.cachedPage(0,1).isNull(),10000);
        const auto raster=printed.cachedPage(0,1);
        bool ink=false,yellow=false;
        for(int y=0;y<raster.height();++y)for(int x=0;x<raster.width();++x){const auto c=raster.pixelColor(x,y);if(c.red()<80&&c.green()<80&&c.blue()<80)ink=true;if(c.red()>180&&c.green()>180&&c.blue()<180)yellow=true;}
        QVERIFY(ink);QVERIFY(yellow);
    }

void ReaderChecks::typedSignaturesUseInstalledFontsAndOnlyPlaceAfterConfirmation() {
        ReaderController renderer;const auto fonts=renderer.signatureFonts();QVERIFY(!fonts.isEmpty());
        QVERIFY(renderer.typedSignatureImage(" ",fonts.first()).contains("error"));
        QVERIFY(renderer.typedSignatureImage(QString(257,'a'),fonts.first()).contains("error"));
        QVERIFY(renderer.typedSignatureImage("A\nB",fonts.first()).contains("error"));
        QVERIFY(renderer.typedSignatureImage("A","NoSuchSignatureFont").contains("error"));
        const auto artwork=renderer.typedSignatureImage("Dana Example",fonts.first());QVERIFY2(!artwork.contains("error"),qPrintable(artwork.value("error").toString()));
        QImage expected;QVERIFY(expected.loadFromData(QByteArray::fromBase64(artwork.value("image").toByteArray())));QVERIFY(expected.width()<=2048 && expected.height()<=512);int ink=0,clear=0;for(int y=0;y<expected.height();++y)for(int x=0;x<expected.width();++x){const auto c=expected.pixelColor(x,y);if(c.alpha()==0)++clear;else if(c.red()<80 && c.green()<80 && c.blue()<80)++ink;}QVERIFY(ink>10 && clear>10);
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/typed-signature.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        WorkspaceController workspace;QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);if(qEnvironmentVariableIsSet("LYRA_READER_TYPED_SIGNATURE_DARK"))readerSurfaceForTest(window)->setProperty("appearance","dark");workspace.openFile(QUrl::fromLocalFile(path));auto *reader=workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setFillTool",Q_ARG(QVariant,"signature")));auto *typeButton=visualItem(window->contentItem(),"typeSignatureButton");QVERIFY(typeButton);QTRY_VERIFY(typeButton->isVisible());QVERIFY(QMetaObject::invokeMethod(typeButton,"clicked"));auto *dialog=window->findChild<QObject *>("typedSignatureDialog");QVERIFY(dialog);QTRY_VERIFY(dialog->property("opened").toBool());auto *name=window->findChild<QObject *>("typedSignatureName");auto *place=visualItem(window->contentItem(),"placeTypedSignature");QVERIFY(name && place);QVERIFY(!place->isEnabled());name->setProperty("text","Dana Example");QTRY_VERIFY(dialog->property("canPlace").toBool());name->setProperty("text","Dana Changed");QVERIFY(!dialog->property("canPlace").toBool());QVERIFY(!place->isEnabled());name->setProperty("text","Dana Example");auto *fontChoice=window->findChild<QObject *>("typedSignatureFont");QVERIFY(fontChoice);if(fonts.size()>1){fontChoice->setProperty("currentIndex",1);QVERIFY(!dialog->property("canPlace").toBool());fontChoice->setProperty("currentIndex",0);}QTRY_VERIFY(dialog->property("canPlace").toBool());QVERIFY(!reader->hasUnsavedChanges());
        const auto evidence=qEnvironmentVariable("LYRA_READER_TYPED_SIGNATURE_SNAPSHOT");if(!evidence.isEmpty()){QTest::qWait(100);QVERIFY(window->grabWindow().save(evidence));}
        QVERIFY(QMetaObject::invokeMethod(place,"clicked"));QTRY_VERIFY(!dialog->property("visible").toBool());QTRY_COMPARE(readerSurfaceForTest(window)->property("annotationTool").toString(),QString("signature"));
        const auto map=[](const QVariant &v){return v.metaType()==QMetaType::fromType<QJSValue>() ? v.value<QJSValue>().toVariant().toMap() : v.toMap();};const auto pending=map(readerSurfaceForTest(window)->property("pendingSignatureImage"));QCOMPARE(pending.value("image"),artwork.value("image"));QVERIFY(!reader->hasUnsavedChanges());
        // Cancelling a later chooser keeps the signature that was already armed.
        QVERIFY(QMetaObject::invokeMethod(typeButton,"clicked"));QTRY_VERIFY(dialog->property("opened").toBool());QVERIFY(QMetaObject::invokeMethod(dialog,"reject"));QTRY_VERIFY(!dialog->property("visible").toBool());QCOMPARE(map(readerSurfaceForTest(window)->property("pendingSignatureImage")).value("image"),pending.value("image"));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"pageClicked",Q_ARG(QVariant,0),Q_ARG(QVariant,200),Q_ARG(QVariant,450),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);const auto entries=[&]{return reader->data().value("marks").toMap().value("annotations").toList();};QTRY_COMPARE(entries().size(),1);QCOMPARE(entries().first().toMap().value("kind").toString(),QString("signature"));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"undo"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QTRY_COMPARE(entries().size(),0);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"redo"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QTRY_COMPARE(entries().size(),1);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"saveDocument",Q_ARG(QVariant,false)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);QTRY_VERIFY_WITH_TIMEOUT(!reader->hasUnsavedChanges(),15000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));ReaderController reopened;reopened.openFile(QUrl::fromLocalFile(path));QTRY_COMPARE_WITH_TIMEOUT(reopened.pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reopened.pendingCommands(),0,10000);const auto saved=reopened.data().value("annotations").toList();QCOMPARE(saved.size(),1);QCOMPARE(saved.first().toMap().value("kind").toString(),QString("stamp"));QImage recovered;QVERIFY(recovered.loadFromData(QByteArray::fromBase64(saved.first().toMap().value("stamp").toMap().value("image").toByteArray())));QCOMPARE(recovered.convertToFormat(QImage::Format_RGBA8888),expected.convertToFormat(QImage::Format_RGBA8888));
        // A late confirmation cannot place the name into a new document reusing this reader.
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"clearFillTool"));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setFillTool",Q_ARG(QVariant,"signature")));QVERIFY(QMetaObject::invokeMethod(typeButton,"clicked"));QTRY_VERIFY(dialog->property("opened").toBool());name->setProperty("text","Dana Example");QTRY_VERIFY(dialog->property("canPlace").toBool());reader->openFile(QUrl::fromLocalFile(root+"/tests/fixtures/multipage.pdf"));QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),3,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QTRY_VERIFY(!dialog->property("canPlace").toBool());QVERIFY(!place->isEnabled());QVERIFY(QMetaObject::invokeMethod(dialog,"accept"));QTRY_VERIFY(!dialog->property("visible").toBool());QVERIFY(readerSurfaceForTest(window)->property("annotationTool").toString()!="signature");QVERIFY(!reader->hasUnsavedChanges());
    }

void ReaderChecks::drawnSignaturesKeepMultipleVectorPathsInOneUndoAndSavedInk() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/drawn.pdf";
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);
        if(qEnvironmentVariableIsSet("LYRA_READER_DRAWN_DARK_NARROW")){readerSurfaceForTest(view.window)->setProperty("appearance","dark");view.window->resize(700,600);}
        view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"setFillTool",Q_ARG(QVariant,"signature")));
        auto *draw=visualItem(view.window->contentItem(),"drawSignatureButton");QVERIFY(draw);QVERIFY(QMetaObject::invokeMethod(draw,"clicked"));
        auto *dialog=view.window->findChild<QObject *>("drawnSignatureDialog");auto *pad=visualItem(view.window->contentItem(),"signaturePad");auto *pointer=visualItem(view.window->contentItem(),"signaturePadPointer");
        QVERIFY(dialog && pad && pointer);QTRY_VERIFY(dialog->property("opened").toBool());
        const auto point=[&](int x,int y){return pointer->mapToScene(QPointF(x,y)).toPoint();};
        QTest::mouseClick(view.window,Qt::LeftButton,Qt::NoModifier,point(20,30));QVERIFY(!dialog->property("canPlace").toBool());
        QTest::mousePress(view.window,Qt::LeftButton,Qt::NoModifier,point(20,30));QTRY_VERIFY(pointer->property("pressed").toBool());
        QTest::mouseMove(view.window,point(100,60),20);QTest::mouseMove(view.window,point(180,25),20);QTest::mouseRelease(view.window,Qt::LeftButton,Qt::NoModifier,point(180,25),20);QTRY_COMPARE(pad->property("pointCount").toInt(),3);
        QTest::mousePress(view.window,Qt::LeftButton,Qt::NoModifier,point(40,110));QTRY_VERIFY(pointer->property("pressed").toBool());QTest::mouseMove(view.window,point(160,110),20);QTest::mouseRelease(view.window,Qt::LeftButton,Qt::NoModifier,point(160,110),20);QTRY_COMPARE(pad->property("pointCount").toInt(),5);
        QTRY_VERIFY(dialog->property("canPlace").toBool());
        if(!qEnvironmentVariableIsEmpty("LYRA_READER_DRAWN_SNAPSHOT")){QTest::qWait(50);QVERIFY(view.window->grabWindow().save(qEnvironmentVariable("LYRA_READER_DRAWN_SNAPSHOT")));}
        QVERIFY(QMetaObject::invokeMethod(dialog,"accept"));QTRY_VERIFY(!dialog->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"pageClicked",Q_ARG(QVariant,0),Q_ARG(QVariant,200),Q_ARG(QVariant,400),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        const auto entries=[&]{return reader->data().value("marks").toMap().value("annotations").toList();};
        QTRY_COMPARE(entries().size(),1);const auto ink=entries().first().toMap();const auto paths=ink.value("paths").toList();
        QCOMPARE(ink.value("kind").toString(),QString("ink"));QVERIFY(!ink.contains("image"));QCOMPARE(paths.size(),2);QCOMPARE(paths[0].toList().size(),3);QCOMPARE(paths[1].toList().size(),2);
        const auto rules=reader->data().value("annotation_rules").toMap();QCOMPARE(ink.value("strokeWidth").toDouble(),rules.value("default_stroke_width_pt").toDouble());
        const auto rect=ink.value("rect").toMap();QCOMPARE(rect.value("height").toDouble(),rules.value("default_signature_height_pt").toDouble());
        QVERIFY(paths[0].toList()[1].toMap().value("y").toDouble()>paths[0].toList()[0].toMap().value("y").toDouble());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"undo"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QCOMPARE(entries().size(),0);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"redo"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QCOMPARE(entries().size(),1);QCOMPARE(entries().first().toMap().value("paths"),ink.value("paths"));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"saveDocument",Q_ARG(QVariant,false)));QTRY_VERIFY_WITH_TIMEOUT(!reader->hasUnsavedChanges() && reader->pendingCommands()==0,15000);
        ReaderController saved;saved.openFile(QUrl::fromLocalFile(path));QTRY_COMPARE_WITH_TIMEOUT(saved.pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(saved.pendingCommands(),0,10000);
        const auto annotations=saved.data().value("annotations").toList();QCOMPARE(annotations.size(),1);const auto fileInk=annotations.first().toMap();QCOMPARE(fileInk.value("kind").toString(),QString("ink"));QCOMPARE(fileInk.value("ink_paths").toList().size(),2);
    }

void ReaderChecks::drawnSignatureCancelClearAndSameUrlReopenCannotPlaceOldStrokes() {
        NativeCorpus::Viewer view;QVERIFY(view.window);const auto url=QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf");view.workspace.openFile(url);auto *reader=view.workspace.activeReader();
        QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"setFillTool",Q_ARG(QVariant,"signature")));auto *draw=visualItem(view.window->contentItem(),"drawSignatureButton");QVERIFY(draw);
        QVERIFY(QMetaObject::invokeMethod(draw,"clicked"));auto *dialog=view.window->findChild<QObject *>("drawnSignatureDialog");auto *pointer=visualItem(view.window->contentItem(),"signaturePadPointer");auto *clear=visualItem(view.window->contentItem(),"clearDrawnSignature");QVERIFY(dialog && pointer && clear);QTRY_VERIFY(dialog->property("opened").toBool());
        const auto stroke=[&]{QTest::mousePress(view.window,Qt::LeftButton,Qt::NoModifier,pointer->mapToScene(QPointF(20,50)).toPoint());QTest::mouseMove(view.window,pointer->mapToScene(QPointF(100,50)).toPoint(),20);QTest::mouseRelease(view.window,Qt::LeftButton,Qt::NoModifier,pointer->mapToScene(QPointF(100,50)).toPoint(),20);};
        auto *pad=visualItem(view.window->contentItem(),"signaturePad");QVERIFY(pad);const auto rules=reader->data().value("annotation_rules").toMap();auto limited=rules;limited["max_ink_points"]=2;limited["max_ink_paths"]=1;QVERIFY(QQmlProperty(pad,"rules").write(limited));QCOMPARE(pad->property("pointLimit").toInt(),2);QCOMPARE(pad->property("pathLimit").toInt(),1);
        stroke();QCOMPARE(pad->property("pointCount").toInt(),2);QCOMPARE(pad->property("pointLimit").toInt(),2);stroke();QVERIFY(pad->property("limitReached").toBool());QCOMPARE(pad->property("pointCount").toInt(),2);QVERIFY(QMetaObject::invokeMethod(clear,"clicked"));
        QTest::mousePress(view.window,Qt::LeftButton,Qt::NoModifier,pointer->mapToScene(QPointF(20,50)).toPoint());QTest::mouseMove(view.window,pointer->mapToScene(QPointF(60,50)).toPoint(),20);QTest::mouseMove(view.window,pointer->mapToScene(QPointF(100,50)).toPoint(),20);QTest::mouseRelease(view.window,Qt::LeftButton,Qt::NoModifier,pointer->mapToScene(QPointF(100,50)).toPoint(),20);QVERIFY(pad->property("limitReached").toBool());QCOMPARE(pad->property("pointCount").toInt(),2);QVERIFY(QMetaObject::invokeMethod(clear,"clicked"));pad->setProperty("rules",rules);
        stroke();QTRY_VERIFY(dialog->property("canPlace").toBool());QVERIFY(QMetaObject::invokeMethod(clear,"clicked"));QVERIFY(!dialog->property("canPlace").toBool());stroke();QVERIFY(QMetaObject::invokeMethod(dialog,"reject"));QTRY_VERIFY(!dialog->property("visible").toBool());QVERIFY(!reader->hasUnsavedChanges());QVERIFY(readerSurfaceForTest(view.window)->property("pendingDrawnSignature").isNull());
        QVERIFY(QMetaObject::invokeMethod(draw,"clicked"));QTRY_VERIFY(dialog->property("opened").toBool());stroke();QTRY_VERIFY(dialog->property("canPlace").toBool());reader->openFile(url);QTRY_VERIFY_WITH_TIMEOUT(!reader->loading() && reader->pendingCommands()==0 && reader->pageCount()==1,10000);QVERIFY(!dialog->property("canPlace").toBool());QVERIFY(QMetaObject::invokeMethod(dialog,"accept"));QVERIFY(readerSurfaceForTest(view.window)->property("pendingDrawnSignature").isNull());
        QVERIFY(QMetaObject::invokeMethod(draw,"clicked"));QTRY_VERIFY(dialog->property("opened").toBool());stroke();QTRY_VERIFY(dialog->property("canPlace").toBool());QVERIFY(QMetaObject::invokeMethod(dialog,"accept"));QTRY_VERIFY(!dialog->property("visible").toBool());reader->openFile(url);QTRY_VERIFY_WITH_TIMEOUT(!reader->loading() && reader->pendingCommands()==0 && reader->pageCount()==1,10000);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"pageClicked",Q_ARG(QVariant,0),Q_ARG(QVariant,200),Q_ARG(QVariant,400),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));QVERIFY(!reader->hasUnsavedChanges());QVERIFY(readerSurfaceForTest(view.window)->property("pendingDrawnSignature").isNull());
    }

void ReaderChecks::pictureSizesUseSharedDefaultsAndStalePickersCannotArmANewGeneration() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/pictures.pdf",imagePath=scratch.path()+"/picture.png";QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));QImage image(64,32,QImage::Format_RGBA8888);image.fill(QColor(240,20,40,128));QVERIFY(image.save(imagePath));QFile original(path);QVERIFY(original.open(QIODevice::ReadOnly));const auto before=original.readAll();original.close();
        NativeCorpus::Viewer view;QVERIFY(view.window);if(qEnvironmentVariableIsSet("LYRA_READER_PICTURE_DARK_NARROW")){readerSurfaceForTest(view.window)->setProperty("appearance","dark");view.window->resize(860,640);}view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QTRY_VERIFY(!readerSurfaceForTest(view.window)->property("positionRestoring").toBool());
        const auto rules=reader->data().value("annotation_rules").toMap();QCOMPARE(rules.value("default_picture_height_pt").toDouble(),140.0);QCOMPARE(rules.value("default_signature_height_pt").toDouble(),64.0);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"setSecondaryRow",Q_ARG(QVariant,"fill"),Q_ARG(QVariant,true)));auto *button=visualItem(view.window->contentItem(),"fillToolimage"),*sizes=visualItem(view.window->contentItem(),"fillPictureSize");auto *picker=view.window->findChild<QObject *>("signatureImagePicker");QVERIFY(button && sizes && picker);
        auto entries=[&]{return reader->data().value("marks").toMap().value("annotations").toList();};
        for(int i=0;i<3;++i) {
            QVERIFY(QMetaObject::invokeMethod(button,"clicked"));QTRY_VERIFY(picker->property("visible").toBool());QVERIFY(picker->setProperty("currentFile",QUrl::fromLocalFile(imagePath)));QTRY_COMPARE(picker->property("selectedFile").toUrl(),QUrl::fromLocalFile(imagePath));QVERIFY(QMetaObject::invokeMethod(picker,"accepted"));QVERIFY(QMetaObject::invokeMethod(picker,"close"));QTRY_VERIFY(!picker->property("visible").toBool());QTRY_VERIFY2(readerSurfaceForTest(view.window)->property("annotationTool").toString()=="signature",qPrintable(readerSurfaceForTest(view.window)->property("operationStatus").toString()));QCOMPARE(readerSurfaceForTest(view.window)->property("fillTool").toString(),QString("image"));QTRY_VERIFY(sizes->isVisible());sizes->setProperty("currentIndex",i);QVERIFY(QMetaObject::invokeMethod(sizes,"activated",Q_ARG(int,i)));
            const double height=i==0 ? 80 : i==1 ? rules.value("default_picture_height_pt").toDouble() : 220;
            if(i==2 && !qEnvironmentVariableIsEmpty("LYRA_READER_PICTURE_SNAPSHOT")){auto *preview=visualItem(view.window->contentItem(),"fillPicturePreview");QVERIFY(preview);QTRY_COMPARE(preview->property("status").toInt(),1);QVERIFY(view.window->grabWindow().save(qEnvironmentVariable("LYRA_READER_PICTURE_SNAPSHOT")));}
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"pageClicked",Q_ARG(QVariant,0),Q_ARG(QVariant,200),Q_ARG(QVariant,400),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QTRY_VERIFY2(entries().size()==i+1,qPrintable(reader->error()+" | "+readerSurfaceForTest(view.window)->property("operationStatus").toString()));const auto entry=entries()[i].toMap(),rect=entry.value("rect").toMap();QCOMPARE(entry.value("kind").toString(),QString("signature"));QCOMPARE(entry.value("stampStyle").toString(),QString("image"));QCOMPARE(rect.value("height").toDouble(),height);QCOMPARE(rect.value("width").toDouble(),height*2);
        }
        QVERIFY(original.open(QIODevice::ReadOnly));QCOMPARE(original.readAll(),before);original.close();QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"undo"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QCOMPARE(entries().size(),2);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"redo"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QCOMPARE(entries().size(),3);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"saveDocument",Q_ARG(QVariant,false)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);QTRY_VERIFY_WITH_TIMEOUT(!reader->hasUnsavedChanges(),15000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QCOMPARE(reader->data().value("annotation_rules").toMap(),rules);
        ReaderController saved;saved.openFile(QUrl::fromLocalFile(path));QTRY_COMPARE_WITH_TIMEOUT(saved.pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(saved.pendingCommands(),0,10000);const auto file=saved.data().value("annotations").toList();QCOMPARE(file.size(),3);for(const auto &value:file){QImage pixels;QVERIFY(pixels.loadFromData(QByteArray::fromBase64(value.toMap().value("stamp").toMap().value("image").toByteArray())));QCOMPARE(pixels.size(),image.size());QVERIFY(pixels.pixelColor(0,0).alpha()<255);}
        QVERIFY(QMetaObject::invokeMethod(button,"clicked"));QTRY_VERIFY(picker->property("visible").toBool());const auto epoch=reader->documentGeneration();reader->openFile(QUrl::fromLocalFile(path));QTRY_VERIFY_WITH_TIMEOUT(!reader->loading() && reader->pendingCommands()==0 && reader->pageCount()==1,10000);QVERIFY(reader->documentGeneration()!=epoch);QVERIFY(picker->setProperty("currentFile",QUrl::fromLocalFile(imagePath)));QVERIFY(QMetaObject::invokeMethod(picker,"accepted"));QVERIFY(QMetaObject::invokeMethod(picker,"close"));QTRY_VERIFY(!picker->property("visible").toBool());QVERIFY(readerSurfaceForTest(view.window)->property("annotationTool").toString()!="signature");QVERIFY(!reader->hasUnsavedChanges());
    }

void ReaderChecks::typedSignatureConfirmationIsBoundBeforeOpeningAndRejectsSameUrlReopens() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/typed-reopen.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"setFillTool",Q_ARG(QVariant,"signature")));auto *type=visualItem(view.window->contentItem(),"typeSignatureButton");QVERIFY(type);QVERIFY(QMetaObject::invokeMethod(type,"clicked"));auto *dialog=view.window->findChild<QObject *>("typedSignatureDialog"),*name=view.window->findChild<QObject *>("typedSignatureName");QVERIFY(dialog && name);QTRY_VERIFY(dialog->property("opened").toBool());name->setProperty("text","Dana Example");QTRY_VERIFY(dialog->property("canPlace").toBool());const auto epoch=reader->documentGeneration();reader->openFile(QUrl::fromLocalFile(path));QTRY_VERIFY_WITH_TIMEOUT(!reader->loading() && reader->pendingCommands()==0 && reader->pageCount()==1,10000);QVERIFY(reader->documentGeneration()!=epoch);QTRY_VERIFY(!dialog->property("canPlace").toBool());QVERIFY(QMetaObject::invokeMethod(dialog,"accept"));QVERIFY(readerSurfaceForTest(view.window)->property("annotationTool").toString()!="signature");QVERIFY(!reader->hasUnsavedChanges());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"clearFillTool"));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"setFillTool",Q_ARG(QVariant,"signature")));QVERIFY(QMetaObject::invokeMethod(type,"clicked"));reader->openFile(QUrl::fromLocalFile(path));QTRY_VERIFY_WITH_TIMEOUT(!reader->loading() && reader->pendingCommands()==0 && reader->pageCount()==1,10000);QTRY_VERIFY(dialog->property("opened").toBool());name->setProperty("text","Late name");QVERIFY(!dialog->property("contextMatches").toBool());QVERIFY(QMetaObject::invokeMethod(dialog,"reject"));
    }

void ReaderChecks::annotationInspectorKeepsSharedLimitsAndFractionalPointsWithoutWritingOnOpen() {
        QTest::failOnWarning(QRegularExpression(".*(TypeError:|ReferenceError:|Binding loop|Unable to assign).*"));
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("inspector-points.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==1 && !reader->pendingCommands());
        auto *dialog=view.window->findChild<QObject *>("annotationEditor");QVERIFY(dialog);
        const auto inspect=[&](QVariantMap entry,const QString &control,double points) {
            const auto request=reader->submit("mark_create",{{"entry",entry}});Q_UNUSED(request);
            QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));
            const auto annotations=reader->data().value("marks").toMap().value("annotations").toList();QVERIFY(!annotations.isEmpty());
            readerSurfaceForTest(view.window)->setProperty("selectedAnnotation",annotations.last());QVERIFY(QMetaObject::invokeMethod(dialog,"open"));QTRY_VERIFY(dialog->property("visible").toBool());
            auto *field=dialog->findChild<QObject *>(control);QVERIFY(field);
            const auto displayed=[&]{bool ok=false;const auto value=field->property("locale").value<QLocale>().toDouble(field->property("displayText").toString(),&ok);return ok && qAbs(value-points)<.001;};
            QTRY_VERIFY2(displayed(),qPrintable(field->property("displayText").toString()));
            QTest::qWait(100);QCOMPARE(reader->data().value("marks").toMap().value("annotations").toList(),annotations);
            QVERIFY(QMetaObject::invokeMethod(dialog,"close"));
        };
        for(double points:{1.,12.5,400.}){inspect({{"kind","textBox"},{"page",0},{"version",1},{"rect",QVariantMap{{"x",70},{"y",100},{"width",120},{"height",60}}},{"fontSize",points},{"note","Synthetic text"},{"color","#302B25FF"}},"annotationFontSize",points);if(QTest::currentTestFailed())return;}
        for(double points:{.1,1.,200.}){inspect({{"kind","square"},{"page",0},{"version",1},{"rect",QVariantMap{{"x",70},{"y",200},{"width",120},{"height",60}}},{"strokeWidth",points},{"note",""},{"color","#88611BFF"}},"annotationStrokeWidth",points);if(QTest::currentTestFailed())return;}
    }

void ReaderChecks::smallFileTextAdoptionSurvivesCacheReloadAndPdfSave() {
        QTest::failOnWarning(QRegularExpression(".*(TypeError:|ReferenceError:|Binding loop|Unable to assign).*"));
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("small-file-text.pdf");
        QVERIFY(QFile::copy(root+"/tests/fixtures/adoption-small-text.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());
        const auto files=reader->data().value("marks").toMap().value("file_annotations").toList();QCOMPARE(files.size(),2);QString id;
        for(const auto &v:files)if(v.toMap().value("kind").toString()=="textBox")id=v.toMap().value("id").toString();QVERIFY(!id.isEmpty());
        reader->submit("file_adopt",{{"id",id}});QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));
        const auto annotations=reader->data().value("marks").toMap().value("annotations").toList();QCOMPARE(annotations.size(),1);
        QCOMPARE(annotations.first().toMap().value("rect").toMap().value("width").toDouble(),1.);
        {ReaderController reopened;reopened.openFile(QUrl::fromLocalFile(path));QTRY_VERIFY(reopened.pageCount()==1 && !reopened.pendingCommands());
         QCOMPARE(reopened.data().value("marks").toMap().value("annotations").toList().size(),1);QVERIFY(reopened.error().isEmpty());}
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"saveDocument",Q_ARG(QVariant,false)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QTRY_VERIFY(!reader->hasUnsavedChanges());QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));
        ReaderController saved;saved.openFile(QUrl::fromLocalFile(path));QTRY_VERIFY(saved.pageCount()==1 && !saved.pendingCommands());
        saved.submit("annotations");QTRY_COMPARE(saved.pendingCommands(),0);bool found=false;
        for(const auto &v:saved.data().value("annotations").toList())if(v.toMap().value("kind").toString()=="freeText"){
            found=true;QVERIFY(qAbs(v.toMap().value("width_pt").toDouble()-1.)<.01);QCOMPARE(v.toMap().value("contents").toString(),QString("Imported text"));}
        QVERIFY(found);
    }

void ReaderChecks::stampsAndSignaturesUseNativeGesturesAndPreserveTransparentPixels() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());
        const auto path=scratch.path()+"/artwork.pdf",imagePath=scratch.path()+"/signature.png",output=scratch.path()+"/saved.pdf";
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        QFile source(path);QVERIFY(source.open(QIODevice::ReadOnly));const auto original=source.readAll();source.close();
        QImage signature(64,32,QImage::Format_RGBA8888);signature.fill(Qt::transparent);
        for(int y=0;y<32;++y)for(int x=0;x<32;++x)signature.setPixelColor(x,y,QColor(240,20,40,128));
        QVERIFY(signature.save(imagePath));
        ReaderController reader;QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);
        engine.rootContext()->setContextProperty("reader",&reader);engine.load(QUrl("qrc:/qml/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
        reader.openFile(QUrl::fromLocalFile(path));QTRY_COMPARE_WITH_TIMEOUT(reader.pageCount(),1,10000);
        QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);
        QTRY_VERIFY_WITH_TIMEOUT(visualItem(window->contentItem(),"pdfPage0") && visualItem(window->contentItem(),"pdfPage0")->property("texturesReady").toBool(),10000);
        QVERIFY(settleReaderViewport(window));
        readerSurfaceForTest(window)->setProperty("fitting",false);readerSurfaceForTest(window)->setProperty("paperAppearance","original");
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"changeZoom",Q_ARG(QVariant,1.0),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,0),Q_ARG(QVariant,0)));QTest::qWait(150);
        const auto point=[&](double x,double y){return visualItem(window->contentItem(),"pdfPage0")->mapToScene(QPointF(x,y)*readerSurfaceForTest(window)->property("zoom").toDouble()).toPoint();};
        const auto entries=[&]{return reader.data().value("marks").toMap().value("annotations").toList();};
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"armStamp",Q_ARG(QVariant,"approved")));QTest::qWait(50);
        QVERIFY(visualItem(window->contentItem(),"stampToolButton"));QVERIFY(visualItem(window->contentItem(),"signatureToolButton"));
        auto *accessible=QAccessible::queryAccessibleInterface(visualItem(window->contentItem(),"signatureToolButton"));QVERIFY(accessible);QVERIFY(!accessible->text(QAccessible::Name).isEmpty());
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,point(180,200));QTRY_COMPARE_WITH_TIMEOUT(entries().size(),1,10000);
        QTRY_COMPARE(readerSurfaceForTest(window)->property("annotationTool").toString(),QString("select"));
        QCOMPARE(entries().first().toMap().value("kind").toString(),QString("stamp"));QCOMPARE(entries().first().toMap().value("note").toString(),QString("APPROVED"));
        QVERIFY(readerSurfaceForTest(window)->property("selection").isNull());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"armSignature",Q_ARG(QVariant,QUrl::fromLocalFile(imagePath))));QTest::qWait(100);
        const auto before=window->grabWindow();QVERIFY(!before.isNull());
        const auto sample=[&](const QImage &frame,double x,double y){const auto p=point(x,y);return frame.pixelColor(qRound(p.x()*frame.width()/double(window->width())),qRound(p.y()*frame.height()/double(window->height())));};
        const auto background=sample(before,318,350),transparent=sample(before,382,350);
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,point(350,350));QTRY_COMPARE_WITH_TIMEOUT(entries().size(),2,10000);
        QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);QTRY_COMPARE(readerSurfaceForTest(window)->property("annotationTool").toString(),QString("select"));
        const auto entry=entries().last().toMap();QCOMPARE(entry.value("kind").toString(),QString("signature"));QVERIFY(!entry.value("image").toString().isEmpty());
        const auto cropName="signatureArt"+entry.value("id").toString();
        const auto artworkItem=[&]{return visualItem(visualItem(window->contentItem(),"pdfPage0")->parentItem(),cropName);};
        QTRY_VERIFY_WITH_TIMEOUT(artworkItem() && artworkItem()->property("status").toInt()==1,10000);
        QTest::qWait(100);const auto frame=window->grabWindow();const auto actual=sample(frame,318,350);
        const auto blend=[](int foreground,int background){return qRound((foreground*128+background*127)/255.0);};
        QVERIFY2(qAbs(actual.red()-blend(240,background.red()))<=2,qPrintable(actual.name()));
        QVERIFY2(qAbs(actual.green()-blend(20,background.green()))<=2,qPrintable(actual.name()));
        QVERIFY2(qAbs(actual.blue()-blend(40,background.blue()))<=2,qPrintable(actual.name()));
        QCOMPARE(sample(frame,382,350),transparent);
        QTRY_COMPARE_WITH_TIMEOUT(RasterJobs::statistics().value("running").toInt(),0,10000);QTRY_COMPARE_WITH_TIMEOUT(RasterJobs::statistics().value("queued").toInt(),0,10000);
        const auto jobs=RasterJobs::statistics().value("completed");auto *crop=artworkItem();
        auto draft=entry;auto rect=draft.value("rect").toMap();rect["x"]=rect.value("x").toDouble()+10;draft["rect"]=rect;
        readerSurfaceForTest(window)->setProperty("annotationDraft",draft);QTest::qWait(100);
        QCOMPARE(artworkItem(),crop);QCOMPARE(crop->parentItem()->x(),rect.value("x").toDouble()*readerSurfaceForTest(window)->property("zoom").toDouble());
        QCOMPARE(RasterJobs::statistics().value("completed"),jobs);readerSurfaceForTest(window)->setProperty("annotationDraft",QVariant::fromValue(nullptr));
        readerSurfaceForTest(window)->setProperty("paperAppearance","night");QTest::qWait(100);QVERIFY(!window->grabWindow().isNull());QCOMPARE(RasterJobs::statistics().value("completed"),jobs);
        readerSurfaceForTest(window)->setProperty("paperAppearance","original");
        const auto snapshots=qEnvironmentVariable("LYRA_READER_CHECK_SNAPSHOTS");if(!snapshots.isEmpty())QVERIFY(window->grabWindow().save(snapshots+"/lyrareader-stamp-signature.png"));
        QVERIFY(reader.signatureImage(QUrl("https://example.invalid/signature.png")).contains("error"));QVERIFY(reader.signatureImage(QUrl::fromLocalFile(path)).contains("error"));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"armStamp",Q_ARG(QVariant,"draft")));QTest::keyClick(window,Qt::Key_Escape);QCOMPARE(readerSurfaceForTest(window)->property("annotationTool").toString(),QString("select"));QCOMPARE(entries().size(),2);
        reader.submit("save_current_annotations",{{"destination",output}});QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);QVERIFY2(reader.error().isEmpty(),qPrintable(reader.error()));
        QVERIFY(source.open(QIODevice::ReadOnly));QCOMPARE(source.readAll(),original);
        ReaderController saved;saved.openFile(QUrl::fromLocalFile(output));QTRY_COMPARE_WITH_TIMEOUT(saved.pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(saved.pendingCommands(),0,10000);
        const auto file=saved.data().value("annotations").toList();QCOMPARE(file.size(),2);
        int text=0,images=0;for(const auto &value:file){const auto a=value.toMap();QCOMPARE(a.value("kind").toString(),QString("stamp"));const auto stamp=a.value("stamp").toMap();if(!stamp.value("text").toString().isEmpty())++text;if(!stamp.value("image").toString().isEmpty())++images;}
        QCOMPARE(text,1);QCOMPARE(images,1);
        // Reopen into the actual canvas and adopt the PDF-owned image through a click.
        reader.openFile(QUrl::fromLocalFile(output));QTRY_COMPARE_WITH_TIMEOUT(reader.pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);
        QTRY_VERIFY_WITH_TIMEOUT(visualItem(window->contentItem(),"pdfPage0") && visualItem(window->contentItem(),"pdfPage0")->property("texturesReady").toBool(),10000);
        readerSurfaceForTest(window)->setProperty("fitting",false);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"changeZoom",Q_ARG(QVariant,1.0),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,0),Q_ARG(QVariant,0)));QTest::qWait(100);
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,point(318,350));QTRY_COMPARE_WITH_TIMEOUT(entries().size(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);
        const auto adopted=entries().first().toMap();QCOMPARE(adopted.value("kind").toString(),QString("signature"));QVERIFY(!adopted.value("fileIdentity").toString().isEmpty());
        const auto oldX=adopted.value("rect").toMap().value("x").toDouble();
        QTest::keyClick(window,Qt::Key_Right);QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);QCOMPARE(entries().first().toMap().value("rect").toMap().value("x").toDouble(),oldX+1);
        reader.submit("marks_undo");QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);QCOMPARE(entries().first().toMap().value("rect").toMap().value("x").toDouble(),oldX);
        reader.submit("marks_redo");QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"selectAnnotation",Q_ARG(QVariant,entries().first()),Q_ARG(QVariant,true)));
        QTRY_VERIFY(window->findChild<QObject *>("annotationNoteText")->property("readOnly").toBool());
        const auto edited=scratch.path()+"/edited.pdf";reader.submit("save_current_annotations",{{"destination",edited}});QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);QVERIFY2(reader.error().isEmpty(),qPrintable(reader.error()));
        saved.openFile(QUrl::fromLocalFile(edited));QTRY_COMPARE_WITH_TIMEOUT(saved.pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(saved.pendingCommands(),0,10000);QCOMPARE(saved.data().value("annotations").toList().size(),2);
    }

void ReaderChecks::partialInkErasurePreviewsCutsCancelsAndProtectsPdfReviewThreads() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/ink.pdf";
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));QFile source(path);QVERIFY(source.open(QIODevice::ReadOnly));const auto original=source.readAll();source.close();
        ReaderController reader;QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("reader",&reader);engine.load(QUrl("qrc:/qml/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
        const auto ready=[&]{auto *page=visualItem(window->contentItem(),"pdfPage0");return page && page->property("texturesReady").toBool();};
        const auto point=[&](double x,double y){return visualItem(window->contentItem(),"pdfPage0")->mapToScene(QPointF(x,y)).toPoint();};
        const auto state=[&]{return reader.data().value("marks").toMap();};const auto entries=[&]{return state().value("annotations").toList();};
        const auto listProperty=[&](const char *name){const auto value=readerSurfaceForTest(window)->property(name);return value.metaType()==QMetaType::fromType<QJSValue>() ? value.value<QJSValue>().toVariant().toList() : value.toList();};
        const auto preview=[&]{return listProperty("erasePreview");};
        const auto hidden=[&]{return listProperty("eraseDraft");};
        const auto idle=[&]{return reader.pendingCommands()==0 && readerSurfaceForTest(window)->property("eraserToken").toString().isEmpty();};
        reader.openFile(QUrl::fromLocalFile(path));QTRY_COMPARE_WITH_TIMEOUT(reader.pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);QTRY_VERIFY_WITH_TIMEOUT(ready(),10000);
        readerSurfaceForTest(window)->setProperty("fitting",false);readerSurfaceForTest(window)->setProperty("paperAppearance","original");QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"changeZoom",Q_ARG(QVariant,1.0),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,0),Q_ARG(QVariant,0)));QTest::qWait(100);
        reader.submit("mark_create",{{"entry",QVariantMap{{"kind","ink"},{"page",0},{"version",1},{"paths",QVariantList{QVariantList{QVariantMap{{"x",100},{"y",350}},QVariantMap{{"x",150},{"y",350}},QVariantMap{{"x",250},{"y",350}},QVariantMap{{"x",300},{"y",350}}}}},{"strokeWidth",2},{"color","#1B7F3BFF"},{"note","preserve ink note"}}}});QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);QCOMPARE(entries().size(),1);
        const auto before=entries().first();QFile sidecar(reader.data().value("marks").toMap().value("path").toString());QVERIFY(sidecar.open(QIODevice::ReadOnly));const auto baseline=sidecar.readAll();sidecar.close();
        readerSurfaceForTest(window)->setProperty("annotationTool","eraser");QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,point(200,320));QTest::mouseMove(window,point(200,380),30);
        QTRY_COMPARE_WITH_TIMEOUT(preview().size(),2,10000);QCOMPARE(hidden().size(),1);QCOMPARE(entries().first(),before);
        QVERIFY(sidecar.open(QIODevice::ReadOnly));QCOMPARE(sidecar.readAll(),baseline);sidecar.close();
        QImage frame;
        const auto pixel=[&](double x,double y){const auto p=point(x,y);return frame.pixelColor(qRound(p.x()*frame.width()/double(window->width())),qRound(p.y()*frame.height()/double(window->height())));};
        // The preview model can arrive before Canvas paints into the native scene.
        // Wait for the actual clipped pixels, not merely the model or a fixed delay.
        QElapsedTimer previewPaint;previewPaint.start();int frameSamples=0;
        const auto previewPainted=[&]{++frameSamples;frame=window->grabWindow();if(frame.isNull())return false;const auto gap=pixel(200,350),left=pixel(140,350);return gap.red()>245 && gap.green()>245 && gap.blue()>245 && left.green()>left.red()+30;};
        QTRY_VERIFY_WITH_TIMEOUT(previewPainted(),5000);
        qInfo()<<"Ink preview pixels observed after"<<previewPaint.elapsed()<<"ms in"<<frameSamples<<"samples";
        const auto gap=pixel(200,350),left=pixel(140,350);QVERIFY2(gap.red()>245 && gap.green()>245 && gap.blue()>245,qPrintable(gap.name()));QVERIFY2(left.green()>left.red()+30,qPrintable(left.name()));
        QTest::mouseMove(window,point(270,380),30);QTest::mouseMove(window,point(270,320),30);QTRY_COMPARE_WITH_TIMEOUT(preview().size(),3,10000);
        const auto expected=preview();QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,point(270,320));QTRY_VERIFY_WITH_TIMEOUT(idle(),10000);QCOMPARE(entries().size(),3);
        for(int i=0;i<3;++i){QCOMPARE(entries()[i].toMap().value("paths"),expected[i].toMap().value("paths"));QCOMPARE(entries()[i].toMap().value("note").toString(),QString("preserve ink note"));}
        reader.submit("marks_undo");QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);QCOMPARE(entries(),QVariantList{before});QVERIFY(state().value("can_redo").toBool());
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,point(200,320));QTest::mouseMove(window,point(200,380),30);QTRY_COMPARE_WITH_TIMEOUT(preview().size(),2,10000);QTest::keyClick(window,Qt::Key_Escape);QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,point(200,380));QTRY_VERIFY_WITH_TIMEOUT(idle(),10000);QCOMPARE(entries(),QVariantList{before});QVERIFY(state().value("can_redo").toBool());QVERIFY(preview().isEmpty());
        readerSurfaceForTest(window)->setProperty("annotationTool","eraser");QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,point(200,320));QTest::mouseMove(window,point(200,380),30);QTRY_COMPARE_WITH_TIMEOUT(preview().size(),2,10000);readerSurfaceForTest(window)->setProperty("annotationTool","select");QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,point(200,380));QTRY_VERIFY_WITH_TIMEOUT(idle(),10000);QCOMPARE(entries(),QVariantList{before});
        QVERIFY(sidecar.open(QIODevice::ReadOnly));QCOMPARE(sidecar.readAll(),baseline);sidecar.close();QVERIFY(source.open(QIODevice::ReadOnly));QCOMPARE(source.readAll(),original);source.close();
        const auto reviewPath=scratch.path()+"/review.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/annotated-ink-review.pdf",reviewPath));reader.openFile(QUrl::fromLocalFile(reviewPath));QTRY_COMPARE_WITH_TIMEOUT(reader.pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);QTRY_VERIFY_WITH_TIMEOUT(ready(),10000);
        readerSurfaceForTest(window)->setProperty("fitting",false);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"changeZoom",Q_ARG(QVariant,1.0),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,0),Q_ARG(QVariant,0)));QTest::qWait(100);
        readerSurfaceForTest(window)->setProperty("annotationTool","eraser");QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,point(250,50));QTest::mouseMove(window,point(250,380),30);QTRY_COMPARE_WITH_TIMEOUT(hidden().size(),1,10000);QCOMPARE(hidden().first().toString(),QString("nm:review-ink-bare"));QCOMPARE(preview().size(),2);QVERIFY(readerSurfaceForTest(window)->property("operationStatus").toString().contains("Protected PDF ink"));
        const auto snapshots=qEnvironmentVariable("LYRA_READER_CHECK_SNAPSHOTS");if(!snapshots.isEmpty())QVERIFY(window->grabWindow().save(snapshots+"/lyrareader-partial-ink-preview.png"));
        QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,point(250,380));QTRY_VERIFY_WITH_TIMEOUT(idle(),10000);QCOMPARE(entries().size(),2);QCOMPARE(state().value("pending_deletions").toInt(),1);QVERIFY(readerSurfaceForTest(window)->property("operationStatus").toString().contains("protected PDF ink"));
        const auto file=state().value("file_annotations").toList();QCOMPARE(file.size(),3);int replies=0;for(const auto &value:file){const auto a=value.toMap();if(a.value("is_reply").toBool()){++replies;QVERIFY(!a.value("visible").toBool());}}
        QCOMPARE(replies,2);
        // Reopening restores the deletion and its pieces together; explicit discard removes both.
        ReaderController discarded;discarded.openFile(QUrl::fromLocalFile(reviewPath));QTRY_COMPARE_WITH_TIMEOUT(discarded.pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(discarded.pendingCommands(),0,10000);QCOMPARE(discarded.data().value("marks").toMap().value("annotations").toList().size(),2);QCOMPARE(discarded.data().value("marks").toMap().value("pending_deletions").toInt(),1);QCOMPARE(discarded.data().value("marks").toMap().value("file_annotations").toList().size(),3);QCOMPARE(discarded.data().value("annotations").toList().size(),4);
        const auto output=scratch.path()+"/cut.pdf";reader.submit("save_current_annotations",{{"destination",output}});QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);QVERIFY2(reader.error().isEmpty(),qPrintable(reader.error()));
        ReaderController reopened;reopened.openFile(QUrl::fromLocalFile(output));QTRY_COMPARE_WITH_TIMEOUT(reopened.pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reopened.pendingCommands(),0,10000);QCOMPARE(reopened.data().value("annotations").toList().size(),5);
    }

void ReaderChecks::partialInkErasureCrossesPageGapsInOneUndo_data() {
        QTest::addColumn<bool>("facing");QTest::newRow("facing")<<true;QTest::newRow("continuous")<<false;
    }

void ReaderChecks::partialInkErasureCrossesPageGapsInOneUndo() {
        QFETCH(bool,facing);QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/pages.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",path));
        ReaderController reader;QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("reader",&reader);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
        reader.openFile(QUrl::fromLocalFile(path));QTRY_COMPARE_WITH_TIMEOUT(reader.pageCount(),3,10000);QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);
        QTRY_VERIFY_WITH_TIMEOUT(visualItem(window->contentItem(),"pdfPage0") && visualItem(window->contentItem(),"pdfPage0")->property("texturesReady").toBool(),10000);
        readerSurfaceForTest(window)->setProperty("fitting",false);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setPageLayout",Q_ARG(QVariant,facing ? "Facing" : "Continuous")));QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"changeZoom",Q_ARG(QVariant,facing ? .5 : .25),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,0),Q_ARG(QVariant,0)));QTest::qWait(150);
        QTRY_VERIFY(visualItem(window->contentItem(),"pdfPage1"));
        const auto point=[&](int index,double x,double y){return visualItem(window->contentItem(),QString("pdfPage%1").arg(index))->mapToScene(QPointF(x*readerSurfaceForTest(window)->property("zoom").toDouble(),y*readerSurfaceForTest(window)->property("zoom").toDouble())).toPoint();};
        const auto entries=[&]{return reader.data().value("marks").toMap().value("annotations").toList();};
        const auto list=[&](const char *name){const auto v=readerSurfaceForTest(window)->property(name);return v.metaType()==QMetaType::fromType<QJSValue>()?v.value<QJSValue>().toVariant().toList():v.toList();};
        for(int i=0;i<2;++i)reader.submit("mark_create",{{"entry",QVariantMap{{"kind","ink"},{"page",i},{"version",1},{"paths",QVariantList{QVariantList{QVariantMap{{"x",i ? 20 : 400},{"y",200}},QVariantMap{{"x",i ? 180 : 580},{"y",200}}}}},{"strokeWidth",2},{"color","#1B7F3BFF"},{"note",""}}}});
        QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);QCOMPARE(entries().size(),2);const auto before=entries();
        readerSurfaceForTest(window)->setProperty("annotationTool","eraser");QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,point(0,500,200));QTest::mouseMove(window,point(1,100,200),30);
        QTRY_COMPARE_WITH_TIMEOUT(list("eraseDraft").size(),2,10000);const auto expected=list("erasePreview");QVERIFY(expected.size()>=2);QCOMPARE(entries(),before);
        QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,point(1,100,200));QTRY_VERIFY_WITH_TIMEOUT(readerSurfaceForTest(window)->property("eraserToken").toString().isEmpty() && reader.pendingCommands()==0,10000);
        QCOMPARE(entries().size(),expected.size());for(int i=0;i<expected.size();++i){QCOMPARE(entries()[i].toMap().value("page"),expected[i].toMap().value("page"));QCOMPARE(entries()[i].toMap().value("paths"),expected[i].toMap().value("paths"));}
        reader.submit("marks_undo");QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);QCOMPARE(entries(),before);
        reader.submit("marks_redo");QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);QCOMPARE(entries().size(),expected.size());QVERIFY2(reader.error().isEmpty(),qPrintable(reader.error()));
    }

void ReaderChecks::annotationGeometryUsesRealGesturesAndOneUndoPerGesture() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());
        const auto path=scratch.path()+"/geometry.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        ReaderController reader;QQmlApplicationEngine engine;
        engine.addImageProvider("lyrapreview",new NativeImageProvider);
        engine.rootContext()->setContextProperty("reader",&reader);engine.load(QUrl("qrc:/qml/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
        reader.openFile(QUrl::fromLocalFile(path));QTRY_COMPARE_WITH_TIMEOUT(reader.pageCount(),1,10000);
        QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);QTest::qWait(150);
        readerSurfaceForTest(window)->setProperty("fitting",false);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"changeZoom",Q_ARG(QVariant,1.0),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));QTest::qWait(100);
        auto *page=visualItem(window->contentItem(),"pdfPage0");QVERIFY(page);
        QTRY_VERIFY(reader.textPages().contains("0"));
        const auto chars=reader.textPages().value("0").toMap().value("chars").toList();QVERIFY(chars.size()>6);
        const auto character=[&](int i){const auto c=chars[i].toMap();return page->mapToScene(QPointF(c.value("x_pt").toDouble()+c.value("width_pt").toDouble()/2,c.value("y_pt").toDouble()+c.value("height_pt").toDouble()/2)).toPoint();};
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,character(0));
        QTest::mouseMove(window,character(5),30);QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,character(5));
        const auto selection=readerSurfaceForTest(window)->property("selection").value<QJSValue>().toVariant().toMap();
        QVERIFY(selection.value("end").toInt()-selection.value("start").toInt()>=4);
        QTest::keyClick(window,Qt::Key_Escape);
        reader.submit("mark_create",{{"entry",QVariantMap{{"kind","square"},{"page",0},{"version",1},{"rect",QVariantMap{{"x",100},{"y",100},{"width",100},{"height",70}}},{"color","#E8BC55FF"},{"note",""},{"strokeWidth",2}}}});
        QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);
        const auto entry=[&]{return reader.data().value("marks").toMap().value("annotations").toList().first().toMap();};
        const auto rect=[&]{return entry().value("rect").toMap();};
        const auto point=[&](double x,double y){return page->mapToScene(QPointF(x,y)).toPoint();};
        // Drag the top stroke: a single press/move/release writes exactly one undo step.
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,point(150,100));
        QTest::mouseMove(window,point(180,120),30);QTest::mouseMove(window,point(190,130),30);
        QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,point(190,130));
        QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);
        QTRY_VERIFY(qAbs(rect().value("x").toDouble()-140)<1);
        QVERIFY(qAbs(rect().value("y").toDouble()-130)<1);
        auto *editor=window->findChild<QObject *>("annotationEditor");QVERIFY(editor);QVERIFY(!editor->property("visible").toBool());
        reader.submit("marks_undo");QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);
        QCOMPARE(rect().value("x").toDouble(),100.0);QCOMPARE(rect().value("y").toDouble(),100.0);
        reader.submit("marks_redo");QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);
        QTRY_VERIFY(visualItem(window->contentItem(),"annotationHandle3"));
        auto *grip=visualItem(window->contentItem(),"annotationHandle3");
        const auto start=grip->mapToScene(QPointF(5,5)).toPoint();
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,start);
        QTest::mouseMove(window,start+QPoint(35,20),30);
        QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,start+QPoint(35,20));
        QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);
        QTRY_VERIFY(qAbs(rect().value("width").toDouble()-135)<1);
        QVERIFY(qAbs(rect().value("height").toDouble()-90)<1);
        reader.submit("marks_undo");QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);
        QCOMPARE(rect().value("width").toDouble(),100.0);QCOMPARE(rect().value("x").toDouble(),140.0);
        // Escape cancels an in-progress move without adding another history step.
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,point(180,130));
        QTest::mouseMove(window,point(210,150),30);QTest::keyClick(window,Qt::Key_Escape);
        QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,point(210,150));
        QTest::qWait(100);QVERIFY(readerSurfaceForTest(window)->property("annotationDraft").isNull());
        QCOMPARE(rect().value("x").toDouble(),140.0);
        reader.submit("marks_undo");QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);
        QCOMPARE(rect().value("x").toDouble(),100.0);
        // Keyboard repeats stay in a draft until release, with one history step.
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,point(150,100));
        QTest::keyPress(window,Qt::Key_Right);QTest::keyPress(window,Qt::Key_Right);QTest::keyPress(window,Qt::Key_Right);
        QCOMPARE(rect().value("x").toDouble(),100.0);
        QTest::keyRelease(window,Qt::Key_Right);QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);
        QTRY_COMPARE(rect().value("x").toDouble(),103.0);
        reader.submit("marks_undo");QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);QCOMPARE(rect().value("x").toDouble(),100.0);
        QTest::keyClick(window,Qt::Key_Right,Qt::ControlModifier|Qt::ShiftModifier);QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);
        QTRY_COMPARE(rect().value("width").toDouble(),110.0);
        reader.submit("marks_undo");QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);QCOMPARE(rect().value("width").toDouble(),100.0);
        QTest::keyPress(window,Qt::Key_Down);QTest::keyClick(window,Qt::Key_Escape);QTest::keyRelease(window,Qt::Key_Down);
        QTest::qWait(50);QCOMPARE(rect().value("y").toDouble(),100.0);QVERIFY(readerSurfaceForTest(window)->property("annotationDraft").isNull());
        // Properties and geometry share the sidecar, and a fresh reader sees both.
        // Escape cleared selection; select the annotation through the page before editing.
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,point(150,100));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"updateSelectedAnnotation",Q_ARG(QVariant,(QVariantMap{{"color","#7DADD680"},{"strokeWidth",5}}))));
        QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);
        ReaderController reopened;reopened.openFile(QUrl::fromLocalFile(path));
        QTRY_COMPARE_WITH_TIMEOUT(reopened.pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reopened.pendingCommands(),0,10000);
        const auto persisted=reopened.data().value("marks").toMap().value("annotations").toList().first().toMap();
        QCOMPARE(persisted.value("color").toString(),QString("#7DADD680"));QCOMPARE(persisted.value("strokeWidth").toInt(),5);
        QCOMPARE(persisted.value("rect").toMap().value("x").toDouble(),100.0);
        reader.submit("mark_create",{{"entry",QVariantMap{{"kind","arrow"},{"page",0},{"version",1},{"lineStart",QVariantMap{{"x",80},{"y",220}}},{"lineEnd",QVariantMap{{"x",200},{"y",280}}},{"color","#E8BC55FF"},{"note",""},{"strokeWidth",2}}}});
        QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);
        QTest::qWait(50);
        grip=visualItem(window->contentItem(),"annotationHandle1");QVERIFY(grip);
        const auto arrowEnd=grip->mapToScene(QPointF(5,5)).toPoint();
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,arrowEnd);
        QTest::mouseMove(window,arrowEnd+QPoint(-25,30),30);
        QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,arrowEnd+QPoint(-25,30));
        QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);
        const auto arrow=reader.data().value("marks").toMap().value("annotations").toList().last().toMap();
        QVERIFY(qAbs(arrow.value("lineEnd").toMap().value("x").toDouble()-175)<1);
        QVERIFY(qAbs(arrow.value("lineEnd").toMap().value("y").toDouble()-310)<1);
        QCOMPARE(arrow.value("lineStart").toMap().value("x").toDouble(),80.0);
        reader.submit("mark_create",{{"entry",QVariantMap{{"kind","textBox"},{"page",0},{"version",1},{"rect",QVariantMap{{"x",100},{"y",350},{"width",180},{"height",60}}},{"color","#7DADD6FF"},{"note",""},{"fontSize",14}}}});
        QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);
        QTRY_VERIFY(editor->property("visible").toBool());
        auto *note=window->findChild<QObject *>("annotationNoteText");QVERIFY(note);note->setProperty("text",QString::fromUtf8("English 中文 🙂"));
        auto *warning=window->findChild<QQuickItem *>("annotationGlyphWarning");QVERIFY(warning);
        QTRY_VERIFY_WITH_TIMEOUT(warning->isVisible(),10000);
        QVERIFY(warning->property("text").toString().contains(QString::fromUtf8("🙂")));
        auto *font=window->findChild<QQuickItem *>("annotationFontSize");QVERIFY(font);font->forceActiveFocus();
        QTest::keyClick(window,Qt::Key_Up);
        QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);
        QTRY_COMPARE(reader.data().value("marks").toMap().value("annotations").toList().last().toMap().value("fontSize").toInt(),15);
        QMetaObject::invokeMethod(editor,"close");
        QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);
        QCOMPARE(reader.data().value("marks").toMap().value("annotations").toList().last().toMap().value("note").toString(),QString::fromUtf8("English 中文 🙂"));
    }

void ReaderChecks::fileReplyThreadsShowHiddenCrossPageAndMalformedChains() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());
        const auto path=scratch.path()+"/replies.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/annotated-replies.pdf",path));
        ReaderController reader;QQmlApplicationEngine engine;
        engine.addImageProvider("lyrapreview",new NativeImageProvider);
        engine.rootContext()->setContextProperty("reader",&reader);engine.load(QUrl("qrc:/qml/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
        reader.openFile(QUrl::fromLocalFile(path));QTRY_COMPARE_WITH_TIMEOUT(reader.pageCount(),2,10000);
        QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);QTest::qWait(100);
        const auto model=[&]{return readerSurfaceForTest(window)->property("annotationThreads").value<QJSValue>().toVariant().toMap();};
        QTRY_COMPARE(model().value("replyCount").toInt(),8);
        QCOMPARE(model().value("nestedReplyCount").toInt(),4);QCOMPARE(model().value("orphanedReplyCount").toInt(),4);
        const auto row=[&](const QString &id) {for(const auto &value:model().value("rows").toList())if(value.toMap().value("annotation").toMap().value("id").toString()==id)return value.toMap();return QVariantMap{};};
        QCOMPARE(model().value("rows").toList().size(),10);
        QCOMPARE(row("nm:reply-two").value("depth").toInt(),2);
        QCOMPARE(row("nm:reply-cross-page").value("sectionPage").toInt(),0);
        QCOMPARE(row("nm:reply-cross-page").value("annotation").toMap().value("page").toInt(),1);
        QVERIFY(row("nm:parent-highlight").value("annotation").toMap().value("visible").toBool());
        QVERIFY(!row("nm:reply-empty").isEmpty());
        auto *page=visualItem(window->contentItem(),"pdfPage0");QVERIFY(page);
        const auto highlight=row("nm:parent-highlight").value("annotation").toMap();
        const auto quad=highlight.value("quads").toList().first().toMap();
        QTRY_VERIFY_WITH_TIMEOUT(page->property("refined").toBool(),10000);
        QTRY_COMPARE_WITH_TIMEOUT(reader.pendingRasters(),0,10000);
        QTest::qWait(100);const auto frame=window->grabWindow();const double zoom=readerSurfaceForTest(window)->property("zoom").toDouble();
        bool painted=false;
        for(double x=quad.value("x").toDouble()+2;x<quad.value("x").toDouble()+quad.value("width").toDouble()-2;x+=4) {
            const auto at=page->mapToScene(QPointF(x*zoom,(quad.value("y").toDouble()+2)*zoom));
            const int px=qRound(at.x()*frame.width()/window->width()),py=qRound(at.y()*frame.height()/window->height());
            if(!frame.rect().contains(px,py))continue;
            const auto c=frame.pixelColor(px,py);if(c.blue()>240 && c.red()<230 && c.green()>150)painted=true;
        }
        if(!painted){frame.save(root+"/build/foreign-markup-failure.png");qInfo()<<"Markup sample"<<quad<<highlight.value("color")<<highlight.value("blend")<<zoom<<page->mapToScene(QPointF(quad.value("x").toDouble()*zoom,quad.value("y").toDouble()*zoom));}
        QVERIFY2(painted,"File markup must be drawn on the page, including drawing=markup records");
        QVERIFY(row("nm:cycle-a").value("orphanReason").toString().contains("cycle"));
        QVERIFY(row("nm:reply-to-hidden").value("orphanReason").toString().contains("hidden"));
        QVERIFY(row("nm:reply-to-link").value("orphanReason").toString().contains("missing"));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showSidebar",Q_ARG(QVariant,"annotations")));
        QTest::qWait(100);
        auto *list=window->findChild<QObject *>("annotationThreadList");QVERIFY(list);QCOMPARE(list->property("count").toInt(),10);
        const auto reply=row("nm:reply-two").value("annotation");
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"selectAnnotation",Q_ARG(QVariant,reply),Q_ARG(QVariant,true)));
        auto *note=window->findChild<QQuickItem *>("annotationNoteBody");QVERIFY(note);QTRY_VERIFY(note->isVisible());QVERIFY(note->property("readOnly").toBool());QCOMPARE(note->property("text").toString(),reply.toMap().value("note").toString());
        QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);QVERIFY(reader.data().value("marks").toMap().value("annotations").toList().isEmpty());
        auto *paper=window->findChild<QObject *>("annotationNotePaperController");QVERIFY(paper);QVERIFY(QMetaObject::invokeMethod(paper,"close"));
        reader.submit("file_adopt",{{"id","nm:parent-highlight"}});
        QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);
        QCOMPARE(model().value("nestedReplyCount").toInt(),4);QCOMPARE(model().value("rows").toList().size(),10);
        const auto adopted=reader.data().value("marks").toMap().value("annotations").toList().first().toMap();
        reader.submit("mark_delete",{{"id",adopted.value("id")}});
        QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);
        QCOMPARE(model().value("replyCount").toInt(),4);QVERIFY(row("nm:reply-two").isEmpty());
        reader.submit("marks_undo");QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);
        QCOMPARE(model().value("nestedReplyCount").toInt(),4);
        const auto snapshots=qEnvironmentVariable("LYRA_READER_CHECK_SNAPSHOTS");if(!snapshots.isEmpty())QVERIFY(window->grabWindow().save(snapshots+"/lyrareader-reply-threads.png"));
    }

void ReaderChecks::annotationRedactionIsRetiredAndCannotWriteTheSource() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/source.pdf";
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));QFile original(path);QVERIFY(original.open(QIODevice::ReadOnly));const auto bytes=original.readAll();original.close();
        ReaderController reader;QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);engine.rootContext()->setContextProperty("reader",&reader);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
        reader.openFile(QUrl::fromLocalFile(path));QTRY_COMPARE_WITH_TIMEOUT(reader.pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);QVERIFY(!readerSurfaceForTest(window)->property("canRedact").toBool());
        for(const auto &op:{"preview_redactions","save_redactions","replace_redactions"}){reader.submit(op,{{"destination",scratch.path()+"/refused.pdf"},{"areas",QVariantList{}}});QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);QVERIFY(reader.error().contains("retired"));reader.dismissError();QVERIFY(!QFile::exists(scratch.path()+"/refused.pdf"));}
        QVERIFY(original.open(QIODevice::ReadOnly));QCOMPARE(original.readAll(),bytes);
    }

void ReaderChecks::formWidgetsEditOnThePageAndSaveAnIsolatedSnapshot() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/forms.pdf",output=scratch.path()+"/filled.pdf";
        QVERIFY(QFile::copy(root+"/tests/fixtures/form-fields.pdf",path));QFile original(path);QVERIFY(original.open(QIODevice::ReadOnly));const auto bytes=original.readAll();original.close();
        WorkspaceController workspace;QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);
        engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);workspace.openFile(QUrl::fromLocalFile(path));auto *reader=workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),2,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QTest::qWait(150);
        readerSurfaceForTest(window)->setProperty("fitting",false);QMetaObject::invokeMethod(readerSurfaceForTest(window),"changeZoom",Q_ARG(QVariant,1.0),Q_ARG(QVariant,0),Q_ARG(QVariant,0));QTest::qWait(100);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"toggleForms"));QTRY_VERIFY(reader->data().contains("forms"));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        const auto fields=reader->data().value("forms").toMap().value("fields").toList();QCOMPARE(fields.size(),8);QVERIFY(reader->editDrafts().isEmpty());
        auto *view=window->findChild<QQuickItem *>("pageList");QVERIFY(view);
        const auto reveal=[&](QQuickItem *item){const auto center=item->mapToItem(view,QPointF(item->width()/2,item->height()/2));const double target=view->property("contentY").toDouble()+center.y()-view->height()/2;const double origin=view->property("originY").toDouble();view->setProperty("contentY",origin+reader->clampScroll(target-origin,view->property("contentHeight").toDouble(),view->height()));QTest::qWait(50);};
        QVariantMap textField,checkField,radioField,choiceField;
        for(const auto &value:fields){const auto f=value.toMap();if(f.value("kind")=="text" && f.value("editable").toBool() && !f.value("multiline").toBool())textField=f;else if(f.value("kind")=="checkBox")checkField=f;else if(f.value("kind")=="radio")radioField=f;else if(f.value("kind")=="comboBox")choiceField=f;}
        QVERIFY(!textField.isEmpty());auto *text=visualItem(window->contentItem(),"formText_"+textField.value("id").toString()+"_0");QVERIFY(text);QVERIFY(text->isVisible());
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,text->mapToScene(QPointF(text->width()/2,text->height()/2)).toPoint());QTest::keyClick(window,Qt::Key_A,Qt::ControlModifier);
        QInputMethodEvent input;input.setCommitString(QString::fromUtf8("Linux 中文"));QCoreApplication::sendEvent(text,&input);
        QTRY_COMPARE(reader->editDrafts().value("forms").toMap().value(textField.value("id").toString()).toMap().value("text").toString(),QString::fromUtf8("Linux 中文"));
        auto *check=visualItem(window->contentItem(),"formCheck_"+checkField.value("id").toString()+"_0");QVERIFY(check);reveal(check);QTest::mouseMove(window,check->mapToScene(check->boundingRect().center()).toPoint());QTRY_COMPARE(window->cursor().shape(),Qt::PointingHandCursor);QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,check->mapToScene(QPointF(check->width()/2,check->height()/2)).toPoint());
        QTRY_COMPARE(reader->editDrafts().value("forms").toMap().value(checkField.value("id").toString()).toMap().value("checked").toBool(),!checkField.value("checked").toBool());
        auto *checkAction=QAccessible::queryAccessibleInterface(check)->actionInterface();QVERIFY(checkAction);
        checkAction->doAction(QAccessibleActionInterface::toggleAction());QTRY_VERIFY(!reader->editDrafts().value("forms").toMap().contains(checkField.value("id").toString()));
        checkAction->doAction(QAccessibleActionInterface::pressAction());QTRY_VERIFY(reader->editDrafts().value("forms").toMap().contains(checkField.value("id").toString()));QVERIFY(check->property("checked").toBool()==!checkField.value("checked").toBool());
        const int radioTarget=radioField.value("selected").toList().isEmpty() || radioField.value("selected").toList().first().toInt()!=1 ? 1 : 0;
        auto *radio=visualItem(window->contentItem(),"formRadio_"+radioField.value("id").toString()+"_"+QString::number(radioTarget));QVERIFY(radio);reveal(radio);QTest::mouseMove(window,radio->mapToScene(radio->boundingRect().center()).toPoint());QTRY_COMPARE(window->cursor().shape(),Qt::PointingHandCursor);QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,radio->mapToScene(QPointF(radio->width()/2,radio->height()/2)).toPoint());
        QTRY_VERIFY(reader->editDrafts().value("forms").toMap().contains(radioField.value("id").toString()));
        QCOMPARE(reader->editDrafts().value("forms").toMap().value(radioField.value("id").toString()).toMap().value("selected").toInt(),radioTarget);
        QVERIFY(radio->property("checked").toBool());auto *firstRadio=visualItem(window->contentItem(),"formRadio_"+radioField.value("id").toString()+"_"+QString::number(1-radioTarget));QVERIFY(firstRadio);QVERIFY(!firstRadio->property("checked").toBool());
        auto *radioAction=QAccessible::queryAccessibleInterface(radio)->actionInterface();QVERIFY(radioAction);
        radioAction->doAction(QAccessibleActionInterface::toggleAction());QVERIFY(radio->property("checked").toBool());QCOMPARE(reader->editDrafts().value("forms").toMap().value(radioField.value("id").toString()).toMap().value("selected").toInt(),radioTarget);
        auto *choice=visualItem(window->contentItem(),"formChoice_"+choiceField.value("id").toString()+"_0");QVERIFY(choice);reveal(choice);choice->forceActiveFocus();
        const int choiceInitial=choice->property("currentIndex").toInt(),choiceTarget=choiceInitial>0 ? choiceInitial-1 : choiceInitial+1;
        QTest::keyClick(window,choiceInitial>0 ? Qt::Key_Up : Qt::Key_Down);QTest::keyClick(window,Qt::Key_Return);
        QTRY_VERIFY(reader->editDrafts().value("forms").toMap().contains(choiceField.value("id").toString()));
        QCOMPARE(reader->editDrafts().value("forms").toMap().value(choiceField.value("id").toString()).toMap().value("selected").toInt(),choiceTarget);
        QTest::keyClick(window,Qt::Key_Escape);
        const auto values=reader->editDrafts().value("forms").toMap();QVariantList payload;for(const auto &value:values)payload.append(value);
        const QVariant context=QVariantMap{{"reader",QVariant::fromValue(reader)},{"kind","forms"},{"forms",payload}};readerSurfaceForTest(window)->setProperty("exportContext",context);
        workspace.newTab();auto *other=workspace.activeReader();other->openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));QTRY_COMPARE_WITH_TIMEOUT(other->pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(other->pendingCommands(),0,10000);QVERIFY(other->editDrafts().isEmpty());
        // The save operation still belongs to the tab that opened it.
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"exportTo",Q_ARG(QVariant,QUrl::fromLocalFile(output))));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));QVERIFY(reader->editDrafts().isEmpty());QVERIFY(other->data().value("save_forms").isNull());
        ReaderController filled;filled.openFile(QUrl::fromLocalFile(output));QTRY_COMPARE_WITH_TIMEOUT(filled.pageCount(),2,10000);filled.submit("forms");QTRY_COMPARE_WITH_TIMEOUT(filled.pendingCommands(),0,10000);
        const auto saved=filled.data().value("forms").toMap().value("fields").toList();
        QSet<QString> found;
        for(const auto &value:saved){const auto f=value.toMap();if(f.value("name")==textField.value("name")){QCOMPARE(f.value("value").toString(),QString::fromUtf8("Linux 中文"));found.insert("text");}if(f.value("name")==checkField.value("name")){QCOMPARE(f.value("checked").toBool(),!checkField.value("checked").toBool());found.insert("check");}if(f.value("name")==radioField.value("name")){QCOMPARE(f.value("selected").toList().first().toInt(),radioTarget);found.insert("radio");}if(f.value("name")==choiceField.value("name")){QCOMPARE(f.value("selected").toList().first().toInt(),choiceTarget);found.insert("choice");}}
        QCOMPARE(found.size(),4);
        QVERIFY(original.open(QIODevice::ReadOnly));QCOMPARE(original.readAll(),bytes);
    }

void ReaderChecks::mergeAndSplitDialogsUseVerifiedWritersAndCarryRemappedMarks() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/source.pdf",mergedPath=scratch.path()+"/merged.pdf";
        QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",path));QFile original(path);QVERIFY(original.open(QIODevice::ReadOnly));const auto bytes=original.readAll();original.close();
        const auto folder=scratch.path()+"/split";QVERIFY(QDir().mkpath(folder));
        WorkspaceController workspace;QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);
        engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);workspace.openFile(QUrl::fromLocalFile(path));auto *reader=workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),3,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QTest::qWait(150);
        reader->submit("mark_create",{{"entry",QVariantMap{{"kind","highlight"},{"page",2},{"start",0},{"end",3},{"color","#E8BC5580"},{"note","split identity"}}}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showMergeDialog"));auto *dialog=window->findChild<QObject *>("pageExports");QVERIFY(dialog);QTRY_VERIFY(dialog->property("visible").toBool());
        dialog->setProperty("additions",QVariantList{QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"),QUrl::fromLocalFile(root+"/tests/fixtures/annotated.pdf")});
        QVERIFY(QMetaObject::invokeMethod(dialog,"move",Q_ARG(QVariant,0),Q_ARG(QVariant,1)));
        QVERIFY(QMetaObject::invokeMethod(dialog,"saveMergeTo",Q_ARG(QVariant,QUrl::fromLocalFile(mergedPath))));
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));
        const auto merged=reader->data().value("save_merge").toMap();QCOMPARE(merged.value("first_page_count").toInt(),3);QVERIFY(merged.value("page_count").toInt()>4);QCOMPARE(merged.value("appended_page_counts").toList().last().toInt(),1);
        ReaderController reopened;reopened.openFile(QUrl::fromLocalFile(mergedPath));QTRY_COMPARE_WITH_TIMEOUT(reopened.pageCount(),merged.value("page_count").toInt(),10000);QTRY_COMPARE_WITH_TIMEOUT(reopened.pendingCommands(),0,10000);QCOMPARE(reopened.data().value("marks").toMap().value("annotations").toList().first().toMap().value("page").toInt(),2);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showSplitDialog"));
        dialog->setProperty("outputDirectory",QUrl::fromLocalFile(folder));auto *ranges=window->findChild<QObject *>("splitRanges");QVERIFY(ranges);ranges->setProperty("text","1-2, 2-3");QVERIFY(QMetaObject::invokeMethod(dialog,"requestPlan"));
        QTRY_VERIFY(!dialog->property("planning").toBool());QVERIFY(dialog->property("error").toString().contains("more than one"));QVERIFY(reader->error().isEmpty());
        ranges->setProperty("text",QString::fromUtf8("3, 1–2"));QVERIFY(QMetaObject::invokeMethod(dialog,"requestPlan"));QTRY_VERIFY(!dialog->property("planning").toBool());QVERIFY2(dialog->property("error").toString().isEmpty(),qPrintable(dialog->property("error").toString()));
        const auto plan=dialog->property("plan").toMap();QCOMPARE(plan.value("parts").toList().size(),2);QCOMPARE(plan.value("parts").toList().first().toMap().value("pages").toList(),QVariantList({0,1}));
        QTRY_VERIFY(dialog->property("canWrite").toBool());auto *apply=window->findChild<QQuickItem *>("applyPageExport");QVERIFY(apply);QTest::qWait(100);QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,apply->mapToScene(QPointF(apply->width()/2,apply->height()/2)).toPoint());
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);QTRY_VERIFY(reader->data().contains("save_split"));QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));
        const auto report=reader->data().value("save_split").toMap();QCOMPARE(report.value("parts").toList().size(),2);
        ReaderController last;last.openFile(QUrl::fromLocalFile(report.value("parts").toList().last().toMap().value("destination_path").toString()));QTRY_COMPARE_WITH_TIMEOUT(last.pageCount(),1,10000);QTRY_COMPARE_WITH_TIMEOUT(last.pendingCommands(),0,10000);
        const auto mark=last.data().value("marks").toMap().value("annotations").toList().first().toMap();QCOMPARE(mark.value("page").toInt(),0);QCOMPARE(mark.value("note").toString(),QString("split identity"));
        QVERIFY(original.open(QIODevice::ReadOnly));QCOMPARE(original.readAll(),bytes);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showSplitDialog"));dialog->setProperty("outputDirectory",QUrl::fromLocalFile(folder));QVERIFY(QMetaObject::invokeMethod(dialog,"requestPlan"));QTRY_VERIFY(!dialog->property("planning").toBool());QVERIFY(!dialog->property("canWrite").toBool());QCOMPARE(dialog->property("plan").toMap().value("conflicts").toList().size(),2);
    }

void ReaderChecks::aiDockIsIndependentResizableAndKeepsDraftsWhenClosed() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/dock.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",path));
        WorkspaceController workspace;auto *reader=workspace.activeReader();QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);
        engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",reader);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
        reader->openFile(QUrl::fromLocalFile(path));QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),3,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showSidebar",Q_ARG(QVariant,"bookmarks")));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showSidebar",Q_ARG(QVariant,"ai")));
        auto *dock=visualItem(window->contentItem(),"aiDock"),*left=visualItem(window->contentItem(),"readerSidebar"),*view=visualItem(window->contentItem(),"pageList");QVERIFY(dock && left && view);QTRY_VERIFY(dock->isVisible());
        QCOMPARE(readerSurfaceForTest(window)->property("sidebarTab").toString(),QStringLiteral("bookmarks"));
        if(window->width()>=1100)QVERIFY(left->isVisible());
        QTRY_VERIFY(dock->mapToScene(QPointF()).x()>=view->mapToScene(QPointF(view->width(),0)).x()-1);
        reader->setAiInput("action",2);reader->setAiInput("question",QStringLiteral("Draft kept while reading"));
        const auto evidence=qEnvironmentVariable("LYRA_READER_AI_EVIDENCE_DIR");
        if(!evidence.isEmpty()){QVERIFY(QDir().mkpath(evidence));QTest::qWait(100);QVERIFY(window->grabWindow().save(evidence+"/ai-dock-wide.png"));}
        auto *panel=window->findChild<QObject *>("aiPanel");QVERIFY(panel);auto *close=window->findChild<QObject *>("closeAiPanel");QVERIFY(close);QVERIFY(QMetaObject::invokeMethod(close,"clicked"));QTRY_VERIFY(!dock->isVisible());
        QCOMPARE(reader->aiState().value("input").toMap().value("question").toString(),QStringLiteral("Draft kept while reading"));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showAiPanel",Q_ARG(QVariant,true)));QTRY_VERIFY(dock->isVisible());QCOMPARE(window->findChild<QObject *>("aiPanel"),panel);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"resizeAiPanel",Q_ARG(QVariant,360),Q_ARG(QVariant,true)));auto *handle=visualItem(window->contentItem(),"aiPanelResizeHandle");QVERIFY(handle);
        QTRY_VERIFY(!readerSurfaceForTest(window)->property("sidePanelMotionActive").toBool());QTRY_COMPARE(dock->width(),360.0);
        const auto grip=handle->mapToScene(QPointF(3,40)).toPoint();
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,grip);QTest::mouseMove(window,grip-QPoint(40,0),30);QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,grip-QPoint(40,0));
        QTRY_COMPARE(readerSurfaceForTest(window)->property("aiPanelWidth").toInt(),400);QCOMPARE(workspace.preference("aiPanelWidth").toInt(),400);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"resizeAiPanel",Q_ARG(QVariant,360),Q_ARG(QVariant,true)));
        handle->forceActiveFocus();QTest::keyClick(window,Qt::Key_Right);QTRY_COMPARE(readerSurfaceForTest(window)->property("aiPanelWidth").toInt(),340);QCOMPARE(workspace.preference("aiPanelWidth").toInt(),340);
        window->resize(700,820);QTest::qWait(50);if(window->width()<1100){QTRY_VERIFY(!left->isVisible());QTRY_VERIFY_WITH_TIMEOUT(view->width()>=350,5000);}
        if(!evidence.isEmpty()){QTest::qWait(100);QVERIFY(window->grabWindow().save(evidence+"/ai-dock-narrow.png"));}
        readerSurfaceForTest(window)->setProperty("searchVisible",true);if(window->width()<1200)QTRY_VERIFY(!dock->isVisible());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showAiPanel",Q_ARG(QVariant,true)));if(window->width()<1200)QVERIFY(!readerSurfaceForTest(window)->property("searchVisible").toBool());
    }

void ReaderChecks::documentPrereadingPausesAiWhilePdfTabsAndCancellationRemainUsable() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto previous=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",previous);});const auto cache=scratch.path()+"/cache";qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",cache.toUtf8());
        MockChatServer server;QVERIFY(server.listen());MockChatServer::Response held;held.holdLast=true;held.chunks={MockChatServer::delta({{"content","PARTIAL_READING_MUST_NOT_BE_CONTEXT"}}),QByteArray("data: [DONE]\n\n")};server.responses.append(held);server.responses.append({{MockChatServer::delta({{"content","Foreground answer while optional reading runs [p.1]"}}),QByteArray("data: [DONE]\n\n")},0,200});
        const auto path=scratch.path()+"/optional.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));NativeCorpus::Viewer view;QVERIFY(view.window);auto *reader=view.workspace.activeReader();view.workspace.openFile(QUrl::fromLocalFile(path));QTRY_COMPARE(reader->pageCount(),1);QTRY_COMPARE(reader->pendingCommands(),0);
        readerSurfaceForTest(view.window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic"}});QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"openDocumentReading"));auto *reading=view.window->findChild<QObject *>("documentReadingPopup");QVERIFY(reading);QVERIFY(QMetaObject::invokeMethod(reading,"prepare"));QTRY_COMPARE(reader->documentReading().value("phase").toString(),QString("preview"));QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(server.requests.size(),0);
        auto *skip=view.window->findChild<QObject *>("skipDocumentReading");QVERIFY(skip);QVERIFY(QMetaObject::invokeMethod(skip,"clicked"));QTRY_COMPARE(reader->documentReading().value("phase").toString(),QString("skipped"));QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(server.requests.size(),0);
        reader->setAiInput("action",0);auto *panel=view.window->findChild<QObject *>("aiPanel");QVERIFY(panel);QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_VERIFY(reader->aiState().contains("plan"));QTRY_COMPARE(reader->pendingCommands(),0);const auto foreground=reader->aiState().value("plan").toMap();
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"openDocumentReading"));QVERIFY(QMetaObject::invokeMethod(reading,"prepare"));QTRY_COMPARE(reader->documentReading().value("phase").toString(),QString("preview"));QTRY_COMPARE(reader->pendingCommands(),0);const auto state=reader->documentReading(),plan=state.value("plan").toMap();
        QVERIFY(reader->startDocumentReading("local",plan,state.value("token").toString()));QTRY_COMPARE(server.requests.size(),1);QTRY_COMPARE(reader->documentReading().value("phase").toString(),QString("reading"));QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(reader->startAi("local",foreground));QTRY_VERIFY(!reader->aiState().value("running").toBool() && !reader->pendingCommands());
        QCOMPARE(server.requests.size(),1);QVERIFY(reader->aiState().value("status").toString().contains("Document prereading is in progress"));
        QVERIFY(QMetaObject::invokeMethod(panel,"prepareFromUi"));QTest::qWait(60);QCOMPARE(server.requests.size(),1);
        QCOMPARE(reader->documentReading().value("phase").toString(),QString("reading"));QVERIFY(!reader->documentReading().value("ready").toBool());
        QVERIFY(readerSurfaceForTest(view.window)->property("operationStatus").toString().contains("Document prereading is in progress"));

        const auto other=scratch.path()+"/other-tab.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",other));view.workspace.openFile(QUrl::fromLocalFile(other));QTRY_VERIFY(view.workspace.activeReader()!=reader);QTRY_COMPARE(view.workspace.activeReader()->pageCount(),1);QTRY_COMPARE(view.workspace.activeReader()->pendingCommands(),0);QCOMPARE(reader->documentReading().value("phase").toString(),QString("reading"));QVERIFY(!view.workspace.activeReader()->documentReading().value("ready").toBool());QVERIFY(!reading->property("visible").toBool());
        reader->stopDocumentReading();QTRY_COMPARE(reader->documentReading().value("phase").toString(),QString("idle"));QTRY_COMPARE_WITH_TIMEOUT(server.activeConnections(),0,10000);QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(!reader->startDocumentReading("local",plan,state.value("token").toString()));QCOMPARE(server.requests.size(),1);QVERIFY(reader->error().isEmpty());QVERIFY(!reader->hasUnsavedChanges());
        QDirIterator files(cache,{"document-knowledge-v1.json"},QDir::Files,QDirIterator::Subdirectories);QVERIFY(!files.hasNext());
    }

void ReaderChecks::documentReadingConsolidatesExactBodiesCachesAndEnrichesOnlyNewPreviews() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto previous=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",previous);});const auto cache=scratch.path()+"/cache";qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",cache.toUtf8());
        const auto path=scratch.path()+"/synthetic-reading.pdf";
        {QPdfWriter pdf(path);pdf.setResolution(72);pdf.setPageSize(QPageSize(QPageSize::A4));pdf.setPageMargins(QMarginsF(0,0,0,0));QPainter painter(&pdf);QVERIFY(painter.isActive());painter.setFont(QFont("Sans Serif",8));for(int page=0;page<8;++page){if(page)QVERIFY(pdf.newPage());for(int line=0;line<50;++line)painter.drawText(QPointF(30,36+14*line),QString("PUBLIC_SYNTHETIC_READING_UNIT page %1 line %2: local evidence and bounded requests preserve context.").arg(page+1).arg(line+1));}}
        QFile original(path);QVERIFY(original.open(QIODevice::ReadOnly));const auto originalBytes=original.readAll();original.close();MockChatServer server;QVERIFY(server.listen());
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *reader=view.workspace.activeReader();view.workspace.openFile(QUrl::fromLocalFile(path));QTRY_COMPARE(reader->pageCount(),8);QTRY_COMPARE(reader->pendingCommands(),0);readerSurfaceForTest(view.window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic"}});
        reader->setAiInput("action",0);auto *panel=view.window->findChild<QObject *>("aiPanel");QVERIFY(panel);QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_VERIFY(reader->aiState().contains("plan"));QTRY_COMPARE(reader->pendingCommands(),0);const auto frozen=reader->aiState().value("plan").toMap();
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"openDocumentReading"));auto *reading=view.window->findChild<QObject *>("documentReadingPopup");QVERIFY(reading);QVERIFY(QMetaObject::invokeMethod(reading,"prepare"));QTRY_COMPARE_WITH_TIMEOUT(reader->documentReading().value("phase").toString(),QString("preview"),15000);QTRY_COMPARE(reader->pendingCommands(),0);const auto state=reader->documentReading(),plan=state.value("plan").toMap();const auto parts=plan.value("parts").toList();QVERIFY(parts.size()>1);QCOMPARE(server.requests.size(),0);
        for(qsizetype i=0;i<parts.size();++i)server.responses.append({{MockChatServer::delta({{"content",QString("Synthetic part %1 [p.1]").arg(i+1)}}),QByteArray("data: [DONE]\n\n")},0,200});server.responses.append({{MockChatServer::delta({{"content","COMPLETED_SYNTHETIC_UNDERSTANDING [p.1]"}}),QByteArray("data: [DONE]\n\n")},10,200});
        auto *inspect=view.window->findChild<QObject *>("inspectDocumentReading");QVERIFY(inspect);QVERIFY(QMetaObject::invokeMethod(inspect,"clicked"));auto *payload=view.window->findChild<QObject *>("documentReadingPayload");QVERIFY(payload);QStringList bodies;for(const auto &p:parts)bodies.append(p.toMap().value("wire_body").toString());QCOMPARE(payload->property("body").toString(),bodies.join("\n\n"));QVERIFY(QMetaObject::invokeMethod(payload,"close"));
        auto *start=view.window->findChild<QObject *>("startDocumentReading");QVERIFY(start);QVERIFY(QMetaObject::invokeMethod(start,"clicked"));auto *review=view.window->findChild<QQuickWindow *>("aiTaskReviewWindow");QVERIFY(review);QTRY_VERIFY(review->isVisible());QCOMPARE(server.requests.size(),0);QVERIFY(QMetaObject::invokeMethod(review,"send"));QTRY_VERIFY2_WITH_TIMEOUT(reader->documentReading().value("phase").toString()=="ready",qPrintable(reader->documentReading().value("message").toString()),15000);QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(server.requests.size(),parts.size()+1);
        for(qsizetype i=0;i<parts.size();++i)QCOMPARE(server.requests[i].mid(server.requests[i].indexOf("\r\n\r\n")+4),bodies[i].toUtf8());const auto merged=reader->documentReading().value("merge_payloads").toStringList();QCOMPARE(merged.size(),1);QCOMPARE(server.requests.last().mid(server.requests.last().indexOf("\r\n\r\n")+4),merged.first().toUtf8());
        QCOMPARE(reader->aiState().value("plan").toMap(),frozen);QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_VERIFY(reader->aiState().value("plan").toMap()!=frozen);QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(reader->aiState().value("plan").toMap().value("parts").toList().first().toMap().value("wire_body").toString().contains("COMPLETED_SYNTHETIC_UNDERSTANDING"));
        reader->setAiInput("action",3);reader->setAiInput("language","French");readerSurfaceForTest(view.window)->setProperty("selection",QVariantMap{{"page",0},{"start",0},{"end",3}});QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_VERIFY(reader->aiState().value("plan").toMap().value("action").toString()=="TranslateSelection");QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(!reader->aiState().value("plan").toMap().value("parts").toList().first().toMap().value("wire_body").toString().contains("COMPLETED_SYNTHETIC_UNDERSTANDING"));
        QDirIterator files(cache,{"document-knowledge-v1.json"},QDir::Files,QDirIterator::Subdirectories);QVERIFY(files.hasNext());const auto cachePath=files.next();QVERIFY(!files.hasNext());QFile saved(cachePath);QVERIFY(saved.open(QIODevice::ReadOnly));const auto bytes=saved.readAll();saved.close();const auto record=QJsonDocument::fromJson(bytes).object();QCOMPARE(record.value("summary").toString(),QString("COMPLETED_SYNTHETIC_UNDERSTANDING [p.1]"));QCOMPARE(record.value("pages").toArray().size(),8);QVERIFY(!reader->hasUnsavedChanges());QVERIFY(reader->error().isEmpty());
        const auto auditPath=cache+"/Audit/ai-requests.jsonl";QFile audit(auditPath);QVERIFY(audit.open(QIODevice::ReadOnly));const auto metadata=audit.readAll();QCOMPARE(metadata.trimmed().split('\n').size(),parts.size()+1);QVERIFY(!metadata.contains("PUBLIC_SYNTHETIC_READING_UNIT"));QVERIFY(!metadata.contains("COMPLETED_SYNTHETIC"));QVERIFY(!metadata.contains("synthetic-reading.pdf"));
        reader->openFile(QUrl::fromLocalFile(path));QTRY_COMPARE(reader->pageCount(),8);QTRY_COMPARE(reader->pendingCommands(),0);QTRY_COMPARE(reader->documentReading().value("phase").toString(),QString("ready"));QVERIFY(reader->documentReading().value("plan").toMap().isEmpty());QCOMPARE(server.requests.size(),parts.size()+1);QVERIFY(saved.open(QIODevice::ReadOnly));QCOMPARE(saved.readAll(),bytes);saved.close();QVERIFY(original.open(QIODevice::ReadOnly));QCOMPARE(original.readAll(),originalBytes);
    }

void ReaderChecks::documentReadingFailureRetrySettingsAndReopenKeepTheReaderUsable() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto previous=qgetenv("LYRA_READER_DOCUMENT_CACHE_DIR");const auto restore=qScopeGuard([&]{qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",previous);});const auto cache=scratch.path()+"/cache";qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",cache.toUtf8());
        MockChatServer server;QVERIFY(server.listen());server.responses.append({{QByteArray("{\"error\":{\"message\":\"synthetic reading failure\"}}")},0,400});MockChatServer::Response held;held.holdLast=true;held.chunks={MockChatServer::delta({{"content","Late reading must not revive after reopen"}}),QByteArray("data: [DONE]\n\n")};server.responses.append(held);
        const auto path=scratch.path()+"/reading-reopen.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));NativeCorpus::Viewer view;QVERIFY(view.window);auto *reader=view.workspace.activeReader();view.workspace.openFile(QUrl::fromLocalFile(path));QTRY_COMPARE(reader->pageCount(),1);QTRY_COMPARE(reader->pendingCommands(),0);readerSurfaceForTest(view.window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic"}});QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"openDocumentReading"));auto *reading=view.window->findChild<QObject *>("documentReadingPopup");QVERIFY(reading);QVERIFY(QMetaObject::invokeMethod(reading,"prepare"));QTRY_COMPARE(reader->documentReading().value("phase").toString(),QString("preview"));QTRY_COMPARE(reader->pendingCommands(),0);auto state=reader->documentReading();QVERIFY(reader->startDocumentReading("local",state.value("plan").toMap(),state.value("token").toString()));QTRY_COMPARE(reader->documentReading().value("phase").toString(),QString("failed"));QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(reader->error().isEmpty());QVERIFY(!reader->hasUnsavedChanges());
        const auto evidence=qEnvironmentVariable("LYRA_READER_AI_EVIDENCE_DIR");if(!evidence.isEmpty()){QVERIFY(QDir().mkpath(evidence));readerSurfaceForTest(view.window)->setProperty("appearance","dark");view.window->resize(380,600);QTest::qWait(100);QVERIFY(view.window->grabWindow().save(evidence+"/reading-failure-dark-narrow.png"));}
        QVERIFY(QMetaObject::invokeMethod(reading,"prepare"));QTRY_COMPARE(reader->documentReading().value("phase").toString(),QString("preview"));QTRY_COMPARE(reader->pendingCommands(),0);state=reader->documentReading();readerSurfaceForTest(view.window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","changed"}});QTRY_COMPARE(reader->documentReading().value("phase").toString(),QString("idle"));QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(!reader->startDocumentReading("local",state.value("plan").toMap(),state.value("token").toString()));QCOMPARE(server.requests.size(),1);
        QVERIFY(QMetaObject::invokeMethod(reading,"prepare"));QTRY_COMPARE(reader->documentReading().value("phase").toString(),QString("preview"));QTRY_COMPARE(reader->pendingCommands(),0);state=reader->documentReading();QVERIFY(reader->startDocumentReading("local",state.value("plan").toMap(),state.value("token").toString()));QTRY_COMPARE(server.requests.size(),2);QTRY_COMPARE_WITH_TIMEOUT(server.activeConnections(),1,10000);reader->openFile(QUrl::fromLocalFile(path));QTRY_COMPARE(reader->pageCount(),1);QTRY_COMPARE(reader->pendingCommands(),0);QTRY_COMPARE_WITH_TIMEOUT(server.activeConnections(),0,10000);QCOMPARE(reader->documentReading().value("phase").toString(),QString("idle"));QVERIFY(!reader->documentReading().value("ready").toBool());QVERIFY(reader->error().isEmpty());QVERIFY(!reading->property("visible").toBool());
        QDirIterator files(cache,{"document-knowledge-v1.json"},QDir::Files,QDirIterator::Subdirectories);QVERIFY(!files.hasNext());
    }

void ReaderChecks::documentReadingPopupKeyboardAndNarrowPayloadStayLocal_data() {
        QTest::addColumn<QString>("theme");QTest::newRow("light")<<QString("light");QTest::newRow("dark")<<QString("dark");
    }

void ReaderChecks::documentReadingPopupKeyboardAndNarrowPayloadStayLocal() {
        QFETCH(QString,theme);MockChatServer server;QVERIFY(server.listen());QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/reading-keyboard.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));NativeCorpus::Viewer view;QVERIFY(view.window);QSignalSpy qmlWarnings(&view.engine,&QQmlEngine::warnings);auto *window=view.window;readerSurfaceForTest(window)->setProperty("appearance",theme);auto *reader=view.workspace.activeReader();view.workspace.openFile(QUrl::fromLocalFile(path));QTRY_COMPARE(reader->pageCount(),1);QTRY_COMPARE(reader->pendingCommands(),0);
        readerSurfaceForTest(window)->setProperty("aiSettings",QVariantMap{{"baseUrl",server.baseUrl()},{"model","synthetic"}});const QVariantMap selection{{"page",0},{"start",0},{"end",3}};readerSurfaceForTest(window)->setProperty("selection",selection);
        auto *panel=window->findChild<QObject *>("aiPanel");QVERIFY(panel);reader->setAiInput("action",3);QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_VERIFY(reader->aiState().value("plan").toMap().value("action").toString()=="TranslateSelection");QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(!reader->documentReading().value("choice_pending").toBool());
        reader->setAiInput("action",0);QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_VERIFY(reader->aiState().value("plan").toMap().value("action").toString()=="SummarizePage");QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(reader->documentReading().value("choice_pending").toBool());auto *skip=view.window->findChild<QObject *>("skipDocumentReadingChoice");QVERIFY(skip);QVERIFY(QMetaObject::invokeMethod(skip,"clicked"));QVERIFY(!reader->documentReading().value("choice_pending").toBool());QCOMPARE(server.requests.size(),0);
        QVERIFY(QMetaObject::invokeMethod(panel,"prepare"));QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(!reader->documentReading().value("choice_pending").toBool());window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);QTest::keyClick(window,Qt::Key_K,Qt::ControlModifier|Qt::ShiftModifier);auto *reading=window->findChild<QObject *>("documentReadingPopup");QVERIFY(reading);QTRY_VERIFY(reading->property("visible").toBool());QTest::keyClick(window,Qt::Key_Escape);QTRY_VERIFY(!reading->property("visible").toBool());QCOMPARE(readerSurfaceForTest(window)->property("selection").toMap(),selection);QCOMPARE(server.requests.size(),0);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openDocumentReading"));QVERIFY(QMetaObject::invokeMethod(reading,"prepare"));QTRY_COMPARE(reader->documentReading().value("phase").toString(),QString("preview"));QTRY_COMPARE(reader->pendingCommands(),0);auto *inspect=window->findChild<QObject *>("inspectDocumentReading");QVERIFY(inspect);QVERIFY(QMetaObject::invokeMethod(inspect,"clicked"));auto *payload=window->findChild<QObject *>("documentReadingPayload");QVERIFY(payload);QTRY_VERIFY(payload->property("visible").toBool());auto *wire=window->findChild<QQuickItem *>("documentReadingPayloadText");verifyReadOnlyKeyboard(window,wire);QVERIFY(!QTest::currentTestFailed());QCOMPARE(server.requests.size(),0);QTest::keyClick(window,Qt::Key_Escape);QTRY_VERIFY(!payload->property("visible").toBool());QVERIFY(reading->property("visible").toBool());QCOMPARE(readerSurfaceForTest(window)->property("selection").toMap(),selection);
        window->resize(380,600);QTest::qWait(100);QVERIFY(reading->property("width").toDouble()<=window->width()-20);QVERIFY(reading->property("height").toDouble()<=window->height()-40);const auto evidenceBase=qEnvironmentVariable("LYRA_READER_AI_EVIDENCE_DIR");const auto evidence=evidenceBase.isEmpty()?QString():evidenceBase+"/"+theme;if(!evidence.isEmpty()){QVERIFY(QDir().mkpath(evidence));QVERIFY(window->grabWindow().save(evidence+"/reading-preview-light-narrow.png"));}QCOMPARE(server.requests.size(),0);reader->stopDocumentReading();QTRY_COMPARE(reader->pendingCommands(),0);
        auto *notice=window->findChild<QObject *>("flattenExportNotice");QVERIFY(notice);
        QVariantList metrics;
        const auto record=[&](const QString &phase) {
            QVariantMap row{{"phase",phase},{"windowWidth",window->width()},{"windowHeight",window->height()}};
            for(const auto *key:{"width","height","implicitWidth","implicitHeight","contentWidth","contentHeight","availableWidth","availableHeight","implicitContentWidth","implicitContentHeight","implicitHeaderHeight","implicitFooterHeight","implicitBackgroundHeight","topPadding","bottomPadding","topInset","bottomInset","spacing","visible"})row.insert(QString::fromLatin1(key),notice->property(key));
            for(const auto *key:{"header","footer","contentItem"})if(auto *item=notice->property(key).value<QQuickItem *>()) {
                QVariantMap sizes{{"type",QString::fromLatin1(item->metaObject()->className())},{"width",item->width()},{"height",item->height()},{"implicitWidth",item->implicitWidth()},{"implicitHeight",item->implicitHeight()},{"visible",item->isVisible()}};
                QVariantList children;for(auto *child:item->childItems())children.append(QVariantMap{{"type",QString::fromLatin1(child->metaObject()->className())},{"x",child->x()},{"y",child->y()},{"width",child->width()},{"height",child->height()},{"implicitHeight",child->implicitHeight()}});sizes.insert("children",children);row.insert(QString::fromLatin1(key),sizes);
            }
            metrics.append(row);qInfo()<<"Flatten intrinsic metrics"<<QJsonDocument::fromVariant(row).toJson(QJsonDocument::Compact);
        };
        record("closed-after-reading-popup");
        QVERIFY(QMetaObject::invokeMethod(reading,"close"));QTRY_VERIFY(!reading->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(notice,"open"));QTRY_VERIFY(notice->property("visible").toBool());QTest::qWait(160);record("open-narrow");
        auto *body=notice->property("contentItem").value<QQuickItem *>();auto *background=notice->property("background").value<QQuickItem *>();auto *header=notice->property("header").value<QQuickItem *>();auto *footer=notice->property("footer").value<QQuickItem *>();QVERIFY(body && background && header && footer);
        const auto validateFrame=[&] {
            const auto frame=background->mapRectToScene(background->boundingRect()).adjusted(-1,-1,1,1);
            const auto content=body->mapRectToScene(body->childrenRect());const auto title=header->mapRectToScene(header->boundingRect()),buttons=footer->mapRectToScene(footer->boundingRect());
            return frame.contains(content) && frame.contains(title) && frame.contains(buttons) && title.bottom()<=content.top()+1 && content.bottom()<=buttons.top()+1;
        };
        QVERIFY2(validateFrame(),"The complete paragraph, title and buttons must fit without overlap");
        if(!evidence.isEmpty())QVERIFY(window->grabWindow().save(evidence+"/flatten-original-narrow.png"));
        window->resize(1100,760);QVERIFY(settleReaderViewport(window));QTest::qWait(100);record("open-wide");QVERIFY(validateFrame());
        if(!evidence.isEmpty()){QVERIFY(window->grabWindow().save(evidence+"/flatten-original-wide.png"));QFile output(evidence+"/flatten-metrics.json");QVERIFY(output.open(QIODevice::WriteOnly));QVERIFY(output.write(QJsonDocument::fromVariant(metrics).toJson())>0);}
        QTest::keyClick(window,Qt::Key_Escape);QTRY_VERIFY(!notice->property("visible").toBool());QCOMPARE(readerSurfaceForTest(window)->property("selection").toMap(),selection);
        QVERIFY(!reader->hasUnsavedChanges());QCOMPARE(server.requests.size(),0);
        const auto loops=qmlBindingLoops(qmlWarnings);QVERIFY2(loops.isEmpty(),qPrintable(loops.join("\n")));

    }

void ReaderChecks::documentInformationBibtexSupportsKeyboardInspectionWithoutWriting() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("synthetic-metadata-inspection.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));QFile original(path);QVERIFY(original.open(QIODevice::ReadOnly));const auto bytes=original.readAll();original.close();
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showDocumentInformation"));QTRY_COMPARE(reader->pendingCommands(),0);QTRY_VERIFY(!readerSurfaceForTest(window)->property("bibtex").toString().isEmpty());
        auto *body=visibleReadOnlyText(window->contentItem(),readerSurfaceForTest(window)->property("bibtex").toString());QVERIFY(body);
        window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);QStringList focusTrail;
        for(int step=0;step<24 && !body->hasActiveFocus();++step) {
            QTest::keyClick(window,Qt::Key_Backtab,Qt::ShiftModifier);auto *focus=window->activeFocusItem();const auto rect=focus?focus->mapRectToScene(focus->boundingRect()):QRectF{};
            focusTrail.append(focus?QString("%1:%2 text=%3 rect=%4,%5,%6,%7").arg(focus->objectName(),QString::fromLatin1(focus->metaObject()->className()),focus->property("text").toString().left(32)).arg(rect.x()).arg(rect.y()).arg(rect.width()).arg(rect.height()):QString("none"));
        }
        qInfo()<<"Document information backward focus trail"<<focusTrail;QVERIFY2(body->hasActiveFocus(),qPrintable(focusTrail.join(" -> ")));
        const auto cursorVisible=[&]{auto rect=body->property("cursorRectangle").toRectF();auto *item=body;while(item){if(item->clip() && !item->boundingRect().adjusted(-1,-1,1,1).contains(rect))return false;auto *parent=item->parentItem();if(parent)rect=item->mapRectToItem(parent,rect);item=parent;}return true;};
        QTRY_VERIFY2(cursorVisible(),qPrintable(focusTrail.join(" -> ")));
        verifyReadOnlyKeyboard(window,body);QVERIFY(!QTest::currentTestFailed());QVERIFY(!reader->hasUnsavedChanges());
        QTest::keyClick(window,Qt::Key_Escape);QTRY_VERIFY(!body->isVisible());QVERIFY(original.open(QIODevice::ReadOnly));QCOMPARE(original.readAll(),bytes);
    }

void ReaderChecks::documentInformationLongBibtexFlowsWithoutObscuringActions_data() {
        QTest::addColumn<QString>("appearance");
        QTest::newRow("light")<<QString("light");QTest::newRow("dark")<<QString("dark");
    }

void ReaderChecks::documentInformationLongBibtexFlowsWithoutObscuringActions() {
        QFETCH(QString,appearance);QTemporaryDir scratch;QVERIFY(scratch.isValid());
        const auto path=scratch.filePath("synthetic-long-bibtex.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/metadata-info.pdf",path));
        QFile original(path);QVERIFY(original.open(QIODevice::ReadOnly));const auto bytes=original.readAll();original.close();
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);window->resize(590,580);readerSurfaceForTest(window)->setProperty("appearance",appearance);
        view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()>0 && !reader->loading() && !reader->pendingCommands());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showDocumentInformation"));QTRY_COMPARE(reader->pendingCommands(),0);
        const auto title=QString("Synthetic paper: ")+QString("long title with Unicode α and original wording ").repeated(80);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"editMetadata",Q_ARG(QVariant,QString("title")),Q_ARG(QVariant,title)));
        QTRY_COMPARE(reader->pendingCommands(),0);const auto bibtex=readerSurfaceForTest(window)->property("bibtex").toString();QVERIFY(bibtex.contains(title.trimmed()));
        auto *body=visibleReadOnlyText(window->contentItem(),bibtex);QVERIFY(body);
        qInfo()<<"Long BibTeX geometry"<<body->height()<<body->property("contentHeight")<<body->width();
        const auto evidence=qEnvironmentVariable("LYRA_READER_TOOLBAR_EVIDENCE");
        if(!evidence.isEmpty())QVERIFY(QDir().mkpath(evidence));
        QVERIFY2(body->height()+1>=body->property("contentHeight").toDouble(),"The entire generated entry must take its place in the outer scroll flow instead of painting over following actions");
        body->forceActiveFocus(Qt::TabFocusReason);window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);
        const auto cursorVisible=[&]{auto rect=body->property("cursorRectangle").toRectF();auto *item=body;while(item){if(item->clip() && !item->boundingRect().adjusted(-1,-1,1,1).contains(rect))return false;auto *parent=item->parentItem();if(parent)rect=item->mapRectToItem(parent,rect);item=parent;}return true;};
        QTest::keyClick(window,Qt::Key_End,Qt::ControlModifier);QTRY_COMPARE(body->property("cursorPosition").toInt(),bibtex.size());QTRY_VERIFY(cursorVisible());
        QTest::keyClick(window,Qt::Key_Home,Qt::ControlModifier);QTRY_COMPARE(body->property("cursorPosition").toInt(),0);QTRY_VERIFY(cursorVisible());
        QTest::keyClick(window,Qt::Key_End,Qt::ControlModifier);QTRY_VERIFY(cursorVisible());
        if(!evidence.isEmpty())QVERIFY(window->grabWindow().save(evidence+"/information-long-narrow-"+appearance+".png"));
        window->resize(820,700);QTRY_VERIFY(body->width()>500);QTRY_VERIFY(body->height()+1>=body->property("contentHeight").toDouble());QTRY_VERIFY(cursorVisible());
        if(!evidence.isEmpty())QVERIFY(window->grabWindow().save(evidence+"/information-long-wide-"+appearance+".png"));
        verifyReadOnlyKeyboard(window,body);QVERIFY(!QTest::currentTestFailed());QVERIFY(!reader->hasUnsavedChanges());
        QTest::keyClick(window,Qt::Key_Escape);QTRY_VERIFY(!body->isVisible());QVERIFY(original.open(QIODevice::ReadOnly));QCOMPARE(original.readAll(),bytes);
    }

void ReaderChecks::documentInformationHeaderAndPropertiesStayReadableWithoutWriting_data() {
        QTest::addColumn<QString>("appearance");QTest::newRow("light")<<QString("light");QTest::newRow("dark")<<QString("dark");
    }

void ReaderChecks::documentInformationHeaderAndPropertiesStayReadableWithoutWriting() {
        QFETCH(QString,appearance);QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("synthetic-information-layout.pdf");
        QVERIFY(QFile::copy(root+"/tests/fixtures/metadata-info.pdf",path));QFile file(path);QVERIFY(file.open(QIODevice::ReadOnly));const auto bytes=file.readAll();file.close();
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);window->resize(590,580);readerSurfaceForTest(window)->setProperty("appearance",appearance);view.workspace.openFile(QUrl::fromLocalFile(path));
        auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()>0 && !reader->loading() && !reader->pendingCommands());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showDocumentInformation"));QTRY_COMPARE(reader->pendingCommands(),0);
        auto *dialog=window->findChild<QObject *>("documentInformationDialog");QVERIFY(dialog);QTRY_VERIFY(dialog->property("visible").toBool());
        auto *done=visualItem(window->contentItem(),"documentInformationDone");QVERIFY(done);QTRY_VERIFY(done->hasActiveFocus());QCOMPARE(done->property("text").toString(),QString("Done"));
        auto *header=dialog->property("header").value<QQuickItem *>();auto *body=dialog->property("contentItem").value<QQuickItem *>();auto *background=dialog->property("background").value<QQuickItem *>();auto *colors=readerSurfaceForTest(window)->property("colors").value<QObject *>();QVERIFY(header && body && background && colors);
        QCOMPARE(background->property("color").value<QColor>(),colors->property("panelBg").value<QColor>());
        const auto headerRect=header->mapRectToScene(header->boundingRect()),bodyRect=body->mapRectToScene(body->boundingRect()),doneRect=done->mapRectToScene(done->boundingRect());
        QVERIFY(headerRect.contains(doneRect));QVERIFY(headerRect.bottom()<=bodyRect.top()+1);QVERIFY(QRectF(QPointF(),window->size()).contains(headerRect));
        const auto evidence=qEnvironmentVariable("LYRA_READER_TOOLBAR_EVIDENCE");if(!evidence.isEmpty()){QVERIFY(QDir().mkpath(evidence));QVERIFY(window->grabWindow().save(evidence+"/information-header-"+appearance+".png"));}
        window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);QTest::keyClick(window,Qt::Key_Return);QTRY_VERIFY(!dialog->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showDocumentInformation"));QTRY_COMPARE(reader->pendingCommands(),0);QTRY_VERIFY(done->hasActiveFocus());QTest::keyClick(window,Qt::Key_Escape);QTRY_VERIFY(!dialog->property("visible").toBool());
        QVERIFY(!reader->hasUnsavedChanges());QVERIFY(file.open(QIODevice::ReadOnly));QCOMPARE(file.readAll(),bytes);
    }

void ReaderChecks::recognisedMetadataCorrectionsStayWithTheirDocument_data() {
        QTest::addColumn<QString>("route");QTest::newRow("reopen")<<QString("reopen");QTest::newRow("other-tab")<<QString("other-tab");QTest::newRow("same-url-new-generation")<<QString("same-url-new-generation");QTest::newRow("author-separator")<<QString("author-separator");QTest::newRow("window-transfer")<<QString("window-transfer");
    }

void ReaderChecks::recognisedMetadataCorrectionsStayWithTheirDocument() {
        QFETCH(QString,route);QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("synthetic-metadata-draft.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/metadata-info.pdf",path));
        QFile file(path);QVERIFY(file.open(QIODevice::ReadOnly));const auto bytes=file.readAll();file.close();
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *first=view.workspace.activeReader();QTRY_VERIFY(first->pageCount()>0 && !first->loading() && !first->pendingCommands());
        const auto show=[&]{return QMetaObject::invokeMethod(readerSurfaceForTest(window),"showDocumentInformation");};QVERIFY(show());QTRY_COMPARE(first->pendingCommands(),0);QTRY_VERIFY(window->findChild<QObject *>("documentInformationDialog")->property("opened").toBool());
        std::function<QQuickItem *(QQuickItem *,const QString &)> editor=[&](QQuickItem *item,const QString &key)->QQuickItem * {
            if(item->property("modelData").toMap().value("key").toString()==key)
                for(auto *child:item->childItems())if(child->metaObject()->indexOfSignal("textEdited()")>=0)return child;
            for(auto *child:item->childItems())if(auto *found=editor(child,key))return found;
            return nullptr;
        };
        auto *title=editor(window->contentItem(),"title");QVERIFY(title);const auto originalTitle=title->property("text").toString();QVERIFY(!originalTitle.isEmpty());
        title->forceActiveFocus(Qt::TabFocusReason);window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);QTRY_VERIFY(title->hasActiveFocus());QTest::keyClick(window,Qt::Key_A,Qt::ControlModifier);for(char key:QByteArray("Corrected synthetic reader A"))QTest::keyClick(window,key);QTRY_COMPARE(first->pendingCommands(),0);
        const auto corrected=readerSurfaceForTest(window)->property("bibtex").toString();qInfo()<<"Metadata native input"<<title->property("text")<<corrected;QVERIFY(corrected.contains("Corrected synthetic reader A"));
        std::unique_ptr<NativeCorpus::Viewer> destination;
        QTest::keyClick(window,Qt::Key_Escape);QTRY_VERIFY(!window->findChild<QObject *>("documentInformationDialog")->property("visible").toBool());
        if(route=="reopen") {
            QVERIFY(show());QTRY_COMPARE(first->pendingCommands(),0);title=editor(window->contentItem(),"title");QVERIFY(title);QCOMPARE(title->property("text").toString(),QString("Corrected synthetic reader A"));QCOMPARE(readerSurfaceForTest(window)->property("bibtex").toString(),corrected);
            bool edited=false;for(auto *label:title->parentItem()->findChildren<QQuickItem *>())edited|=label->property("text").toString()=="Edited";QVERIFY2(edited,"The corrected field must show Edited rather than its original provenance");
        } else if(route=="other-tab") {
            view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));auto *second=view.workspace.activeReader();QVERIFY(second!=first);QTRY_VERIFY(second->pageCount()>0 && !second->loading() && !second->pendingCommands());QCOMPARE(readerSurfaceForTest(window)->property("infoData").toMap(),second->data().value("document_info").toMap());QVERIFY(show());QTRY_COMPARE(second->pendingCommands(),0);
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"editMetadata",Q_ARG(QVariant,QString("year")),Q_ARG(QVariant,QString("2099"))));QTRY_COMPARE(second->pendingCommands(),0);QVERIFY(!readerSurfaceForTest(window)->property("bibtex").toString().contains("Corrected synthetic reader A"));QVERIFY(readerSurfaceForTest(window)->property("bibtex").toString().contains("2099"));QVERIFY(!second->hasUnsavedChanges());
            QTest::keyClick(window,Qt::Key_Escape);view.workspace.selectTab(0);QTRY_COMPARE(view.workspace.activeReader(),first);QVERIFY(show());QTRY_COMPARE(first->pendingCommands(),0);QCOMPARE(readerSurfaceForTest(window)->property("bibtex").toString(),corrected);title=editor(window->contentItem(),"title");QVERIFY(title);QCOMPARE(title->property("text").toString(),QString("Corrected synthetic reader A"));
        } else if(route=="author-separator") {
            QVERIFY(show());QTRY_VERIFY(window->findChild<QObject *>("documentInformationDialog")->property("opened").toBool());auto *authors=editor(window->contentItem(),"authors");QVERIFY(authors);authors->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(authors->hasActiveFocus());QTest::keyClick(window,Qt::Key_A,Qt::ControlModifier);
            for(char key:QByteArray("Alpha; "))QTest::keyClick(window,key);QTRY_COMPARE(first->pendingCommands(),0);QCOMPARE(authors->property("text").toString(),QString("Alpha; "));
            for(char key:QByteArray("Beta"))QTest::keyClick(window,key);QTRY_COMPARE(first->pendingCommands(),0);QCOMPARE(authors->property("text").toString(),QString("Alpha; Beta"));QVERIFY(readerSurfaceForTest(window)->property("bibtex").toString().contains("author = {Alpha and Beta}"));
        } else if(route=="window-transfer") {
            view.workspace.newTab();view.workspace.selectTab(0);QTRY_COMPARE(view.workspace.activeReader(),first);destination=std::make_unique<NativeCorpus::Viewer>();QVERIFY(destination->window);const auto draft=first->metadataDraft();QVERIFY(!draft.isEmpty());
            QVERIFY(settleReaderViewport(window));const auto error=view.workspace.transferActiveTabTo(&destination->workspace);QVERIFY2(error.isEmpty(),qPrintable(error));QTRY_COMPARE(destination->workspace.activeReader(),first);QCOMPARE(first->metadataDraft(),draft);window=destination->window;window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);
            QVERIFY(show());QTRY_COMPARE(first->pendingCommands(),0);QCOMPARE(readerSurfaceForTest(window)->property("bibtex").toString(),corrected);title=editor(window->contentItem(),"title");QVERIFY(title);QCOMPARE(title->property("text").toString(),QString("Corrected synthetic reader A"));
        } else {
            const auto generation=first->documentGeneration();first->openFile(QUrl::fromLocalFile(path));QTRY_VERIFY(first->documentGeneration()!=generation && !first->loading() && !first->pendingCommands());QVERIFY(show());QTRY_COMPARE(first->pendingCommands(),0);title=editor(window->contentItem(),"title");QVERIFY(title);QCOMPARE(title->property("text").toString(),originalTitle);QVERIFY(!readerSurfaceForTest(window)->property("bibtex").toString().contains("Corrected synthetic reader A"));
        }
        QVERIFY(!first->hasUnsavedChanges());QTest::keyClick(window,Qt::Key_Escape);QVERIFY(file.open(QIODevice::ReadOnly));QCOMPARE(file.readAll(),bytes);
    }

void ReaderChecks::metadataDraftResetRetainsANewerReentrantDocument() {
        ReaderController reader;const auto original=QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"),replacement=QUrl::fromLocalFile(root+"/tests/fixtures/metadata-info.pdf");reader.openFile(original);QTRY_VERIFY(reader.pageCount()>0 && !reader.loading() && !reader.pendingCommands());
        reader.setMetadataDraft({{"texts",QVariantMap{{"title","Synthetic panel correction"}}}});bool replaced=false;
        const auto connection=connect(&reader,&ReaderController::metadataDraftChanged,&reader,[&]{if(!replaced && reader.metadataDraft().isEmpty()){replaced=true;reader.openFile(replacement);}});
        reader.openFile(original);QTRY_VERIFY(replaced && reader.pageCount()>0 && !reader.loading() && !reader.pendingCommands());QObject::disconnect(connection);
        QCOMPARE(reader.fileUrl(),replacement);QCOMPARE(reader.title(),QString("metadata-info.pdf"));QVERIFY(reader.metadataDraft().isEmpty());QVERIFY(!reader.hasUnsavedChanges());
    }

void ReaderChecks::exportSavePanelsSuggestOriginalNamesAndResetTheirFormat_data() {
        QTest::addColumn<QString>("kind");QTest::addColumn<QString>("filename");
        for(const auto &row:QList<QPair<QString,QString>>{{"annotations","Synthetic paper.v2 (annotated).PDF"},{"forms","Synthetic paper.v2 (filled).PDF"},{"flattened","Synthetic paper.v2 (flattened).PDF"},{"properties","Synthetic paper.v2 (properties).PDF"},{"pages","Synthetic paper.v2 (page edits).PDF"},{"extract","Synthetic paper.v2 (pages page 1).pdf"},{"annotation-text","Synthetic paper.v2 (annotations).md"},{"bibtex","synthetic2026example.bib"}})QTest::newRow(qPrintable(row.first))<<row.first<<row.second;
    }

void ReaderChecks::exportSavePanelsSuggestOriginalNamesAndResetTheirFormat() {
        QFETCH(QString,kind);QFETCH(QString,filename);QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("Synthetic paper.v2.PDF");QVERIFY(QFile::copy(root+"/tests/fixtures/metadata-info.pdf",path));
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()>0 && !reader->loading() && !reader->pendingCommands());
        reader->submit("document_info");QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"editDocumentProperty",Q_ARG(QVariant,QString("title")),Q_ARG(QVariant,QString("Changed synthetic title"))));
        reader->submit("bibtex",{{"draft",QVariantMap{{"title","Example"},{"authors",QVariantList{"Synthetic"}},{"venue",""},{"year","2026"},{"doi",""},{"arxiv_id",""}}}});QTRY_COMPARE(reader->pendingCommands(),0);
        readerSurfaceForTest(window)->setProperty("selectedPages",QVariantList{0});
        auto *save=window->findChild<QObject *>("documentSaveDialog");QVERIFY(save);
        QQmlExpression forceFallback(QQmlEngine::contextForObject(save),save,"options = FileDialog.DontUseNativeDialog");forceFallback.evaluate();QVERIFY(!forceFallback.hasError());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"chooseExport",Q_ARG(QVariant,kind)));QTRY_VERIFY(save->property("visible").toBool());
        const auto filenameField=[]()->QQuickItem * {for(auto *candidate:QGuiApplication::allWindows())if(auto *quick=qobject_cast<QQuickWindow *>(candidate))if(quick->isVisible())if(auto *field=visualItem(quick->contentItem(),"fileNameTextField"))if(field->isVisible())return field;return nullptr;};
        QTRY_VERIFY(filenameField());QCOMPARE(filenameField()->property("text").toString(),filename);
        QCOMPARE(save->property("currentFile").toUrl(),QUrl::fromLocalFile(scratch.filePath(filename)));QCOMPARE(save->property("currentFolder").toUrl().toLocalFile(),scratch.path());
        const QMap<QString,QString> titles{{"annotations","Save Annotated Copy"},{"forms","Save Filled Form Copy"},{"flattened","Export as Flattened Copy"},{"properties","Save Document Properties Copy"},{"pages","Save Edited Copy"},{"extract","Extract Pages"},{"annotation-text","Export Annotations"},{"bibtex","Save BibTeX"}};QCOMPARE(save->property("title").toString(),titles.value(kind));
        if(kind=="annotation-text") {
            auto *filter=save->property("selectedNameFilter").value<QObject *>();QVERIFY(filter);
            std::function<QQuickItem *(QQuickItem *)> findFormat=[&](QQuickItem *item)->QQuickItem * {if(item->isVisible() && item->property("count").toInt()==2 && item->property("currentText").toString().contains("(*.md)"))return item;for(auto *child:item->childItems())if(auto *found=findFormat(child))return found;return nullptr;};
            auto *format=findFormat(filenameField()->window()->contentItem());QVERIFY(format);format->window()->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),format->window());format->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(format->hasActiveFocus());QTest::keyClick(format->window(),Qt::Key_Down);QTRY_COMPARE(filter->property("index").toInt(),1);QTRY_COMPARE(format->property("currentText").toString(),QString("CSV (*.csv)"));
            QTRY_COMPARE(save->property("currentFile").toUrl(),QUrl::fromLocalFile(scratch.filePath("Synthetic paper.v2 (annotations).csv")));
            QTRY_COMPARE(filenameField()->property("text").toString(),QString("Synthetic paper.v2 (annotations).csv"));auto *entry=filenameField();entry->forceActiveFocus(Qt::TabFocusReason);auto *panel=entry->window();QVERIFY(panel);panel->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),panel);QTest::keyClick(panel,Qt::Key_A,Qt::ControlModifier);for(char key:QByteArray("My chosen name.csv"))QTest::keyClick(panel,key);QCOMPARE(entry->property("text").toString(),QString("My chosen name.csv"));
            format->forceActiveFocus();QTRY_VERIFY(format->hasActiveFocus());QTest::keyClick(format->window(),Qt::Key_Up);QTRY_COMPARE(filter->property("index").toInt(),0);QTRY_COMPARE(save->property("selectedFile").toUrl(),QUrl::fromLocalFile(scratch.filePath("My chosen name.md")));QCOMPARE(filenameField()->property("text").toString(),QString("My chosen name.md"));
            QQuickWindow foreignOwner;FileDialogNavigation navigation;QVERIFY(!navigation.setSaveName(save,&foreignOwner,QUrl::fromLocalFile(scratch.filePath("foreign.csv"))));QCOMPARE(filenameField()->property("text").toString(),QString("My chosen name.md"));
            entry->forceActiveFocus();QTest::keyClick(panel,Qt::Key_A,Qt::ControlModifier);QTest::keyClick(panel,Qt::Key_Backspace);format->forceActiveFocus();QTRY_VERIFY(format->hasActiveFocus());QTest::keyClick(format->window(),Qt::Key_Down);QTRY_COMPARE(filter->property("index").toInt(),1);QTRY_COMPARE(filenameField()->property("text").toString(),QString("Synthetic paper.v2 (annotations).csv"));
            entry->forceActiveFocus();QTest::keyClick(panel,Qt::Key_A,Qt::ControlModifier);for(char key:QByteArray("exports/Nested report.csv"))QTest::keyClick(panel,key);format->forceActiveFocus();QTRY_VERIFY(format->hasActiveFocus());QTest::keyClick(format->window(),Qt::Key_Up);QTRY_COMPARE(filter->property("index").toInt(),0);QTRY_COMPARE(filenameField()->property("text").toString(),QString("exports/Nested report.md"));QCOMPARE(save->property("selectedFile").toUrl(),QUrl::fromLocalFile(scratch.filePath("exports/Nested report.md")));

        }
        QVERIFY(QMetaObject::invokeMethod(save,"reject"));QTRY_VERIFY(!save->property("visible").toBool());QVERIFY(readerSurfaceForTest(window)->property("exportContext").isNull());
        if(kind=="annotation-text") {
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"chooseExport",Q_ARG(QVariant,kind)));QTRY_VERIFY(save->property("visible").toBool());QCOMPARE(save->property("currentFile").toUrl(),QUrl::fromLocalFile(scratch.filePath(filename)));auto *filter=save->property("selectedNameFilter").value<QObject *>();QVERIFY(filter);QCOMPARE(filter->property("index").toInt(),0);QVERIFY(QMetaObject::invokeMethod(save,"reject"));
        }
        QVERIFY(QFile::exists(path));QVERIFY(!reader->hasUnsavedChanges());
    }

void ReaderChecks::exportSavePanelFollowsOriginalIdentityAcrossWorkingRevisionsAndReopens_data() {
        QTest::addColumn<QString>("route");for(const auto *route:{"working-save-as","reopen-pending","reopen-open-panel","different-tab","cancelled-accept"})QTest::newRow(route)<<QString(route);
    }

void ReaderChecks::exportSavePanelFollowsOriginalIdentityAcrossWorkingRevisionsAndReopens() {
        QFETCH(QString,route);QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("Original synthetic source.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",path));NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *owner=view.workspace.activeReader();QTRY_VERIFY(owner->pageCount()>0 && !owner->loading() && !owner->pendingCommands());
        auto *save=window->findChild<QObject *>("documentSaveDialog");QVERIFY(save);
        if(route=="working-save-as") {
            owner->submit("page_stage",{{"operation",QVariantMap{{"Rotate",QVariantMap{{"pages",QVariantList{0}},{"quarter_turns",1}}}}}});QTRY_COMPARE(owner->pendingCommands(),0);QVERIFY(owner->data().value("document_revision").toString()!=path);
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"saveDocument",Q_ARG(QVariant,true)));QTRY_VERIFY(save->property("visible").toBool());QCOMPARE(save->property("currentFile").toUrl(),QUrl::fromLocalFile(scratch.filePath("Original synthetic source (page edits).pdf")));QCOMPARE(save->property("title").toString(),QString("Save Edited Copy"));QVERIFY(QMetaObject::invokeMethod(save,"reject"));
        } else {
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"chooseExport",Q_ARG(QVariant,QString("annotations"))));
            if(route=="reopen-pending") {owner->openFile(QUrl::fromLocalFile(path));QTRY_VERIFY(!owner->loading() && owner->pageCount()>0 && !owner->pendingCommands());QVERIFY(!save->property("visible").toBool());QVERIFY(readerSurfaceForTest(window)->property("exportContext").isNull());}
            else {
                QTRY_VERIFY(save->property("visible").toBool());
                if(route=="cancelled-accept") {QVERIFY(QMetaObject::invokeMethod(save,"reject"));const auto stale=scratch.filePath("must-not-exist.pdf");QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"exportTo",Q_ARG(QVariant,QUrl::fromLocalFile(stale))));QTRY_COMPARE(owner->pendingCommands(),0);QVERIFY(!QFileInfo::exists(stale));}
                else if(route=="reopen-open-panel") {owner->openFile(QUrl::fromLocalFile(path));QTRY_VERIFY(!owner->loading() && owner->pageCount()>0 && !owner->pendingCommands());QVERIFY(!save->property("visible").toBool());QVERIFY(readerSurfaceForTest(window)->property("exportContext").isNull());}
                else {view.workspace.newTab();auto *other=view.workspace.activeReader();QVERIFY(other!=owner);QCOMPARE(readerSurfaceForTest(window)->property("exportContext").toMap().value("reader").value<ReaderController *>(),owner);QCOMPARE(save->property("currentFile").toUrl(),QUrl::fromLocalFile(scratch.filePath("Original synthetic source (annotated).pdf")));QVERIFY(QMetaObject::invokeMethod(save,"reject"));QVERIFY(other->data().value("save_current_annotations").isNull());}
            }
        }
    }

void ReaderChecks::documentPropertiesDraftsKeepTheirOwnerAndUseDirtyWriteGates_data() {
        QTest::addColumn<QString>("route");QTest::addColumn<QString>("appearance");for(const auto &appearance:{QString("light"),QString("dark")})for(const auto *route:{"initial-gates","reopen","regenerate","other-tab","signed-copy","staged-revision","pending-note","copy-save","replace-save"})QTest::newRow(qPrintable(QString(route)+"-"+appearance))<<QString(route)<<appearance;
    }

void ReaderChecks::documentPropertiesDraftsKeepTheirOwnerAndUseDirtyWriteGates() {
        QFETCH(QString,route);QFETCH(QString,appearance);QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("synthetic-properties-draft.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/"+(route=="signed-copy"?QString("signed-signature.pdf"):QString("metadata-info.pdf")),path));
        QFile file(path);QVERIFY(file.open(QIODevice::ReadOnly));const auto bytes=file.readAll();file.close();NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);readerSurfaceForTest(window)->setProperty("appearance",appearance);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()>0 && !reader->loading() && !reader->pendingCommands());
        const auto show=[&]{return QMetaObject::invokeMethod(readerSurfaceForTest(window),"showDocumentInformation");};QVERIFY(show());QTRY_COMPARE(reader->pendingCommands(),0);auto *dialog=window->findChild<QObject *>("documentInformationDialog");QVERIFY(dialog);QTRY_VERIFY(dialog->property("opened").toBool());
        std::function<QQuickItem *(QQuickItem *,const QString &,bool)> find=[&](QQuickItem *item,const QString &name,bool input)->QQuickItem * {
            if(item->isVisible() && item->metaObject()->indexOfSignal(input?"textEdited()":"clicked()")>=0) {
                auto *accessible=QAccessible::queryAccessibleInterface(item);
                if((input && accessible && accessible->text(QAccessible::Name)==name) || (!input && item->property("text").toString()==name))return item;
            }
            for(auto *child:item->childItems())if(auto *found=find(child,name,input))return found;return nullptr;
        };
        auto *title=find(window->contentItem(),"Title",true),*copy=find(window->contentItem(),"Save Copy…",false),*replace=find(window->contentItem(),"Write to This File…",false);QVERIFY(title && copy && replace);
        if(route=="initial-gates") {QVERIFY(!copy->isEnabled());QVERIFY(!replace->isEnabled());auto *colors=readerSurfaceForTest(window)->property("colors").value<QObject *>();QVERIFY(colors);QCOMPARE(QQmlProperty(copy,"palette.buttonText").read().value<QColor>(),colors->property("textDisabled").value<QColor>());QCOMPARE(QQmlProperty(replace,"palette.buttonText").read().value<QColor>(),colors->property("textDisabled").value<QColor>());}
        else {
            title->forceActiveFocus(Qt::TabFocusReason);window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);QTRY_VERIFY(title->hasActiveFocus());QTest::keyClick(window,Qt::Key_A,Qt::ControlModifier);for(char key:QByteArray("New raw PDF title"))QTest::keyClick(window,key);QCOMPARE(title->property("text").toString(),QString("New raw PDF title"));
            if(route=="signed-copy") {QVERIFY(readerSurfaceForTest(window)->property("originalReadOnly").toBool());QVERIFY(copy->isEnabled());QVERIFY(!replace->isEnabled());}
            else if(route=="staged-revision") {
                reader->submit("page_stage",{{"operation",QVariantMap{{"Rotate",QVariantMap{{"pages",QVariantList{0}},{"quarter_turns",1}}}}}});QTRY_COMPARE(reader->pendingCommands(),0);QTRY_VERIFY(!readerSurfaceForTest(window)->property("infoData").toMap().isEmpty());QCOMPARE(title->property("text").toString(),QString("New raw PDF title"));QVERIFY(copy->isEnabled());QVERIFY(!replace->isEnabled());
                reader->submit("document_save");QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QTRY_VERIFY(!readerSurfaceForTest(window)->property("infoData").toMap().isEmpty());QCOMPARE(title->property("text").toString(),QString("New raw PDF title"));QVERIFY(copy->isEnabled() && replace->isEnabled());
            } else if(route=="pending-note") {
                const auto created=reader->submit("mark_create",{{"entry",QVariantMap{{"kind","square"},{"version",1},{"page",0},{"rect",QVariantMap{{"x",20},{"y",50},{"width",80},{"height",40}}},{"strokeWidth",2},{"color","#E8BC5580"},{"note","Cached note"}}}});QVERIFY(created);QTRY_COMPARE(reader->pendingCommands(),0);const auto id=reader->data().value("marks").toMap().value("selected_id").toString();QVERIFY(!id.isEmpty());reader->setNoteDraft(id,"Unflushed local text");QVERIFY(copy->isEnabled());QVERIFY(!replace->isEnabled());QCOMPARE(title->property("text").toString(),QString("New raw PDF title"));QCOMPARE(reader->noteDrafts().value(id).toString(),QString("Unflushed local text"));
            } else if(route=="copy-save" || route=="replace-save") {
                QQmlExpression payload(QQmlEngine::contextForObject(dialog),dialog,"draft()");auto arguments=payload.evaluate().toMap();QVERIFY(!payload.hasError());QCOMPARE(arguments.value("title").toString(),QString("New raw PDF title"));
                if(route=="copy-save") {
                    const auto copyPath=scratch.filePath("properties-copy.pdf");arguments.insert("destination",copyPath);reader->submit("save_properties",arguments);QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(QFile::exists(copyPath));ReaderController copied;copied.openFile(QUrl::fromLocalFile(copyPath));QTRY_VERIFY(copied.pageCount()>0 && !copied.loading() && !copied.pendingCommands());copied.submit("document_info");QTRY_COMPARE(copied.pendingCommands(),0);QCOMPARE(copied.data().value("document_info").toMap().value("title").toString(),QString("New raw PDF title"));QCOMPARE(title->property("text").toString(),QString("New raw PDF title"));QVERIFY(copy->isEnabled());
                } else {
                    QSignalSpy completed(reader,&ReaderController::commandFinished);reader->submit("replace_properties",arguments);QTRY_VERIFY_WITH_TIMEOUT(!reader->loading() && !reader->pendingCommands() && readerSurfaceForTest(window)->property("infoData").toMap().value("title").toString()=="New raw PDF title",10000);QVERIFY(reader->documentPropertiesDraft().isEmpty());QVERIFY(!copy->isEnabled() && !replace->isEnabled());QString backup;for(const auto &event:completed)if(event[1].toString()=="replace_properties")backup=event[2].toMap().value("backup_path").toString();QVERIFY(!backup.isEmpty());QFile saved(backup);QVERIFY(saved.open(QIODevice::ReadOnly));QCOMPARE(saved.readAll(),bytes);
                }
            }
            else if(route=="regenerate") {QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"editMetadata",Q_ARG(QVariant,QString("year")),Q_ARG(QVariant,QString("2099"))));QTRY_COMPARE(reader->pendingCommands(),0);QCOMPARE(title->property("text").toString(),QString("New raw PDF title"));QVERIFY(copy->isEnabled() && replace->isEnabled());}
            else {
                QTest::keyClick(window,Qt::Key_Escape);QTRY_VERIFY(!dialog->property("visible").toBool());
                if(route=="other-tab") {view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));auto *other=view.workspace.activeReader();QTRY_VERIFY(other!=reader && other->pageCount()>0 && !other->loading() && !other->pendingCommands());QVERIFY(show());QTRY_COMPARE(other->pendingCommands(),0);auto *otherTitle=find(window->contentItem(),"Title",true);QVERIFY(otherTitle);QVERIFY(otherTitle->property("text").toString()!="New raw PDF title");QTest::keyClick(window,Qt::Key_Escape);QTRY_VERIFY(!dialog->property("visible").toBool());view.workspace.selectTab(0);}
                QVERIFY(show());QTRY_COMPARE(reader->pendingCommands(),0);title=find(window->contentItem(),"Title",true);QVERIFY(title);QCOMPARE(title->property("text").toString(),QString("New raw PDF title"));QVERIFY(copy->isEnabled() && replace->isEnabled());
            }
        }
        if(route!="pending-note")QVERIFY(!reader->hasUnsavedChanges());QTest::keyClick(window,Qt::Key_Escape);QVERIFY(file.open(QIODevice::ReadOnly));if(route=="staged-revision" || route=="replace-save")QVERIFY(file.readAll()!=bytes);else QCOMPARE(file.readAll(),bytes);
    }

void ReaderChecks::annotationRecoveryBelongsToTheConfirmedReaderAndGeneration() {
    QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign).*"));
    ReadingPreferenceGuard preferences;
    QTemporaryDir scratch;
    QVERIFY(scratch.isValid());
    const auto path = scratch.filePath("broken.pdf");
    QVERIFY(QFile::copy(root + "/tests/fixtures/text-page.pdf", path));
    const auto url = QUrl::fromLocalFile(path);
    NativeCorpus::Viewer view;
    auto *window = view.window;
    QVERIFY(window);
    auto *pane = readerSurfaceForTest(window);
    pane->setProperty("reduceMotion", true);
    view.workspace.openFile(url);
    auto *reader = view.workspace.activeReader();
    const auto marks = [&] { return reader->data().value("marks").toMap(); };
    QTRY_VERIFY(reader->pageCount() == 1 && !reader->pendingCommands() && marks().contains("path"));
    reader->submit("bookmark_create", {{"page", 0}, {"title", "Keep until confirmed"}, {"yPt", 40}});
    QTRY_VERIFY(!reader->pendingCommands() && marks().value("bookmarks").toList().size() == 1);
    QFile records(marks().value("path").toString());
    QVERIFY(records.open(QIODevice::ReadOnly));
    const auto bytes = records.readAll();
    records.close();
    QFile pending(QFileInfo(records).dir().filePath("changes.json"));
    QVERIFY(pending.open(QIODevice::ReadOnly));
    const auto intact = pending.readAll();
    pending.close();
    QVERIFY(pending.open(QIODevice::WriteOnly | QIODevice::Truncate));
    QCOMPARE(pending.write("broken pending"), 14);
    pending.close();
    auto *button = pane->findChild<QQuickItem *>("recoverAnnotationDrafts");
    auto *dialog = pane->findChild<QObject *>("annotationDraftRecovery");
    QVERIFY(button && dialog);
    QVERIFY(!button->isVisible());
    auto openReview = [&] {
        QTRY_VERIFY(button->isVisible() && button->isEnabled() && button->width() > 0);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          button->mapToScene(button->boundingRect().center()).toPoint());
        QTRY_VERIFY(dialog->property("opened").toBool());
    };
    reader->openFile(url);
    QTRY_VERIFY(!reader->pendingCommands() && marks().value("can_recover").toBool());
    QVERIFY(settleReaderViewport(window));
    openReview();
    QVERIFY(clickDialogButton(window, dialog, "Cancel"));
    QTRY_VERIFY(!dialog->property("visible").toBool());
    openReview();
    view.workspace.openFile(QUrl::fromLocalFile(root + "/tests/fixtures/multipage.pdf"));
    auto *other = view.workspace.activeReader();
    QVERIFY(other != reader);
    QTRY_VERIFY(!dialog->property("visible").toBool() && other->pageCount() == 3 && !other->pendingCommands());
    QVERIFY(!button->isVisible());
    view.workspace.selectTab(0);
    QTRY_COMPARE(view.workspace.activeReader(), reader);
    QVERIFY(settleReaderViewport(window));
    openReview();
    reader->openFile(url);
    QTRY_VERIFY(!dialog->property("visible").toBool() && !reader->pendingCommands() && marks().value("can_recover").toBool());
    QCOMPARE(marks().value("bookmarks").toList().size(), 1);
    QVERIFY(pending.open(QIODevice::ReadOnly));
    QCOMPARE(pending.readAll(), QByteArray("broken pending"));
    pending.close();
    QVERIFY(settleReaderViewport(window));
    openReview();
    // A second writer repairs the cache while the question is on screen.
    QVERIFY(pending.open(QIODevice::WriteOnly | QIODevice::Truncate));
    QCOMPARE(pending.write(intact), intact.size());
    pending.close();
    QVERIFY(clickDialogButton(window, dialog, "OK"));
    QTRY_VERIFY(!dialog->property("visible").toBool() && !reader->pendingCommands() && !reader->error().isEmpty());
    QVERIFY(pending.open(QIODevice::ReadOnly));
    QCOMPARE(pending.readAll(), intact);
    pending.close();
    reader->openFile(url);
    QTRY_VERIFY(!reader->pendingCommands() && marks().value("bookmarks").toList().size() == 1);
    QVERIFY(!button->isVisible());
    QVERIFY(pending.open(QIODevice::WriteOnly | QIODevice::Truncate));
    QCOMPARE(pending.write("broken pending"), 14);
    pending.close();
    reader->openFile(url);
    QTRY_VERIFY(!reader->pendingCommands() && marks().value("can_recover").toBool());
    QVERIFY(settleReaderViewport(window));
    openReview();
    QVERIFY(clickDialogButton(window, dialog, "OK"));
    QTRY_VERIFY(!dialog->property("visible").toBool() && !reader->pendingCommands() && marks().contains("recovery_backup"));
    QVERIFY(!button->isVisible());
    QVERIFY(marks().value("bookmarks").toList().isEmpty());
    const QDir backup(marks().value("recovery_backup").toString());
    QCOMPARE(QFileInfo(backup.absolutePath()).dir(), QFileInfo(records).dir());
    QFile saved(backup.filePath("annotations.json"));
    QVERIFY(saved.open(QIODevice::ReadOnly));
    QCOMPARE(saved.readAll(), bytes);
    QFile changes(backup.filePath("changes.json"));
    QVERIFY(changes.open(QIODevice::ReadOnly));
    QCOMPARE(changes.readAll(), QByteArray("broken pending"));
    QTRY_VERIFY(visualItem(window->contentItem(), "annotationBackupNotice"));
    auto *notice = visualItem(window->contentItem(), "annotationBackupNotice");
    QVERIFY(notice->isVisible());
    QVERIFY(notice->property("message").toString().contains(backup.absolutePath()));
    view.workspace.selectTab(1);
    QTRY_VERIFY(!visualItem(window->contentItem(), "annotationBackupNotice"));
}
