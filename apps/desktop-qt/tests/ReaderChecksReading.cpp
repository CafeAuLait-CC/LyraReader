#include "ReaderChecks.h"
#include "ReaderChecksSupport.h"

void ReaderChecks::nightNeutralEdgesMatchTheSharedCoverageGolden() {
        const std::array<int,6> levels{0,64,128,192,204,255};
        const std::array<QColor,6> expected{QColor(201,197,189),QColor(187,183,176),QColor(166,162,156),QColor(130,127,121),QColor(120,117,112),QColor(36,34,30)};
        QImage image(6,1,QImage::Format_ARGB32);
        for(int i=0;i<6;++i) {
            const auto source=QColor(levels[i],levels[i],levels[i],137);image.setPixelColor(i,0,source);
            const auto actual=PaperAppearance::displayColor(source,2);
            QVERIFY2(std::abs(actual.red()-expected[i].red())<=1 && std::abs(actual.green()-expected[i].green())<=1 && std::abs(actual.blue()-expected[i].blue())<=1,qPrintable(actual.name()+" expected "+expected[i].name()));
            QCOMPARE(actual.alpha(),137);
        }
        const auto converted=PaperAppearance::displayImage(image,2);
        for(int i=0;i<6;++i){const auto actual=converted.pixelColor(i,0);QVERIFY(std::abs(actual.red()-expected[i].red())<=1);QVERIFY(std::abs(actual.green()-expected[i].green())<=1);QVERIFY(std::abs(actual.blue()-expected[i].blue())<=1);QCOMPARE(actual.alpha(),137);}
        QCOMPARE(image.pixelColor(2,0),QColor(128,128,128,137));
    }

void ReaderChecks::scientificCpuFastPathsMatchGrayAlphaAndNearNeutralColours_data() {
        QTest::addColumn<int>("format");QTest::newRow("straight")<<int(QImage::Format_ARGB32);QTest::newRow("premultiplied")<<int(QImage::Format_RGBA8888_Premultiplied);
    }

void ReaderChecks::scientificCpuFastPathsMatchGrayAlphaAndNearNeutralColours() {
        QFETCH(int,format);QImage source(256,768,QImage::Format_ARGB32);
        for(int y=0;y<768;++y)for(int x=0;x<256;++x) {
            const auto colour=y<256 ? QColor(x,x,x,y) : y<512 ? QColor(x,qBound(0,x+(y%9)-4,255),qBound(0,x+(y%13)-6,255),(x+y*19)%256) : QColor(x,(x+y)%256,(x*13+y*17)%256,y%256);
            source.setPixelColor(x,y,colour);
        }
        const auto input=source.convertToFormat(QImage::Format(format));const auto original=QCryptographicHash::hash(QByteArray::fromRawData(reinterpret_cast<const char *>(input.constBits()),input.sizeInBytes()),QCryptographicHash::Sha256);
        const auto normalized=input.convertToFormat(QImage::Format_ARGB32),output=PaperAppearance::displayImage(input,3);QCOMPARE(output.size(),input.size());
        for(int y=0;y<input.height();++y)for(int x=0;x<input.width();++x) {
            const auto expected=PaperAppearance::displayColor(normalized.pixelColor(x,y),3).rgba();
            QVERIFY2(output.pixel(x,y)==expected,qPrintable(QString("CPU colour mismatch at %1,%2: %3 expected %4").arg(x).arg(y).arg(output.pixel(x,y),8,16).arg(expected,8,16)));
        }
        QCOMPARE(QCryptographicHash::hash(QByteArray::fromRawData(reinterpret_cast<const char *>(input.constBits()),input.sizeInBytes()),QCryptographicHash::Sha256),original);
    }

void ReaderChecks::scientificCropColoursFollowThemeWithoutAnotherRaster() {
        QImage source(88,8,QImage::Format_ARGB32);
        const std::array<QColor,11> colours{QColor(0,0,0),QColor(64,64,64),QColor(128,128,128),QColor(192,192,192),QColor(255,255,255),QColor(255,0,0),QColor(0,0,16),QColor(16,0,0),QColor(0,0,0,128),QColor(255,0,0,128),QColor(128,64,0,64)};
        for(int i=0;i<11;++i)for(int y=0;y<8;++y)for(int x=0;x<8;++x)source.setPixelColor(i*8+x,y,colours[i]);
        QByteArray bytes;QBuffer buffer(&bytes);QVERIFY(buffer.open(QIODevice::WriteOnly));QVERIFY(source.save(&buffer,"PNG"));
        const QUrl url("data:image/png;base64,"+QString::fromLatin1(bytes.toBase64()));
        QQuickWindow window;window.resize(720,240);window.setColor(Qt::white);
        auto *crop=new CropItem(window.contentItem());crop->setSize(window.size());
        connect(&window,&QQuickWindow::widthChanged,crop,[&]{crop->setWidth(window.width());});
        connect(&window,&QQuickWindow::heightChanged,crop,[&]{crop->setHeight(window.height());});
        crop->setSource(url);window.show();QTRY_COMPARE_WITH_TIMEOUT(crop->status(),1,10000);QTest::qWait(120);
        const auto sample=[&](int i){const auto frame=window.grabWindow();return frame.isNull()?QColor():frame.pixelColor(int((i+.5)*frame.width()/11),frame.height()/2);};
        const auto light=sample(8);QVERIFY2(std::abs(light.red()-127)<=2,qPrintable(QString("Encoded alpha-over must match PDFium: %1").arg(light.name())));
        for(int i:{8,9,10}) {
            const auto c=sample(i),raw=colours[i];const double alpha=raw.alphaF();
            QVERIFY(std::abs(c.red()-qRound(raw.red()*alpha+255*(1-alpha)))<=2);
            QVERIFY(std::abs(c.green()-qRound(raw.green()*alpha+255*(1-alpha)))<=2);
            QVERIFY(std::abs(c.blue()-qRound(raw.blue()*alpha+255*(1-alpha)))<=2);
        }
        const auto jobs=RasterJobs::statistics().value("completed");const auto pixels=crop->pixelSize();
        window.setColor(QColor(40,37,31));crop->setPaperAppearance("dark-figure");QTest::qWait(120);
        const auto black=sample(0),white=sample(4),blue=sample(6),red=sample(7);
        QVERIFY2(std::abs(black.red()-200)<=2 && std::abs(black.green()-191)<=2 && std::abs(black.blue()-175)<=2,qPrintable("Dark neutral ink: "+black.name()));
        QCOMPARE(white,QColor(40,37,31));QVERIFY(std::abs(blue.blue()-16)<=2 && blue.red()<3 && blue.green()<3);QVERIFY(std::abs(red.red()-16)<=2 && red.green()<3 && red.blue()<3);
        const auto gray=sample(2);QVERIFY(gray.red()<black.red() && gray.red()>white.red());
        const auto directory=qEnvironmentVariable("LYRA_READER_CHECK_SNAPSHOTS");if(!directory.isEmpty())QVERIFY(window.grabWindow().save(directory+"/scientific-crop-dark.png"));
        crop->setPaperAppearance("night");QTest::qWait(120);
        for(int i=0;i<4;++i) {
            const std::array<QColor,4> expected{QColor(201,197,189),QColor(187,183,176),QColor(166,162,156),QColor(130,127,121)};
            const auto c=sample(i);QVERIFY2(std::abs(c.red()-expected[i].red())<=2 && std::abs(c.green()-expected[i].green())<=2 && std::abs(c.blue()-expected[i].blue())<=2,qPrintable(c.name()+" expected "+expected[i].name()));
        }
        QCOMPARE(crop->source(),url);QCOMPARE(crop->pixelSize(),pixels);QCOMPARE(RasterJobs::statistics().value("completed"),jobs);
        crop->setPaperAppearance("original");window.setColor(Qt::white);QTest::qWait(120);QVERIFY(std::abs(sample(8).red()-127)<=2);const auto saturated=sample(5);QVERIFY(std::abs(saturated.red()-255)<=1 && saturated.green()<=1 && saturated.blue()<=1);
        QVERIFY(window.close());
    }

void ReaderChecks::sectionPreviewKeepsPrintedReferencesSelectableAndSeparate_data() {
        QTest::addColumn<QString>("appearance");QTest::addColumn<int>("scope");
        for(const auto *theme:{"light","dark"})for(int scope=0;scope<3;++scope)
            QTest::newRow(qPrintable(QString("%1-%2").arg(theme).arg(scope)))<<QString::fromLatin1(theme)<<scope;
    }

void ReaderChecks::sectionPreviewKeepsPrintedReferencesSelectableAndSeparate() {
        QFETCH(QString,appearance);QFETCH(int,scope);
        QTest::failOnWarning(QRegularExpression(".*(TypeError:|ReferenceError:|Binding loop).*"));
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);window->resize(1200,850);readerSurfaceForTest(window)->setProperty("appearance",appearance);
        auto *panel=window->findChild<QObject *>("referencePreviewPanel");QVERIFY(panel);
        QQmlComponent component(&view.engine);component.setData(R"(
            import QtQuick
            QtObject {
                property var model: ({})
                property bool visible: true
                property bool pinned: false
                property rect anchor: Qt.rect(30,120,10,10)
                signal changed()
                function imageSegments(width,dpr,paper) { return []; }
                function close() { visible = false; changed(); }
            })",QUrl());
        auto *controller=component.create();QVERIFY2(controller,qPrintable(component.errorString()));controller->setParent(&view.engine);
        QVERIFY(QQmlProperty::write(panel,"controller",QVariant::fromValue(controller)));
        const QString title=scope==0?"2 A long method title with <literal> text and several wrapped words":QString{};
        const QString reference=scope<2?"Section 2":QString{};
        controller->setProperty("model",QVariantMap{{"kind","section"},{"title","Section 2"},{"page",1},{"from_page",0},{"section_title",title},{"section_reference",reference}});
        const auto jobs=RasterJobs::statistics().value("completed");
        QVERIFY(QMetaObject::invokeMethod(controller,"changed"));QTRY_VERIFY(panel->property("opened").toBool());
        window->requestActivate();QTRY_VERIFY(window->isExposed());QTRY_COMPARE(QGuiApplication::focusWindow(),window);
        QSignalSpy firstFrame(window,&QQuickWindow::frameSwapped);window->update();QTRY_VERIFY(!firstFrame.isEmpty());
        QVERIFY(panel->property("height").toDouble()>=160);
        auto *heading=visualItem(window->contentItem(),"previewSectionHeading"),*printed=visualItem(window->contentItem(),"previewSectionReference"),*explanation=visualItem(window->contentItem(),"previewSectionExplanation");
        QVERIFY(heading && printed && explanation);
        QCOMPARE(heading->isVisible(),scope==0);QCOMPARE(printed->isVisible(),scope<2);QCOMPARE(explanation->isVisible(),scope!=0);
        auto *colors=readerSurfaceForTest(window)->property("colors").value<QObject *>();QVERIFY(colors);
        for(auto *field:{heading,printed})if(field->isVisible()) {
            QVERIFY(field->property("readOnly").toBool());QVERIFY(field->property("selectByMouse").toBool());QVERIFY(field->property("selectByKeyboard").toBool());
            QCOMPARE(field->property("textFormat").toInt(),int(Qt::PlainText));QCOMPARE(field->property("color").value<QColor>(),colors->property("textPrimary").value<QColor>());
            const auto original=field->property("text").toString();
            auto *accessible=QAccessible::queryAccessibleInterface(field);QVERIFY(accessible && accessible->textInterface());
            QVERIFY(accessible->state().readOnly);QVERIFY(!accessible->state().editable);
            QCOMPARE(accessible->textInterface()->characterCount(),original.size());
            QCOMPARE(accessible->textInterface()->text(0,accessible->textInterface()->characterCount()),original);
            field->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(field->hasActiveFocus());
            QTest::keyClick(window,Qt::Key_A,Qt::ControlModifier);QTRY_COMPARE(field->property("selectedText").toString(),original);
            // This model matrix checks typography, accessibility and read-only selection.
            // Clipboard shortcuts are exercised on both real section preview paths in
            // referencesFiguresAndSectionsUseRealAsynchronousPreviews below.
            QTest::keyClick(window,Qt::Key_X);QCOMPARE(field->property("text").toString(),original);
        }
        QCOMPARE(printed->property("text").toString(),reference);
        QCOMPARE(qvariant_cast<QFont>(printed->property("font")).pixelSize(),12);QCOMPARE(qvariant_cast<QFont>(printed->property("font")).weight(),QFont::DemiBold);
        if(scope==0) {
            QCOMPARE(heading->property("text").toString(),title);QVERIFY(qvariant_cast<QFont>(heading->property("font")).pixelSize()>12);
        } else {
            QCOMPARE(explanation->property("text").toString(),scope==1?QString("No outline entry names this page, so the reference above is the title."):QString("The section title could not be determined."));
            QCOMPARE(explanation->property("color").value<QColor>(),colors->property("textSecondary").value<QColor>());
        }
        QCOMPARE(RasterJobs::statistics().value("completed"),jobs);
        const auto directory=qEnvironmentVariable("LYRA_READER_CHECK_SNAPSHOTS");if(!directory.isEmpty())QVERIFY(window->grabWindow().save(directory+"/preview-section-"+appearance+QString("-%1.png").arg(scope)));
        QVERIFY(QMetaObject::invokeMethod(controller,"close"));QTRY_VERIFY(!panel->property("visible").toBool());
    }

void ReaderChecks::imagePreviewFitsItsCropWithoutRepeatingTheCaption() {
        QTest::failOnWarning(QRegularExpression(".*(TypeError:|ReferenceError:|Binding loop).*"));
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);window->resize(1200,850);
        auto *panel=window->findChild<QObject *>("referencePreviewPanel");QVERIFY(panel);
        QQmlComponent component(&view.engine);component.setData(R"(
            import QtQuick
            QtObject {
                property var model: ({})
                property bool visible: true
                property bool pinned: false
                property rect anchor: Qt.rect(30,120,10,10)
                signal changed()
                function imageSegments(width,dpr,paper) { return [{aspect: model.aspect, page: 0, url: ""}]; }
                function close() { visible = false; changed(); }
            })",QUrl());
        auto *controller=component.create();QVERIFY2(controller,qPrintable(component.errorString()));controller->setParent(&view.engine);
        QVERIFY(QQmlProperty::write(panel,"controller",QVariant::fromValue(controller)));
        const QString caption="A unique equation number already inside the PDF crop.";
        controller->setProperty("model",QVariantMap{{"kind","figure"},{"title","Equation A.38"},{"page",0},{"from_page",0},{"aspect",.06},{"caption",caption}});
        QVERIFY(QMetaObject::invokeMethod(controller,"changed"));QTRY_VERIFY(panel->property("opened").toBool());
        window->requestActivate();QTRY_VERIFY(window->isExposed());QTRY_COMPARE(QGuiApplication::focusWindow(),window);
        QSignalSpy firstFrame(window,&QQuickWindow::frameSwapped);window->update();QTRY_VERIFY(!firstFrame.isEmpty());
        QTRY_COMPARE(panel->property("width").toDouble(),560.0);
        QTRY_VERIFY(panel->property("height").toDouble()>=160 && panel->property("height").toDouble()<=260);
        const auto equationHeight=panel->property("height").toDouble();
        std::function<bool(QQuickItem *)> repeatedCaption=[&](QQuickItem *item) {
            if(item->isVisible() && item->property("text").toString()==caption)return true;
            for(auto *child:item->childItems())if(repeatedCaption(child))return true;
            return false;
        };
        QVERIFY(!repeatedCaption(window->contentItem()));
        panel->setProperty("manuallySized",true);panel->setProperty("preferredWidth",420);panel->setProperty("preferredHeight",310);
        QTRY_COMPARE(panel->property("width").toDouble(),420.0);QTRY_COMPARE(panel->property("height").toDouble(),310.0);
        controller->setProperty("model",QVariantMap{{"kind","figure"},{"title","Figure A.4"},{"page",0},{"from_page",0},{"aspect",.7},{"caption",caption}});
        QVERIFY(QMetaObject::invokeMethod(controller,"changed"));QTRY_VERIFY(!panel->property("manuallySized").toBool());
        QTRY_VERIFY(panel->property("height").toDouble()>equationHeight+100);
        window->resize(650,500);QTRY_VERIFY(panel->property("width").toDouble()<=650*.8);QTRY_VERIFY(panel->property("height").toDouble()<=500*.8);
        QVERIFY(QMetaObject::invokeMethod(controller,"close"));QTRY_VERIFY(!panel->property("visible").toBool());
    }

void ReaderChecks::referencePreviewTypographyFollowsTheCitationCard_data() {
        QTest::addColumn<QString>("appearance");QTest::addColumn<int>("panelWidth");
        QTest::newRow("light")<<QString("light")<<520;
        QTest::newRow("dark")<<QString("dark")<<520;
        QTest::newRow("light-narrow")<<QString("light")<<320;
        QTest::newRow("dark-narrow")<<QString("dark")<<320;
    }

void ReaderChecks::referencePreviewTypographyFollowsTheCitationCard() {
        QFETCH(QString,appearance);QFETCH(int,panelWidth);
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;
        readerSurfaceForTest(window)->setProperty("appearance",appearance);
        auto *panel=window->findChild<QObject *>("referencePreviewPanel");QVERIFY(panel);
        QQmlComponent component(&view.engine);component.setData(R"(
            import QtQuick
            QtObject {
                property var model: ({})
                property bool visible: true
                property bool pinned: false
                property rect anchor: Qt.rect(20,20,10,10)
                property int selectedEntry: -1
                property int jumps: 0
                signal changed()
                function imageSegments(width,dpr,paper) { return []; }
                function showEntry(index) { selectedEntry = index; }
                function navigatePage(page) { ++jumps; }
                function close() { visible = false; changed(); }
            })",QUrl());
        auto *controller=component.create();QVERIFY2(controller,qPrintable(component.errorString()));controller->setParent(&view.engine);
        QVERIFY(QQmlProperty::write(panel,"controller",QVariant::fromValue(controller)));
        const QString title="A useful research title with <literal> text.";
        const QString citation="[12] A. Author and B. Writer. "+title+" Journal, 2024.";
        controller->setProperty("model",QVariantMap{{"kind","reference"},{"title","[12]"},{"page",2},{"from_page",0},{"entries",QVariantList{QVariantMap{{"label","12"},{"page",2},{"heading",title},{"text",citation}}}}});
        QVERIFY(QMetaObject::invokeMethod(controller,"changed"));QTRY_VERIFY(panel->property("opened").toBool());panel->setProperty("preferredWidth",panelWidth);
        auto *heading=visualItem(window->contentItem(),"referenceEntryHeading0");QVERIFY(heading);
        QCOMPARE(heading->property("text").toString(),title);
        QCOMPARE(heading->property("textFormat").toInt(),int(Qt::PlainText));
        const QFont headingFont=qvariant_cast<QFont>(heading->property("font"));QCOMPARE(headingFont.pixelSize(),14);QCOMPARE(headingFont.weight(),QFont::DemiBold);
        auto *colors=readerSurfaceForTest(window)->property("colors").value<QObject *>();QVERIFY(colors);QCOMPARE(heading->property("color").value<QColor>(),colors->property("accent").value<QColor>());
        auto *body=visibleReadOnlyText(window->contentItem(),citation);QVERIFY(body);
        QCOMPARE(qvariant_cast<QFont>(body->property("font")).pixelSize(),12);QCOMPARE(body->property("color").value<QColor>(),colors->property("textSecondary").value<QColor>());
        QCOMPARE(body->property("leftPadding").toDouble(),0.0);
        QTRY_VERIFY(qAbs(body->mapToScene(QPointF()).x()-heading->mapToScene(QPointF()).x())<.5);
        QTRY_VERIFY(qAbs(body->width()-heading->width())<.5);
        auto *copy=visualItem(window->contentItem(),"referenceEntryCopy0");QVERIFY(copy);QVERIFY(copy->mapToScene(QPointF()).x()>=heading->mapToScene(QPointF(heading->width(),0)).x());
        auto *close=visualItem(window->contentItem(),"previewClose"),*page=visualItem(window->contentItem(),"previewPageLink"),*source=visualItem(window->contentItem(),"previewSourcePageLink");
        QVERIFY(close && page && source);
        QVERIFY(!visualItem(window->contentItem(),"previewBack"));QVERIFY(!visualItem(window->contentItem(),"previewBibtex"));QVERIFY(!visualItem(window->contentItem(),"previewGoToPage"));
        auto *targetButton=visualItem(window->contentItem(),"previewPageLinkButton"),*sourceButton=visualItem(window->contentItem(),"previewSourcePageLinkButton");QVERIFY(targetButton && sourceButton);
        QVERIFY(targetButton->isVisible());QVERIFY(!sourceButton->isVisible());QVERIFY(source->property("current").toBool());
        readerSurfaceForTest(window)->setProperty("currentPage",2);QTRY_VERIFY(!targetButton->isVisible());QVERIFY(sourceButton->isVisible());
        readerSurfaceForTest(window)->setProperty("currentPage",0);QTRY_VERIFY(targetButton->isVisible());QVERIFY(!sourceButton->isVisible());
        QCOMPARE(copy->width(),46.0);QCOMPARE(copy->height(),22.0);
        const auto *popup=panel->property("contentItem").value<QQuickItem *>();QVERIFY(popup);
        const auto contained=[&](QQuickItem *control) {
            const auto popupBounds=popup->mapRectToScene(QRectF(0,0,popup->width(),popup->height()));
            return popupBounds.adjusted(-.5,-.5,.5,.5).contains(control->mapRectToScene(QRectF(0,0,control->width(),control->height())));
        };
        for(auto *control:{close,page,source,copy}) {
            QTRY_VERIFY2(contained(control),qPrintable(control->objectName()+" extends beyond the citation card"));
        }
        QVERIFY(QMetaObject::invokeMethod(heading->parentItem(),"clicked"));QCOMPARE(controller->property("selectedEntry").toInt(),0);
        QVERIFY(QMetaObject::invokeMethod(targetButton,"clicked"));QCOMPARE(controller->property("jumps").toInt(),1);
        QVERIFY(QMetaObject::invokeMethod(copy,"clicked"));
        QCOMPARE(QGuiApplication::clipboard()->text(),citation);QVERIFY(copy->property("confirmed").toBool());QCOMPARE(copy->property("text").toString(),QString("Copied"));
        QTRY_VERIFY_WITH_TIMEOUT(!copy->property("confirmed").toBool(),3000);QCOMPARE(copy->width(),46.0);QCOMPARE(copy->height(),22.0);
        QVERIFY(!copy->findChild<QObject *>("referenceEntryCopyMenu0"));
        auto *controls=visualItem(window->contentItem(),"previewControls");QVERIFY(controls);controls->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(controls->hasActiveFocus());
        QTest::keyClick(window,Qt::Key_F10,Qt::ShiftModifier);
        auto *additional=panel->findChild<QObject *>("previewAdditionalActions");QVERIFY(additional);QTRY_VERIFY(additional->property("opened").toBool());
        QTest::keyClick(window,Qt::Key_Escape);QTRY_VERIFY(!additional->property("visible").toBool());QVERIFY(panel->property("visible").toBool());
        const auto directory=qEnvironmentVariable("LYRA_READER_CHECK_SNAPSHOTS");if(!directory.isEmpty())QVERIFY(window->grabWindow().save(directory+"/preview-citation-"+appearance+"-"+QString::number(panelWidth)+".png"));
        controller->setProperty("model",QVariantMap{{"kind","reference"},{"title","[13]"},{"page",2},{"entries",QVariantList{QVariantMap{{"label","13"},{"heading",QVariant()},{"text","Unstructured citation"}}}}});
        QVERIFY(QMetaObject::invokeMethod(controller,"changed"));
        QTRY_VERIFY(visualItem(window->contentItem(),"referenceEntryHeading0"));heading=visualItem(window->contentItem(),"referenceEntryHeading0");QCOMPARE(heading->property("text").toString(),QString("Reference"));QCOMPARE(heading->property("color").value<QColor>(),colors->property("textPrimary").value<QColor>());
        QVERIFY(QMetaObject::invokeMethod(close,"clicked"));QTRY_VERIFY(!panel->property("visible").toBool());
    }

void ReaderChecks::referencePreviewAutoSizingUsesBodyAndHonoursManualSize() {
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;
        auto *panel=window->findChild<QObject *>("referencePreviewPanel");QVERIFY(panel);
        QQmlComponent component(&view.engine);component.setData(R"(
            import QtQuick
            QtObject {
                property var model: ({})
                property bool visible: true
                property bool pinned: false
                property rect anchor: Qt.rect(20,20,10,10)
                signal changed()
                function imageSegments(width,dpr,paper) { return []; }
            })",QUrl());
        auto *controller=component.create();QVERIFY2(controller,qPrintable(component.errorString()));controller->setParent(&view.engine);
        QVERIFY(QQmlProperty::write(panel,"controller",QVariant::fromValue(controller)));
        const auto entry=[](int index,const QString &text){return QVariantMap{{"label",QString::number(index)},{"page",0},{"text",text}};};
        const auto show=[&](const QVariantList &entries,const QString &title){controller->setProperty("model",QVariantMap{{"kind","reference"},{"title",title},{"page",0},{"entries",entries}});return QMetaObject::invokeMethod(controller,"changed");};
        auto literal=entry(1,"A short citation.");literal.insert("label","<b>1</b>");literal.insert("heading","A literal <b>title</b>");
        QVERIFY(show({literal},"One"));QTRY_VERIFY(panel->property("opened").toBool());QTest::qWait(50);
        auto *heading=visualItem(window->contentItem(),"referenceEntryHeading0");QVERIFY(heading);QCOMPARE(heading->property("textFormat").toInt(),int(Qt::PlainText));QCOMPARE(heading->property("text").toString(),QString("A literal <b>title</b>"));
        const double shortHeight=panel->property("height").toDouble();QVERIFY2(shortHeight>=120 && shortHeight<200,qPrintable(QString("Short citation height %1").arg(shortHeight)));
        auto *reference=visibleReadOnlyText(window->contentItem(),"A short citation.");verifyReadOnlyKeyboard(window,reference);QVERIFY(!QTest::currentTestFailed());
        QVERIFY(show({entry(1,"First entry."),entry(2,"Second entry."),entry(3,"Third entry.")},"Three"));QTest::qWait(60);
        QVERIFY(panel->property("height").toDouble()>shortHeight+40);
        panel->setProperty("preferredHeight",240);panel->setProperty("manuallySized",true);QTest::qWait(30);
        const double manual=panel->property("height").toDouble();QVERIFY(QMetaObject::invokeMethod(controller,"changed"));QTest::qWait(30);QCOMPARE(panel->property("height").toDouble(),manual);
        QVERIFY(show({entry(1,QString("Long citation body with preserved words. ").repeated(500))},"Long"));QTest::qWait(60);
        QVERIFY(!panel->property("manuallySized").toBool());QVERIFY(panel->property("height").toDouble()<=window->height()*.8+.1);QVERIFY(panel->property("height").toDouble()>shortHeight);
        const auto directory=qEnvironmentVariable("LYRA_READER_CHECK_SNAPSHOTS");if(!directory.isEmpty())QVERIFY(window->grabWindow().save(directory+"/preview-long-text.png"));
        controller->setProperty("visible",false);QVERIFY(QMetaObject::invokeMethod(controller,"changed"));QTRY_VERIFY(!panel->property("visible").toBool());
    }

void ReaderChecks::previewImageWidthKeepsSubpointLayoutAndRejectsStaleSources() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("preview-density.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/booktabs-bounds.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;readerSurfaceForTest(window)->setProperty("appearance","light");
        view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),3,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        auto *preview=view.workspace.preview();const double y=reader->pages().first().toMap().value("height").toDouble()-693.5;
        preview->openAt(reader,0,125,y,320,200,1);QTRY_VERIFY_WITH_TIMEOUT(preview->visible(),10000);QCOMPARE(preview->model().value("kind").toString(),QString("figure"));
        auto *panel=window->findChild<QObject *>("referencePreviewPanel");QVERIFY(panel);QTRY_VERIFY_WITH_TIMEOUT(view.cropReady(),10000);
        auto *crop=visualItem(window->contentItem(),"referencePreviewImage");QVERIFY(crop);const auto before=crop->property("source").toUrl();
        auto *popupBody=panel->property("contentItem").value<QQuickItem *>();QVERIFY(popupBody);
        const auto imageBounds=crop->mapRectToScene(QRectF(0,0,crop->width(),crop->height()));
        const auto panelBounds=popupBody->mapRectToScene(QRectF(0,0,popupBody->width(),popupBody->height()));
        QVERIFY(imageBounds.left()>=panelBounds.left());QVERIFY(imageBounds.right()<=panelBounds.right());
        QVERIFY(preview->imageSegments(500,std::numeric_limits<double>::quiet_NaN(),"original").isEmpty());QVERIFY(preview->imageSegments(500,0,"original").isEmpty());
        const double width=panel->property("preferredWidth").toDouble(),rasterWidth=panel->property("rasterWidth").toDouble(),actualWidth=crop->width();
        panel->setProperty("preferredWidth",width+.5);QTest::qWait(120);
        QCOMPARE(panel->property("rasterWidth").toDouble(),rasterWidth);QCOMPARE(crop->property("source").toUrl(),before);QVERIFY(std::abs(crop->width()-actualWidth-.5)<.1);
        QPointer<QQuickItem> oldCrop=crop;
        panel->setProperty("preferredWidth",width+70);QTRY_VERIFY(oldCrop.isNull());
        QTRY_VERIFY(visualItem(window->contentItem(),"referencePreviewImage") && visualItem(window->contentItem(),"referencePreviewImage")->property("source").toUrl()!=before);
        QTRY_VERIFY_WITH_TIMEOUT(view.cropReady(),10000);crop=visualItem(window->contentItem(),"referencePreviewImage");QVERIFY(crop);
        const auto frameKey=preview->figureFrameKey();
        QVERIFY(!frameKey.isEmpty() && !frameKey.contains(path));
        panel->setProperty("adjusted",true);
        panel->setProperty("manuallySized",true);
        panel->setProperty("preferredHeight",260);
        panel->setProperty("x",35);
        panel->setProperty("y",40);
        QVERIFY(QMetaObject::invokeMethod(panel,"rememberFrame"));
        const auto savedWidth=panel->property("width");
        const auto source=crop->property("source").toUrl();QCOMPARE(QUrlQuery(source).queryItemValue("transparent"),QString("1"));
        QTest::qWait(150);const auto jobs=RasterJobs::statistics().value("completed");const auto size=crop->property("pixelSize");readerSurfaceForTest(window)->setProperty("appearance","dark");QTest::qWait(120);
        QCOMPARE(readerSurfaceForTest(crop)->property("paperAppearance").toString(),QString("dark-figure"));QCOMPARE(crop->property("source").toUrl(),source);QCOMPARE(crop->property("pixelSize"),size);QCOMPARE(RasterJobs::statistics().value("completed"),jobs);
        preview->close();QTRY_VERIFY(!panel->property("visible").toBool());QTRY_VERIFY(!visualItem(window->contentItem(),"referencePreviewImage"));
        QVERIFY(preview->imageSegments(500,1,"original").isEmpty());
        preview->openAt(reader,0,125,y,120,100,1);
        QTRY_VERIFY_WITH_TIMEOUT(preview->visible(),10000);
        QTRY_VERIFY(panel->property("manuallySized").toBool());
        QCOMPARE(panel->property("width"),savedWidth);
        QCOMPARE(panel->property("x").toInt(),35);
        QCOMPARE(panel->property("y").toInt(),40);
        preview->close();QTRY_VERIFY(!panel->property("visible").toBool());
        preview->openAt(reader,0,125,y,320,200,1);preview->close();preview->openAt(reader,0,125,y+15,320,200,1);
        QTRY_VERIFY_WITH_TIMEOUT(preview->visible(),10000);QTRY_VERIFY_WITH_TIMEOUT(view.cropReady(),10000);
        QVERIFY(preview->model().value("title").toString().contains("6"));
        QVERIFY(preview->figureFrameKey()!=frameKey);
        QVERIFY(!panel->property("manuallySized").toBool());
        preview->showFullPage();QTRY_VERIFY_WITH_TIMEOUT(view.cropReady(),10000);crop=visualItem(window->contentItem(),"referencePreviewImage");QVERIFY(crop);QCOMPARE(readerSurfaceForTest(crop)->property("paperAppearance").toString(),readerSurfaceForTest(window)->property("paperAppearance").toString());
        preview->close();QTRY_VERIFY(!panel->property("visible").toBool());
    }

void ReaderChecks::cropReplacementsRejectQueuedPixelsAndReleaseClosedResources() {
        QTRY_VERIFY_WITH_TIMEOUT(RasterJobs::statistics().value("queued").toInt()==0 && RasterJobs::statistics().value("running").toInt()==0,10000);
        auto entered=std::make_shared<QSemaphore>(),release=std::make_shared<QSemaphore>();auto *pool=RasterJobs::pool();const int count=pool->maxThreadCount();
        for(int i=0;i<count;++i)(void)QtConcurrent::run(pool,[entered,release]{entered->release();release->acquire();});
        auto unblock=qScopeGuard([&]{release->release(count);pool->waitForDone(10000);});QTRY_COMPARE(entered->available(),count);
        const auto url=[](const QSize &size,const QColor &color){QImage image(size,QImage::Format_ARGB32);image.fill(color);QByteArray bytes;QBuffer b(&bytes);if(!b.open(QIODevice::WriteOnly) || !image.save(&b,"PNG"))return QUrl{};return QUrl("data:image/png;base64,"+QString::fromLatin1(bytes.toBase64()));};
        QQuickWindow window;window.resize(320,160);auto *crop=new CropItem(window.contentItem());crop->setSize(window.size());
        const auto first=url({8,8},Qt::red),second=url({16,8},Qt::green),latest=url({24,8},Qt::blue);QVERIFY(!first.isEmpty() && !second.isEmpty() && !latest.isEmpty());
        crop->setSource(first);window.show();QTRY_VERIFY(RasterJobs::statistics().value("queued").toInt()>=1);
        crop->setSource(second);QTRY_VERIFY(RasterJobs::statistics().value("queued").toInt()>=2);
        crop->setSource(latest);QTRY_VERIFY(RasterJobs::statistics().value("queued").toInt()>=3);
        const auto cancelled=RasterJobs::statistics().value("cancelled").toLongLong();release->release(count);unblock.dismiss();
        QTRY_COMPARE_WITH_TIMEOUT(crop->status(),1,10000);QCOMPARE(crop->source(),latest);QCOMPARE(crop->pixelSize(),QSize(24,8));
        QTRY_VERIFY(RasterJobs::statistics().value("cancelled").toLongLong()>=cancelled+2);
        window.hide();QTRY_COMPARE(crop->status(),0);QVERIFY(crop->pixelSize().isEmpty());
        const auto completed=RasterJobs::statistics().value("completed");QTest::qWait(120);QCOMPARE(RasterJobs::statistics().value("completed"),completed);
        window.show();QTRY_COMPARE_WITH_TIMEOUT(crop->status(),1,10000);QCOMPARE(crop->pixelSize(),QSize(24,8));QVERIFY(window.close());
    }

void ReaderChecks::singlePageOrdinaryZoomKeepsBothDocumentEdges_data() {
        QTest::addColumn<double>("percent");for(double percent:{25.0,100.0,250.0})QTest::newRow(qPrintable(QString::number(percent)))<<percent;
    }

void ReaderChecks::singlePageOrdinaryZoomKeepsBothDocumentEdges() {
        QFETCH(double,percent);QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("single-edges.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;
        view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());QVERIFY(settleReaderViewport(window));readerSurfaceForTest(window)->setProperty("fitting",false);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"changeZoom",Q_ARG(QVariant,percent/100*readerSurfaceForTest(window)->property("calibrationFactor").toDouble()),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,0),Q_ARG(QVariant,0)));QVERIFY(settleReaderViewport(window));
        auto *list=visualItem(window->contentItem(),"pageList"),*page=visualItem(window->contentItem(),"pdfPage0");QVERIFY(list && page);QTRY_VERIFY(std::abs(page->mapToItem(list,QPointF()).y()-8)<.2);
        auto *bar=visualItem(window->contentItem(),"documentHorizontalScrollBar");QVERIFY(bar);
        const bool overflow=list->property("contentWidth").toDouble()>list->width();
        if(percent==250)QVERIFY(overflow);
        if(percent==25)QVERIFY(!overflow);
        QTest::qWait(650);
        QCOMPARE(bar->isVisible(),overflow);
        if(overflow)QVERIFY(bar->opacity()>0);
        list->setProperty("contentY",list->property("originY").toDouble()+std::max(0.0,list->property("contentHeight").toDouble()-list->height()));QTest::qWait(30);QVERIFY(list->height()-page->mapToItem(list,QPointF(0,page->height())).y()>=7.8);
    }

void ReaderChecks::fittedPresentationSurvivesHistorySaveAndPointerZoom_data() {
        QTest::addColumn<QString>("layout");QTest::newRow("continuous")<<QString("Continuous");QTest::newRow("facing")<<QString("Facing");
    }

void ReaderChecks::fittedPresentationSurvivesHistorySaveAndPointerZoom() {
        QFETCH(QString,layout);const int pageIndex=layout=="Facing" ? 3 : 4;
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/fitted-history.pdf";
        QVERIFY(QFile::copy(QCoreApplication::applicationDirPath()+"/fixtures/qt-nine-pages.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;
        view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),9,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(settleReaderViewport(window));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setPageLayout",Q_ARG(QVariant,layout)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(settleReaderViewport(window));
        auto *canvas=visualItem(window->contentItem(),"documentCanvas"),*list=visualItem(window->contentItem(),"pageList");QVERIFY(canvas && list);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,pageIndex),Q_ARG(QVariant,0)));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"fitPage"));QVERIFY(settleReaderViewport(window));
        const auto spacing=reader->fitPresentation();QVERIFY(!spacing.isEmpty());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"jumpFromPreview",Q_ARG(QVariant,7),Q_ARG(QVariant,120.0)));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"actualSize"));QVERIFY(reader->fitPresentation().isEmpty());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"goBack"));QVERIFY(settleReaderViewport(window));
        QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),pageIndex);QCOMPARE(reader->fitPresentation(),spacing);
        auto *page=visualItem(window->contentItem(),"pdfPage"+QString::number(pageIndex));QVERIFY(page);
        QTRY_VERIFY(std::abs(page->mapToItem(list,QPointF(0,0)).y()-(list->height()-page->height())/2)<1);
        reader->submit("bookmark_create",{{"page",pageIndex},{"title","Fit anchor"},{"yPt",0}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"saveDocument",Q_ARG(QVariant,false)));
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QTRY_VERIFY_WITH_TIMEOUT(!reader->hasUnsavedChanges(),10000);
        QVERIFY(settleReaderViewport(window));QCOMPARE(reader->fitPresentation(),spacing);
        page=visualItem(window->contentItem(),"pdfPage"+QString::number(pageIndex));QVERIFY(page);
        QTRY_VERIFY(std::abs(page->mapToItem(list,QPointF(0,0)).y()-(list->height()-page->height())/2)<1);
        const double probe=list->height()/2;
        QVariant result;QVERIFY(QMetaObject::invokeMethod(canvas,"viewportAnchor",Q_RETURN_ARG(QVariant,result),Q_ARG(QVariant,probe)));
        const auto before=result.value<QJSValue>().toVariant().toMap();QVERIFY(before.contains("page"));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"changeZoom",Q_ARG(QVariant,readerSurfaceForTest(window)->property("zoom").toDouble()*1.25),Q_ARG(QVariant,list->width()/2),Q_ARG(QVariant,probe)));
        QVERIFY(reader->fitPresentation().isEmpty());
        QVERIFY(QMetaObject::invokeMethod(canvas,"viewportAnchor",Q_RETURN_ARG(QVariant,result),Q_ARG(QVariant,probe)));
        const auto after=result.value<QJSValue>().toVariant().toMap();QCOMPARE(after.value("page"),before.value("page"));
        QVERIFY(std::abs(after.value("y").toDouble()-before.value("y").toDouble())*readerSurfaceForTest(window)->property("zoom").toDouble()*window->effectiveDevicePixelRatio()<1);
    }

void ReaderChecks::fittedUnequalSpreadsKeepABoundedVisibleSetAndDiscardStalePadding() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/unequal-sixty-pages.pdf";
        {
            QPdfWriter writer(path);writer.setResolution(72);writer.setPageSize(QPageSize(QSizeF(595,842),QPageSize::Point));
            QPainter painter(&writer);QVERIFY(painter.isActive());
            for(int i=0;i<60;++i) {
                if(i){writer.setPageSize(QPageSize(QSizeF(595,i%2 ? 720 : 910),QPageSize::Point));QVERIFY(writer.newPage());}
                painter.drawText(QPointF(70,70),QString("Synthetic fit page %1").arg(i+1));
            }
        }
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;window->resize(1600,800);
        view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),60,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(settleReaderViewport(window));readerSurfaceForTest(window)->setProperty("pageGap",0);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setPageLayout",Q_ARG(QVariant,"Facing")));
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(settleReaderViewport(window));
        auto *list=visualItem(window->contentItem(),"pageList");QVERIFY(list);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,29),Q_ARG(QVariant,0)));
        QVERIFY(settleReaderViewport(window));const auto before=reader->completedRasters();
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"fitPage"));QVERIFY(settleReaderViewport(window));
        const auto first=reader->pages().at(29).toMap(),second=reader->pages().at(30).toMap();
        QVERIFY(first.value("height")!=second.value("height"));QCOMPARE(first.value("top"),second.value("top"));
        const double zoom=readerSurfaceForTest(window)->property("zoom").toDouble();
        const double expected=(list->height()-std::max(first.value("height").toDouble(),second.value("height").toDouble())*zoom)/2;
        for(const int index:{29,30}) {
            auto *page=visualItem(window->contentItem(),"pdfPage"+QString::number(index));QVERIFY(page);
            QTRY_VERIFY(std::abs(page->mapToItem(list,QPointF(0,0)).y()-expected)<1);
            QVERIFY(page->mapToItem(list,QPointF(0,page->height())).y()<=list->height()-7.5);
        }
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingRasters(),0,10000);QVERIFY(reader->completedRasters()-before<16);
        // Reducing the real viewport keeps an above-fit percentage and removes old padding.
        const double percent=readerSurfaceForTest(window)->property("zoomPercent").toDouble();
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"toggleSecondaryRow",Q_ARG(QVariant,"annotate")));QVERIFY(settleReaderViewport(window));
        QCOMPARE(readerSurfaceForTest(window)->property("zoomPercent").toDouble(),percent);
        const double rowHeight=std::max(first.value("height").toDouble(),second.value("height").toDouble());
        const double rowWidth=second.value("left").toDouble()+second.value("width").toDouble()-first.value("left").toDouble();
        const auto nextFit=reader->fitPercent(true,rowWidth,rowHeight,list->width()-48,list->height(),readerSurfaceForTest(window)->property("calibrationFactor").toDouble());
        auto *page=visualItem(window->contentItem(),"pdfPage29");QVERIFY(page);
        if(percent>nextFit) {
            QVERIFY(reader->fitPresentation().isEmpty());
            QVERIFY2(std::abs(page->mapToItem(list,QPointF(0,0)).y())<1,qPrintable(QString("Stale padding after height change: %1").arg(page->mapToItem(list,QPointF(0,0)).y())));
        } else {
            // A tiling compositor may supply a narrow width where width remains limiting.
            QVERIFY(!reader->fitPresentation().isEmpty());
            QVERIFY(std::abs(page->mapToItem(list,QPointF(0,0)).y()-(list->height()-rowHeight*zoom)/2)<1);
        }
    }

void ReaderChecks::viewportResizeRejectsOldTabsAndPreservesRestoredPercent() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());
        const auto single=scratch.path()+"/single.pdf",multi=scratch.path()+"/multi.pdf";
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",single));
        QVERIFY(QFile::copy(QCoreApplication::applicationDirPath()+"/fixtures/qt-nine-pages.pdf",multi));
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;
        window->resize(1100,640);view.workspace.openFile(QUrl::fromLocalFile(single));
        auto *first=view.workspace.activeReader();
        QTRY_COMPARE_WITH_TIMEOUT(first->pageCount(),1,10000);
        QTRY_COMPARE_WITH_TIMEOUT(first->pendingCommands(),0,10000);
        QTRY_VERIFY(!readerSurfaceForTest(window)->property("positionRestoring").toBool());
        const double calibration=readerSurfaceForTest(window)->property("calibrationFactor").toDouble();
        readerSurfaceForTest(window)->setProperty("fitting",false);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"changeZoom",Q_ARG(QVariant,.375*calibration),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"saveReadingPosition"));
        // Queue a real height change, then switch documents before the settle callback.
        window->resize(1100,820);view.workspace.newTab();view.workspace.openFile(QUrl::fromLocalFile(multi));
        auto *second=view.workspace.activeReader();QVERIFY(second!=first);
        QTRY_COMPARE_WITH_TIMEOUT(second->pageCount(),9,10000);
        QTRY_COMPARE_WITH_TIMEOUT(second->pendingCommands(),0,10000);
        QTRY_VERIFY(!readerSurfaceForTest(window)->property("positionRestoring").toBool());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"actualSize"));QTest::qWait(120);
        QVERIFY(std::abs(readerSurfaceForTest(window)->property("zoomPercent").toDouble()-100)<1e-7);
        view.workspace.selectTab(0);
        QTRY_COMPARE_WITH_TIMEOUT(first->pendingCommands(),0,10000);
        QTRY_VERIFY(!readerSurfaceForTest(window)->property("positionRestoring").toBool());QTest::qWait(120);
        QVERIFY(std::abs(readerSurfaceForTest(window)->property("zoomPercent").toDouble()-37.5)<1e-7);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"saveReadingPosition"));
        QCOMPARE(view.workspace.viewState(first).value("zoomPercent").toDouble(),37.5);
        // Restoring a low percentage is not itself a viewport change. The next real one is.
        window->resize(1100,840);QTRY_VERIFY(readerSurfaceForTest(window)->property("zoomPercent").toDouble()>37.5);
    }

void ReaderChecks::layoutChangesKeepTheChosenPercentageAndPageAnchor() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/layout-anchor.pdf";
        QVERIFY(QFile::copy(QCoreApplication::applicationDirPath()+"/fixtures/qt-nine-pages.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(path));
        auto *reader=view.workspace.activeReader();auto *window=view.window;
        QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),9,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QTRY_VERIFY(!readerSurfaceForTest(window)->property("positionRestoring").toBool());
        const double scale=1.75*readerSurfaceForTest(window)->property("calibrationFactor").toDouble();readerSurfaceForTest(window)->setProperty("fitting",false);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"changeZoom",Q_ARG(QVariant,scale),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,6),Q_ARG(QVariant,150.0)));
        auto *list=visualItem(window->contentItem(),"pageList");QVERIFY(list);
        for(const auto &layout:{QString("Facing"),QString("Continuous")}) {
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setPageLayout",Q_ARG(QVariant,layout)));
            QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
            QCOMPARE(readerSurfaceForTest(window)->property("zoom").toDouble(),scale);
            QTRY_VERIFY(visualItem(window->contentItem(),"pdfPage6"));
            const auto atAnchor=[&]{auto *page=visualItem(window->contentItem(),"pdfPage6");return page && std::abs(page->mapToItem(list,QPointF(0,0)).y()+150*scale)<1;};
            QTRY_VERIFY(atAnchor());QTest::qWait(60);QVERIFY(atAnchor());
            QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),6);
        }
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setPageLayout",Q_ARG(QVariant,"Invalid synthetic layout")));
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(!reader->error().isEmpty());
        const auto pending=readerSurfaceForTest(window)->property("pendingLayoutPosition");
        QVERIFY(pending.isNull() || pending.value<QJSValue>().isNull());
    }

void ReaderChecks::cooperativeIndexesYieldCancelAndPublishOnlyCompletedCollections() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());
        const auto narrative=scratch.path()+"/narrative.pdf",figures=scratch.path()+"/figures.pdf",longer=scratch.path()+"/nine.pdf";
        QVERIFY(QFile::copy(root+"/tests/fixtures/narrative-citation.pdf",narrative));
        QVERIFY(QFile::copy(root+"/tests/fixtures/booktabs-bounds.pdf",figures));
        QVERIFY(QFile::copy(QCoreApplication::applicationDirPath()+"/fixtures/qt-nine-pages.pdf",longer));
        WorkspaceController workspace;workspace.openFile(QUrl::fromLocalFile(narrative));
        auto *reader=workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),2,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        const auto source=reader->renderSource();QVERIFY(source);HeldRasterAdmission held;QVERIFY(held.ticket);
        auto cancelled=std::make_shared<std::atomic_bool>(false);
        auto waiting=QtConcurrent::run([source,cancelled]{QString error;const auto records=source->query({{"op","references"}},&error,cancelled);return QVariantMap{{"error",error},{"records",records}};});
        QTRY_VERIFY(source->indexStatistics().value("rasterDeferrals").toULongLong()>0);
        cancelled->store(true);QTRY_VERIFY_WITH_TIMEOUT(waiting.isFinished(),10000);
        QVERIFY(waiting.result().value("error").toString().contains("cancelled"));QVERIFY(!waiting.result().value("records").isValid());
        QVERIFY(!reader->data().contains("references"));held.release();
        reader->submit("references");QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QCOMPARE(reader->data().value("references").toList().size(),8);
        const auto steps=source->indexStatistics().value("referenceSteps").toULongLong();QVERIFY(steps>1);
        reader->submit("references");QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QCOMPARE(source->indexStatistics().value("referenceSteps").toULongLong(),steps);
        workspace.openFile(QUrl::fromLocalFile(figures));reader=workspace.activeReader();
        QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),3,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        reader->submit("figures");QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(reader->data().value("figures").toList().size()>=2);
        workspace.openFile(QUrl::fromLocalFile(longer));reader=workspace.activeReader();
        QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),9,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        const auto nine=reader->renderSource();HeldRasterAdmission second;QVERIFY(second.ticket);
        reader->submit("figures");QTRY_VERIFY(nine->indexStatistics().value("rasterDeferrals").toULongLong()>0);
        QVERIFY(!reader->data().contains("figures"));second.release();
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(reader->data().contains("figures"));QVERIFY(reader->data().value("figures").toList().isEmpty());
        QCOMPARE(nine->indexStatistics().value("figureSteps").toULongLong(),qulonglong(3));
    }

void ReaderChecks::cooperativeIndexIgnoresThumbnailsAndCancelledQueueItemsButWaitsForRunningRaster() {
        QTemporaryDir scratch;
        QVERIFY(scratch.isValid());
        const auto path=scratch.filePath("thumbnail-and-reference.pdf");
        QVERIFY(QFile::copy(root+"/tests/fixtures/narrative-citation.pdf",path));
        ReaderController reader;
        reader.openFile(QUrl::fromLocalFile(path));
        QTRY_COMPARE_WITH_TIMEOUT(reader.pageCount(),2,10000);
        QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);
        QTRY_COMPARE_WITH_TIMEOUT(RasterJobs::statistics().value("queued").toInt(),0,10000);
        QTRY_COMPARE_WITH_TIMEOUT(RasterJobs::statistics().value("running").toInt(),0,10000);

        QSemaphore started, resume;
        QList<QFuture<void>> workers;
        for(int slot=0;slot<RasterJobs::maximumRunning;++slot) {
            workers.append(QtConcurrent::run(RasterJobs::pool(),[&]{started.release();resume.acquire();}));
        }
        auto release=qScopeGuard([&] {
            resume.release(workers.size());
            for(auto &worker:workers)worker.waitForFinished();
        });
        QVERIFY(started.tryAcquire(workers.size(),1000));
        reader.requestPage(0,1,true);
        QCOMPARE(RasterJobs::statistics().value("queued").toInt(),1);
        QVERIFY(!RasterJobs::foregroundBusy());

        HeldRasterAdmission cancelled;
        QVERIFY(cancelled.ticket);
        QCOMPARE(RasterJobs::statistics().value("interactiveQueued").toInt(),1);
        QVERIFY(RasterJobs::foregroundBusy());
        RasterJobs::cancel(cancelled.ticket);
        RasterJobs::cancel(cancelled.ticket);
        QCOMPARE(RasterJobs::statistics().value("queued").toInt(),2);
        QCOMPARE(RasterJobs::statistics().value("interactiveQueued").toInt(),0);
        QVERIFY(!RasterJobs::foregroundBusy());

        reader.submit("references");
        QTRY_COMPARE_WITH_TIMEOUT(reader.pendingCommands(),0,10000);
        QCOMPARE(reader.data().value("references").toList().size(),8);
        QCOMPARE(reader.renderSource()->indexStatistics().value("rasterDeferrals").toULongLong(),qulonglong(0));
        cancelled.release();

        resume.release(workers.size());
        for(auto &worker:workers)worker.waitForFinished();
        release.dismiss();
        QTRY_VERIFY_WITH_TIMEOUT(!reader.cachedPage(0,1,true).isNull(),10000);
        auto active=RasterJobs::enqueue();
        QVERIFY(active);
        {
            RasterJobs::Run running(active);
            RasterJobs::cancel(active);
            QCOMPARE(RasterJobs::statistics().value("interactiveRunning").toInt(),1);
            QVERIFY(RasterJobs::foregroundBusy());
        }
        QCOMPARE(RasterJobs::statistics().value("interactiveRunning").toInt(),0);
        QVERIFY(!RasterJobs::foregroundBusy());

        const auto coldPath=scratch.filePath("under-continuous-demand.pdf");
        QVERIFY(QFile::copy(path,coldPath));
        ReaderController cold;
        cold.openFile(QUrl::fromLocalFile(coldPath));
        QTRY_COMPARE_WITH_TIMEOUT(cold.pageCount(),2,10000);
        QTRY_COMPARE_WITH_TIMEOUT(cold.pendingCommands(),0,10000);
        HeldRasterAdmission uninterrupted;
        QVERIFY(uninterrupted.ticket && RasterJobs::foregroundBusy());
        cold.submit("references");
        QTRY_COMPARE_WITH_TIMEOUT(cold.pendingCommands(),0,10000);
        QCOMPARE(cold.data().value("references").toList().size(),8);
        const auto progress=cold.renderSource()->indexStatistics();
        QVERIFY(progress.value("rasterDeferrals").toULongLong()>0);
        QVERIFY(progress.value("maxRasterYieldMs").toDouble()>=200.0);
        QVERIFY(RasterJobs::foregroundBusy());
    }

void ReaderChecks::coldCitationQueriesUseTheCooperativeReferenceGate() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/citation.pdf";
        QVERIFY(QFile::copy(root+"/tests/fixtures/narrative-citation.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),2,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        const auto source=reader->renderSource();reader->submit("citations",{{"page",0}});
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(!reader->data().value("citations").toList().isEmpty());
        const auto steps=source->indexStatistics().value("referenceSteps").toULongLong();QVERIFY(steps>1);
        reader->submit("references");QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QCOMPARE(reader->data().value("references").toList().size(),8);QCOMPARE(source->indexStatistics().value("referenceSteps").toULongLong(),steps);
    }

void ReaderChecks::indexQueriesCancelOnTabSwitchTabCloseAndGlobalQuit() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/index-close.pdf";
        QVERIFY(QFile::copy(root+"/tests/fixtures/narrative-citation.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);
        // Keep explicit cancellation cold; visible-page prewarming has separate cursor checks.
        view.window->hide();view.workspace.openFile(QUrl::fromLocalFile(path));
        auto *reader=view.workspace.activeReader();QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),2,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        const auto source=reader->renderSource();HeldRasterAdmission held;QVERIFY(held.ticket);
        reader->submit("references");view.workspace.newTab();
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(!reader->data().contains("references"));QVERIFY(reader->error().isEmpty());
        view.workspace.selectTab(0);QTRY_VERIFY(!readerSurfaceForTest(view.window)->property("positionRestoring").toBool());
        reader->submit("references");QPointer<ReaderController> old=reader;
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"requestCloseTab",Q_ARG(QVariant,0)));
        QTRY_COMPARE_WITH_TIMEOUT(view.workspace.tabs().size(),1,10000);QTRY_VERIFY(old.isNull());
        QVERIFY(source->indexStatistics().value("cancelledQueries").toULongLong()>0);
        view.workspace.openFile(QUrl::fromLocalFile(path));reader=view.workspace.activeReader();
        QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),2,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        reader->submit("references");QSignalSpy accepted(view.workspace.quitCoordinator(),&QuitCoordinator::accepted);
        view.workspace.requestQuit();QTRY_COMPARE_WITH_TIMEOUT(accepted.count(),1,10000);
        QVERIFY(!view.window->isVisible());held.release();
    }

void ReaderChecks::previewIndexesShareTheFrozenSourceAndKeepIndependentCancellation() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/preview-index.pdf",other=scratch.path()+"/other.pdf";
        QVERIFY(QFile::copy(root+"/tests/fixtures/narrative-citation.pdf",path));QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",other));
        WorkspaceController workspace;workspace.openFile(QUrl::fromLocalFile(path));auto *reader=workspace.activeReader();
        QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),2,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        const auto source=reader->renderSource();auto *preview=workspace.preview();const double y=reader->pages().first().toMap().value("height").toDouble()-694;
        HeldRasterAdmission held;QVERIFY(held.ticket);preview->openAt(reader,0,144,y,320,200,1);
        QTRY_VERIFY(source->indexStatistics().value("rasterDeferrals").toULongLong()>0);preview->close();
        QTRY_VERIFY(source->indexStatistics().value("cancelledQueries").toULongLong()>0);QVERIFY(!preview->visible() && !preview->loading());held.release();
        reader->submit("references");QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QVERIFY(reader->error().isEmpty());
        const auto steps=source->indexStatistics().value("referenceSteps").toULongLong();
        preview->openAt(reader,0,144,y,320,200,1);QTRY_VERIFY_WITH_TIMEOUT(preview->visible(),10000);
        QCOMPARE(preview->model().value("kind").toString(),QString("reference"));QCOMPARE(source->indexStatistics().value("referenceSteps").toULongLong(),steps);
        QObject owner;auto *frozen=preview->createWindowReader(&owner);QVERIFY(frozen);QCOMPARE(frozen->renderSource(),source);
        QTRY_COMPARE_WITH_TIMEOUT(frozen->pendingCommands(),0,10000);reader->openFile(QUrl::fromLocalFile(other));
        QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),3,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(!preview->visible());QCOMPARE(frozen->pageCount(),2);frozen->submit("references");
        QTRY_COMPARE_WITH_TIMEOUT(frozen->pendingCommands(),0,10000);QCOMPARE(frozen->data().value("references").toList().size(),8);
    }

void ReaderChecks::sharedNavigationControllerKeepsFullPayloadAndTheTwentyEntryPolicy() {
        NavigationController navigation;QCOMPARE(navigation.state().value("limit").toInt(),20);
        const auto location=[](int page){return QVariantMap{{"page",page},{"anchor",QVariantMap{{"page",page},{"y",73.25}}},{"offsetPt",975.5},{"xPt",-43.125},{"zoomPercent",137.5},{"fitting",false},{"fitPreset","page"},{"selection",QVariantMap{{"page",page},{"start",19},{"end",4}}}};};
        for(int page=0;page<25;++page)QVERIFY(navigation.record(location(page)));
        QCOMPARE(navigation.state().value("back").toList().size(),20);QCOMPARE(navigation.state().value("back").toList().first().toMap().value("page").toInt(),5);
        const auto target=navigation.back(location(30));QCOMPARE(target,location(24));QCOMPARE(navigation.forward(target),location(30));
        const auto before=navigation.state();auto bad=location(2);bad["zoomPercent"]=qQNaN();QVERIFY(!navigation.record(bad));QVERIFY(!navigation.error().isEmpty());QCOMPARE(navigation.state(),before);
        navigation.clear();QVERIFY(navigation.error().isEmpty());QVERIFY(navigation.state().value("back").toList().isEmpty());QVERIFY(navigation.back(location(0)).isEmpty());
    }

void ReaderChecks::readingBackForwardRestoresSelectionFractionalZoomAndBothLayoutAnchors_data() {
        QTest::addColumn<QString>("layout");QTest::newRow("continuous")<<QString("Continuous");QTest::newRow("facing")<<QString("Facing");
    }

void ReaderChecks::readingBackForwardRestoresSelectionFractionalZoomAndBothLayoutAnchors() {
        QFETCH(QString,layout);QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/navigation.pdf";
        QVERIFY(QFile::copy(QCoreApplication::applicationDirPath()+"/fixtures/qt-nine-pages.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *window=view.window;auto *reader=view.workspace.activeReader();
        if(qEnvironmentVariableIsSet("LYRA_READER_NAVIGATION_DARK_NARROW")){readerSurfaceForTest(window)->setProperty("appearance","dark");window->resize(700,600);}
        QTRY_COMPARE_WITH_TIMEOUT(reader->pageCount(),9,10000);QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);QTRY_VERIFY(!readerSurfaceForTest(window)->property("positionRestoring").toBool());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setPageLayout",Q_ARG(QVariant,layout)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,10000);
        QVERIFY(settleReaderViewport(window));
        readerSurfaceForTest(window)->setProperty("fitting",false);const double scale=1.375*readerSurfaceForTest(window)->property("calibrationFactor").toDouble();
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"changeZoom",Q_ARG(QVariant,scale),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,6),Q_ARG(QVariant,150.0)));
        auto *list=visualItem(window->contentItem(),"pageList");QVERIFY(list);list->setProperty("contentX",std::min(75.0,std::max(0.0,list->property("contentWidth").toDouble()-list->width())));
        readerSurfaceForTest(window)->setProperty("selection",QVariantMap{{"page",6},{"start",19},{"end",4}});
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"saveReadingPosition"));const auto saved=view.workspace.viewState(reader);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"jumpFromPreview",Q_ARG(QVariant,2),Q_ARG(QVariant,80.0)));
        QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),2);QVERIFY(readerSurfaceForTest(window)->property("canGoBack").toBool());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"goBack"));
        // Restoration is synchronous; no queued callback may later target another document.
        QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),6);QVERIFY(std::abs(readerSurfaceForTest(window)->property("zoomPercent").toDouble()-137.5)<1e-8);
        auto *navigation=window->findChild<NavigationController *>("navigationController");QVERIFY(navigation);
        const auto restored=navigation->state().value("forward").toList();QCOMPARE(restored.size(),1);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"saveReadingPosition"));const auto after=view.workspace.viewState(reader);
        const auto originalAnchor=saved.value("viewportAnchor").toMap();
        const auto anchorError=[&](const QVariantMap &state){return std::abs(state.value("viewportAnchor").toMap().value("y").toDouble()-originalAnchor.value("y").toDouble())*readerSurfaceForTest(window)->property("zoom").toDouble()*window->devicePixelRatio();};
        QCOMPARE(after.value("viewportAnchor").toMap().value("page"),originalAnchor.value("page"));
        // ListView can quantize its virtual row origin at fractional scale. Preserve
        // the page and stay within one device pixel, including repeated round trips.
        QVERIFY2(anchorError(after)<1,qPrintable(QString("Anchor error: %1 device pixels").arg(anchorError(after),0,'g',17)));
        QVERIFY(std::abs(after.value("documentX").toDouble()-saved.value("documentX").toDouble())<.5);
        for(int i=0;i<20;++i){
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"goForward"));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"goBack"));
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"saveReadingPosition"));const auto repeated=view.workspace.viewState(reader);
            QCOMPARE(repeated.value("viewportAnchor").toMap().value("page"),originalAnchor.value("page"));
            QVERIFY2(anchorError(repeated)<1,qPrintable(QString("Round trip %1 anchor error: %2 device pixels").arg(i).arg(anchorError(repeated),0,'g',17)));
        }
        QVariant location;QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"currentNavigationLocation",Q_RETURN_ARG(QVariant,location)));
        const auto payload=location.metaType().id()==qMetaTypeId<QJSValue>()?location.value<QJSValue>().toVariant().toMap():location.toMap();
        QCOMPARE(payload.value("selection").toMap().value("start").toInt(),19);QCOMPARE(payload.value("selection").toMap().value("end").toInt(),4);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"goForward"));QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),2);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"goBack"));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"jumpFromPreview",Q_ARG(QVariant,3),Q_ARG(QVariant,40.0)));QVERIFY(!readerSurfaceForTest(window)->property("canGoForward").toBool());
        const auto count=navigation->state().value("back").toList().size();QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,4),Q_ARG(QVariant,0.0)));QCOMPARE(navigation->state().value("back").toList().size(),count);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"jumpFromPreview",Q_ARG(QVariant,-1),Q_ARG(QVariant,0)));QCOMPARE(navigation->state().value("back").toList().size(),count);QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),4);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"jumpFromPreview",Q_ARG(QVariant,5),Q_ARG(QVariant,20.0)));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"goBack"));
        auto *back=visualItem(window->contentItem(),"navigationBack"),*forward=visualItem(window->contentItem(),"navigationForward");QVERIFY(back && forward);QTRY_VERIFY(back->isVisible() && forward->isVisible());
        QVERIFY(forward->mapRectToScene(forward->boundingRect()).right()<=window->width());
        QVERIFY(QMetaObject::invokeMethod(forward,"clicked"));QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),5);QVERIFY(QMetaObject::invokeMethod(back,"clicked"));QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),4);
        const auto snapshot=qEnvironmentVariable("LYRA_READER_NAVIGATION_SNAPSHOT");if(!snapshot.isEmpty()){QTest::qWait(80);QVERIFY(window->grabWindow().save(snapshot+"-"+layout+".png"));}
        view.workspace.newTab();QTest::qWait(60);QVERIFY(!readerSurfaceForTest(window)->property("canGoBack").toBool() && !readerSurfaceForTest(window)->property("canGoForward").toBool());
        view.workspace.selectTab(0);QTRY_VERIFY(!readerSurfaceForTest(window)->property("positionRestoring").toBool());QVERIFY(!readerSurfaceForTest(window)->property("canGoBack").toBool());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"jumpFromPreview",Q_ARG(QVariant,2),Q_ARG(QVariant,20.0)));reader->openFile(reader->fileUrl());
        QTRY_VERIFY(!reader->loading() && reader->pendingCommands()==0 && !readerSurfaceForTest(window)->property("positionRestoring").toBool());QVERIFY(!readerSurfaceForTest(window)->property("canGoBack").toBool());
    }

void ReaderChecks::readerShortcutsDoNotCaptureKeysFromTheNativeOpenDialog() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/reader.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;
        view.workspace.openFile(QUrl::fromLocalFile(path));QTRY_VERIFY(view.workspace.activeReader()->pageCount()==1 && !view.workspace.activeReader()->loading() && view.workspace.activeReader()->pendingCommands()==0);
        QVERIFY(settleReaderViewport(window));window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);QVERIFY(readerSurfaceForTest(window)->property("readerKeyboardEnabled").toBool());
        auto *picker=window->findChild<QObject *>("documentOpenDialog");QVERIFY(picker);QVERIFY(picker->setProperty("currentFolder",QUrl::fromLocalFile(scratch.path())));
        const auto closePicker=qScopeGuard([&]{picker->setProperty("visible",false);});QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"openDialog"));QTRY_VERIFY(picker->property("visible").toBool());
        QTRY_VERIFY(QGuiApplication::focusWindow()!=window);QVERIFY(!readerSurfaceForTest(window)->property("readerKeyboardEnabled").toBool());
        auto *dialog=QGuiApplication::focusWindow();if(!dialog)QSKIP("The platform file picker is outside this process; real keyboard acceptance remains required.");
        QTest::keyClick(dialog,Qt::Key_Escape);QTRY_VERIFY(!picker->property("visible").toBool());window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);QVERIFY(readerSurfaceForTest(window)->property("readerKeyboardEnabled").toBool());
    }

void ReaderChecks::filePickerWaitsForTheFirstRowsAfterAReadyEmptySnapshot() {
        QQuickWindow owner;owner.setTitle("Synthetic picker readiness");owner.show();QTRY_VERIFY(owner.isVisible());
        FilePickerModelFixture model;FilePickerListFixture list(&model,owner.contentItem());QObject dialog;
        dialog.setProperty("visible",true);dialog.setProperty("currentFolder",model.folder());
        FileDialogNavigation navigation;navigation.track(&dialog,&owner);
        QVERIFY(QMetaObject::invokeMethod(&navigation,"refresh"));QCOMPARE(list.currentIndex(),-1);
        list.setRows(2);QTRY_COMPARE_WITH_TIMEOUT(list.currentIndex(),0,2000);
        list.setCurrentIndex(1);QCoreApplication::processEvents();QCOMPARE(list.currentIndex(),1);
        list.setCurrentIndex(-1);QCoreApplication::processEvents();QCOMPARE(list.currentIndex(),-1);
        navigation.track(nullptr,&owner);list.setRows(3);QCoreApplication::processEvents();QCOMPARE(list.currentIndex(),-1);
    }

void ReaderChecks::filePickerKeepsKeyboardSelectionValidAfterEnteringASmallerFolder() {
        QTemporaryDir scratch,empty;QVERIFY(scratch.isValid() && empty.isValid());QDir directory(scratch.path());
        for(int i=0;i<90;++i)QVERIFY(directory.mkdir(QString("directory-%1").arg(i,3,10,QChar('0'))));
        const auto child=directory.filePath("directory-080");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",child+"/first.pdf"));QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",child+"/second.pdf"));
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *picker=view.window->findChild<QObject *>("documentOpenDialog");QVERIFY(picker);QVERIFY(picker->setProperty("currentFolder",QUrl::fromLocalFile(empty.path())));
        QQmlExpression fallback(qmlContext(picker),picker,QStringLiteral("FileDialog.DontUseNativeDialog"));const auto options=fallback.evaluate();QVERIFY2(!fallback.hasError(),qPrintable(fallback.error().toString()));QVERIFY(picker->setProperty("options",options));
        const auto closePicker=qScopeGuard([&]{picker->setProperty("visible",false);});QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"openDialog"));QTRY_VERIFY(picker->property("visible").toBool());QTRY_VERIFY(QGuiApplication::focusWindow()!=view.window);
        QPointer<QQuickWindow> dialog;QPointer<QQuickItem> list;
        const auto locate=[&]{for(auto *window:QGuiApplication::allWindows())if(auto *quick=qobject_cast<QQuickWindow *>(window))if(quick->isVisible())if(auto *found=visualItem(quick->contentItem(),"fileDialogListView"))if(found->isVisible() && found->window()){list=found;dialog=found->window();return true;}return false;};
        QTRY_VERIFY_WITH_TIMEOUT(locate(),5000);
        QTRY_COMPARE_WITH_TIMEOUT(list->property("count").toInt(),0,5000);
        // Follow the actual location editor path; do not inject a private delegate state.
        dialog->requestActivate();QTRY_COMPARE_WITH_TIMEOUT(QGuiApplication::focusWindow(),dialog.data(),5000);QTest::keyClick(dialog,Qt::Key_L,Qt::ControlModifier);QTRY_VERIFY_WITH_TIMEOUT(dialog->activeFocusItem() && dialog->activeFocusItem()->property("selectedText").isValid(),3000);QInputMethodEvent location;location.setCommitString(scratch.path());QCoreApplication::sendEvent(dialog->activeFocusItem(),&location);QCOMPARE(dialog->activeFocusItem()->property("text").toString(),scratch.path());QTest::keyClick(dialog,Qt::Key_Return);
        QTRY_COMPARE_WITH_TIMEOUT(picker->property("currentFolder").toUrl(),QUrl::fromLocalFile(scratch.path()),5000);QTRY_COMPARE_WITH_TIMEOUT(list->property("count").toInt(),90,5000);QTRY_COMPARE_WITH_TIMEOUT(list->property("currentIndex").toInt(),0,3000);
        QTRY_VERIFY(visualItem(dialog->contentItem(),"fileDialogDelegate0"));
        const auto focusInList=[&]{for(auto *item=dialog->activeFocusItem();item;item=item->parentItem())if(item==list)return true;return false;};
        const auto filterFocused=[&]{for(auto *item=dialog->activeFocusItem();item;item=item->parentItem())if(item->inherits("QQuickComboBox"))return true;return false;};
        // Qt's fallback links backward Tab from the filter to its current file delegate.
        for(int step=0;step<32 && !filterFocused();++step)QTest::keyClick(dialog,Qt::Key_Tab);
        QVERIFY(filterFocused());QTest::keyClick(dialog,Qt::Key_Backtab,Qt::ShiftModifier);QVERIFY2(focusInList(),"Backward Tab from the filter must reach the nonempty file view");
        for(int i=0;i<82 && list->property("currentIndex").toInt()!=80;++i)QTest::keyClick(dialog,Qt::Key_Down);
        QCOMPARE(list->property("currentIndex").toInt(),80);QTest::keyClick(dialog,Qt::Key_Return);
        QTRY_COMPARE_WITH_TIMEOUT(picker->property("currentFolder").toUrl(),QUrl::fromLocalFile(child),5000);QTRY_COMPARE_WITH_TIMEOUT(list->property("count").toInt(),2,5000);QTRY_COMPARE_WITH_TIMEOUT(list->property("currentIndex").toInt(),0,5000);
        QTest::keyClick(dialog,Qt::Key_Down);QTRY_COMPARE(list->property("currentIndex").toInt(),1);QTest::qWait(20);QCOMPARE(list->property("currentIndex").toInt(),1);
        QTest::keyClick(dialog,Qt::Key_Up);QTest::keyClick(dialog,Qt::Key_Return);QTRY_VERIFY(!picker->property("visible").toBool());QTRY_COMPARE_WITH_TIMEOUT(view.workspace.activeReader()->pageCount(),1,10000);QCOMPARE(view.workspace.activeReader()->fileUrl(),QUrl::fromLocalFile(child+"/first.pdf"));
    }

void ReaderChecks::navigationKeysBelongToTheFocusedReaderInsteadOfTransientAncestors() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.path()+"/navigation-keys.pdf";
        QVERIFY(QFile::copy(QCoreApplication::applicationDirPath()+"/fixtures/qt-nine-pages.pdf",path));NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *window=view.window;auto *reader=view.workspace.activeReader();
        QTRY_VERIFY(reader->pageCount()==9 && !reader->loading() && reader->pendingCommands()==0 && !readerSurfaceForTest(window)->property("positionRestoring").toBool());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,6),Q_ARG(QVariant,100.0)));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"jumpFromPreview",Q_ARG(QVariant,2),Q_ARG(QVariant,20.0)));
        auto *navigation=window->findChild<NavigationController *>("navigationController");QVERIFY(navigation);window->requestActivate();QTRY_VERIFY(navigation->keyboardFocus());
        QTest::keyClick(window,Qt::Key_PageDown);QTRY_COMPARE_WITH_TIMEOUT(readerSurfaceForTest(window)->property("currentPage").toInt(),3,3000);
        QTest::keyClick(window,Qt::Key_PageUp);QTRY_COMPARE_WITH_TIMEOUT(readerSurfaceForTest(window)->property("currentPage").toInt(),2,3000);
        auto *pageNumber=visualItem(window->contentItem(),"pageNumber");QVERIFY(pageNumber);pageNumber->forceActiveFocus();QTRY_VERIFY(pageNumber->hasActiveFocus());
        QTest::keyClick(window,Qt::Key_PageDown);QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),2);
        QTest::keyClick(window,Qt::Key_PageUp);QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),2);
        QTest::keyClick(window,Qt::Key_Home,Qt::ControlModifier);QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),2);
        QTest::keyClick(window,Qt::Key_End,Qt::ControlModifier);QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),2);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"focusReadingView"));
        QTest::keyClick(window,Qt::Key_Left,Qt::AltModifier);QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),6);QVERIFY(readerSurfaceForTest(window)->property("canGoForward").toBool());
        QTest::keyClick(window, Qt::Key_BracketRight, Qt::ControlModifier);
        QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(), 2);
        QTest::keyClick(window, Qt::Key_BracketLeft, Qt::ControlModifier);
        QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(), 6);
        QQuickWindow auxiliary;auxiliary.setTransientParent(window);auxiliary.setFlag(Qt::Dialog);auxiliary.show();auxiliary.requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),&auxiliary);QVERIFY(!navigation->keyboardFocus());
        QTest::keyClick(&auxiliary,Qt::Key_Right,Qt::AltModifier);QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),6);QVERIFY(readerSurfaceForTest(window)->property("canGoForward").toBool());
        QTest::keyClick(&auxiliary,Qt::Key_PageDown);QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),6);
        QVERIFY(auxiliary.close());window->requestActivate();QTRY_VERIFY(navigation->keyboardFocus());QTest::keyClick(window,Qt::Key_Right,Qt::AltModifier);QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),2);
    }

void ReaderChecks::tabMenuKeepsItsOwnerAndStopsWhenCloseIsCancelled() {
    QTemporaryDir scratch;
    NativeCorpus::Viewer view;
    auto *window=view.window;
    QVERIFY(window);
    window->resize(1200,900);
    window->requestActivate();
    QList<ReaderController *> readers;
    for (int i=0;i<3;++i) {
        const auto path=scratch.filePath(QString::number(i)+".pdf");
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        view.workspace.openFile(QUrl::fromLocalFile(path));
        auto *reader=view.workspace.activeReader();
        readers.append(reader);
        QTRY_VERIFY(reader->pageCount()==1 && !reader->pendingCommands());
    }
    QVERIFY(settleReaderViewport(window));
    auto *menu=window->findChild<QObject *>("tabContextMenu");
    auto *other=window->findChild<QQuickItem *>("closeOtherTabsAction");
    auto *prompt=window->findChild<QObject *>("closeChangesConfirmation");
    QVERIFY(menu && other && prompt);
    auto *firstTab=visualItem(window->contentItem(),"tabSurface0");
    auto *moreMenu=window->findChild<QObject *>("tabMoreMenu");
    QVERIFY(firstTab && moreMenu);
    firstTab->forceActiveFocus(Qt::TabFocusReason);
    QTest::keyClick(window,Qt::Key_F10,Qt::ShiftModifier);
    QTRY_VERIFY(menu->property("opened").toBool());
    for(int i=0;i<3;++i) QTest::keyClick(window,Qt::Key_Down);
    QTRY_COMPARE(menu->property("currentIndex").toInt(),4);
    QTest::keyClick(window,Qt::Key_Right);
    QTRY_VERIFY(moreMenu->property("opened").toBool());
    QTRY_COMPARE(moreMenu->property("currentIndex").toInt(),0);
    if (qEnvironmentVariableIsSet("LYRA_READER_QT_UI_CAPTURE")) {
        QTest::qWait(80);
        QVERIFY(window->grabWindow().save(qEnvironmentVariable("LYRA_READER_QT_UI_CAPTURE")+"/tab-submenu.png"));
    }
    QTest::keyClick(window,Qt::Key_Escape);
    QTRY_VERIFY(!moreMenu->property("visible").toBool());
    QVERIFY(menu->property("visible").toBool());
    QTest::keyClick(window,Qt::Key_Escape);
    QTRY_VERIFY(!menu->property("visible").toBool());
    QTRY_VERIFY(firstTab->hasActiveFocus());
    QCOMPARE(view.workspace.activeReader(),readers[2]);
    readers[2]->submit("bookmark_create",{{"page",0},{"yPt",10}});
    QTRY_VERIFY(readers[2]->hasUnsavedChanges() && !readers[2]->pendingCommands());
    for(int attempt=0;attempt<2;++attempt) {
        auto *tab=visualItem(window->contentItem(),"tabSurface0");
        QVERIFY(tab);
        QTest::mouseClick(window,Qt::RightButton,Qt::NoModifier,tab->mapToScene({20,15}).toPoint());
        QTRY_VERIFY(menu->property("visible").toBool());
        QCOMPARE(view.workspace.activeReader(),readers[2]);
        QVERIFY(other->isEnabled());
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,other->mapToScene(other->boundingRect().center()).toPoint());
        if(!attempt) {
            QTRY_VERIFY(prompt->property("visible").toBool());
            QVERIFY(QMetaObject::invokeMethod(prompt,"reject"));
            QTRY_VERIFY(!prompt->property("visible").toBool());
            QCOMPARE(view.workspace.tabs().size(),3);
            readers[2]->submit("marks_undo");
            QTRY_VERIFY(!readers[2]->hasUnsavedChanges() && !readers[2]->pendingCommands());
            QCOMPARE(view.workspace.tabs().size(),3);
        }
    }
    QTRY_COMPARE(view.workspace.tabs().size(),1);
    QCOMPARE(view.workspace.activeReader(),readers[0]);
}

void ReaderChecks::recentHistoryIsSharedByAllReaderWindows() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());
        const auto firstPath=scratch.path()+"/first.pdf",secondPath=scratch.path()+"/second.pdf";
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",firstPath));QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",secondPath));
        QSettings settings;settings.setValue("reader/recentDocuments",QVariantList{QVariantMap{{"url","https://example.invalid/document.pdf"}},QVariantMap{{"url",QUrl::fromLocalFile(firstPath).toString()},{"title",""}},QVariantMap{{"url",QUrl::fromLocalFile(firstPath).toString()},{"title","duplicate"}}});
        WorkspaceController first,second;
        QCOMPARE(first.recentDocuments().size(),1);QCOMPARE(first.recentDocuments(),second.recentDocuments());
        QCOMPARE(first.recentDocuments().first().toMap().value("title").toString(),QString("first.pdf"));
        first.clearRecentDocuments();QVERIFY(second.recentDocuments().isEmpty());
        first.openFile(QUrl::fromLocalFile(firstPath));QTRY_COMPARE_WITH_TIMEOUT(first.activeReader()->pageCount(),1,10000);
        QTRY_COMPARE(second.recentDocuments().size(),1);QCOMPARE(first.recentDocuments(),second.recentDocuments());
        second.openFile(QUrl::fromLocalFile(secondPath));QTRY_COMPARE_WITH_TIMEOUT(second.activeReader()->pageCount(),3,10000);
        QTRY_COMPARE(first.recentDocuments().size(),2);QCOMPARE(first.recentDocuments(),second.recentDocuments());
        QCOMPARE(first.recentDocuments().first().toMap().value("title").toString(),QString("second.pdf"));
        const auto url=QUrl::fromLocalFile(secondPath);
        QVERIFY(!first.removeRecentDocument(url,"obsolete"));
        QCOMPARE(second.recentDocuments().size(),2);
        QVERIFY(first.removeRecentDocument(url,second.recentDocuments().first().toMap().value("documentId").toString()));
        QCOMPARE(second.recentDocuments().size(),1);
        QCOMPARE(second.recentDocuments(),first.recentDocuments());
        QVERIFY(QFileInfo::exists(secondPath));
        first.clearRecentDocuments();QVERIFY(second.recentDocuments().isEmpty());
        second.activeReader()->openFile(QUrl::fromLocalFile(secondPath));QTRY_COMPARE_WITH_TIMEOUT(second.activeReader()->pendingCommands(),0,10000);QTRY_COMPARE(first.recentDocuments().size(),1);
        WorkspaceController third;QCOMPARE(third.recentDocuments(),first.recentDocuments());third.clearRecentDocuments();QVERIFY(first.recentDocuments().isEmpty());QVERIFY(second.recentDocuments().isEmpty());
    }

void ReaderChecks::accessibleTabsExposeSelectionAndActivationAfterAsyncLoads() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());
        const auto firstPath=scratch.path()+"/first.pdf",secondPath=scratch.path()+"/second.pdf";
        QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",firstPath));QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",secondPath));
        WorkspaceController workspace;QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);
        engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
        workspace.openFile(QUrl::fromLocalFile(firstPath));auto *first=workspace.activeReader();
        workspace.openFile(QUrl::fromLocalFile(secondPath));auto *second=workspace.activeReader();QVERIFY(first!=second);
        QTRY_COMPARE_WITH_TIMEOUT(first->pageCount(),3,10000);QTRY_COMPARE_WITH_TIMEOUT(second->pageCount(),1,10000);
        QTRY_COMPARE_WITH_TIMEOUT(first->pendingCommands(),0,10000);QTRY_COMPARE_WITH_TIMEOUT(second->pendingCommands(),0,10000);
        const auto tab=[&](const QString &name) {
            std::function<QAccessibleInterface *(QQuickItem *)> find=[&](QQuickItem *item)->QAccessibleInterface * {
                auto *interface=QAccessible::queryAccessibleInterface(item);
                if(interface && interface->role()==QAccessible::PageTab && interface->text(QAccessible::Name)==name)return interface;
                for(auto *child:item->childItems())if(auto *found=find(child))return found;
                return nullptr;
            };
            return find(window->contentItem());
        };
        QTRY_VERIFY(tab("first.pdf") && tab("second.pdf"));
        QTRY_VERIFY(tab("second.pdf")->state().selected);QVERIFY(!tab("first.pdf")->state().selected);
        auto *action=tab("first.pdf")->actionInterface();QVERIFY(action);QVERIFY(action->actionNames().contains(QAccessibleActionInterface::pressAction()));
        action->doAction(QAccessibleActionInterface::pressAction());QTRY_COMPARE(workspace.activeReader(),first);
        QTRY_VERIFY(tab("first.pdf")->state().selected);QVERIFY(!tab("second.pdf")->state().selected);
    }

void ReaderChecks::requestedWindowRegionOverridesSavedFirstPagePosition() {
        WorkspaceController saved;const auto url=QUrl::fromLocalFile(root+"/tests/fixtures/multipage.pdf");
        saved.openFile(url);QTRY_COMPARE_WITH_TIMEOUT(saved.activeReader()->pageCount(),3,10000);
        saved.saveViewState(saved.activeReader(),{{"page",2},{"offset",1800},{"viewportAnchor",QVariantMap{{"page",2},{"y",99}}},{"zoom",1},{"fitting",false}});
        WorkspaceController workspace;QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);
        engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
        readerSurfaceForTest(window)->setProperty("requestedPage",0);readerSurfaceForTest(window)->setProperty("requestedY",150.0);workspace.openFile(url);
        QTRY_COMPARE_WITH_TIMEOUT(workspace.activeReader()->pageCount(),3,10000);QTRY_COMPARE_WITH_TIMEOUT(workspace.activeReader()->pendingCommands(),0,10000);
        QTRY_COMPARE(readerSurfaceForTest(window)->property("requestedPage").toInt(),-1);
        auto *view=window->findChild<QQuickItem *>("pageList");QVERIFY(view);
        QTRY_VERIFY(visualItem(window->contentItem(),"pdfPage0"));
        QTRY_VERIFY(qAbs(visualItem(window->contentItem(),"pdfPage0")->mapToItem(view,QPointF(0,0)).y()+150.0*readerSurfaceForTest(window)->property("zoom").toDouble())<1);
        QSignalSpy requested(&workspace,&WorkspaceController::newWindowRequested);workspace.openInNewWindow(url,1,200);
        QCOMPARE(requested.size(),1);QCOMPARE(requested.first().at(1).toInt(),1);QCOMPARE(requested.first().at(2).toDouble(),200.0);
        readerSurfaceForTest(window)->setProperty("requestedPage",1);readerSurfaceForTest(window)->setProperty("requestedY",200.0);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"restorePosition"));
        QTRY_COMPARE_WITH_TIMEOUT(workspace.activeReader()->pendingCommands(),0,10000);
        QTRY_VERIFY(visualItem(window->contentItem(),"pdfPage1"));
        QTRY_VERIFY(qAbs(visualItem(window->contentItem(),"pdfPage1")->mapToItem(view,QPointF(0,0)).y()+200.0*readerSurfaceForTest(window)->property("zoom").toDouble())<1);
    }

void ReaderChecks::latePageZoomPreservesTheVisiblePointAndReadingPosition_data() {
        QTest::addColumn<bool>("facing");QTest::addColumn<bool>("legacy");
        QTest::newRow("continuous")<<false<<false;
        QTest::newRow("facing-right-page")<<true<<false;
        QTest::newRow("legacy-continuous-offset")<<false<<true;
        QTest::newRow("legacy-facing-offset")<<true<<true;
    }

void ReaderChecks::latePageZoomPreservesTheVisiblePointAndReadingPosition() {
        QFETCH(bool,facing);QFETCH(bool,legacy);
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto file=scratch.path()+"/late-page.pdf";
        QVERIFY(QFile::copy(QCoreApplication::applicationDirPath()+"/fixtures/qt-nine-pages.pdf",file));
        const auto url=QUrl::fromLocalFile(file);QVariantMap saved;QPointF savedPoint;
        {
            WorkspaceController workspace;QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);
            engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
            auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
            readerSurfaceForTest(window)->setProperty("requestedPage",6);readerSurfaceForTest(window)->setProperty("requestedY",150.0);workspace.openFile(url);
            QTRY_COMPARE_WITH_TIMEOUT(workspace.activeReader()->pageCount(),9,10000);QTRY_COMPARE_WITH_TIMEOUT(workspace.activeReader()->pendingCommands(),0,10000);
            auto *view=window->findChild<QQuickItem *>("pageList");QVERIFY(view);
            // Wait for the requested opening region, so an initial deferred
            // saved-position restore cannot race the first simulated interaction.
            QTRY_VERIFY_WITH_TIMEOUT(visualItem(window->contentItem(),"pdfPage6") && visualItem(window->contentItem(),"pdfPage6")->property("texturesReady").toBool(),10000);
            if(facing) {
                QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setPageLayout",Q_ARG(QVariant,"Facing")));
                QTRY_COMPARE_WITH_TIMEOUT(workspace.activeReader()->pendingCommands(),0,10000);
                // Layout changes preserve the percentage. This anchor fixture explicitly
                // fits both pages before zooming, instead of relying on a sticky preset.
                QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"fitWidth"));
            }
            QVERIFY(settleReaderViewport(window));
            readerSurfaceForTest(window)->setProperty("fitting",false);
            // Start at the loop's minimum scale so the chosen anchor remains
            // representable: zoom-out clamping is exercised by separate cases.
            // A high device scale may put the 400% ceiling below a raw 4.0.
            // Keep three distinct zooms even there, rather than testing a clamped no-op.
            auto *surface=readerSurfaceForTest(window);
            const double unit=qMin(1.0,surface->property("calibrationFactor").toDouble());
            QVERIFY(unit>0);
            QVERIFY(QMetaObject::invokeMethod(surface,"changeZoom",Q_ARG(QVariant,2.7*unit),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));
            QCOMPARE(surface->property("zoom").toDouble(),2.7*unit);
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,6),Q_ARG(QVariant,150.0)));
            const auto page=[&]{return visualItem(window->contentItem(),"pdfPage6");};
            QTRY_VERIFY_WITH_TIMEOUT(page() && page()->property("texturesReady").toBool(),10000);
            const QPointF anchor(view->width()/2,180);
            const auto point=page()->mapFromItem(view,anchor)/readerSurfaceForTest(window)->property("zoom").toDouble();
            for(int step=0;step<12;++step) {
                const double scale=unit*(step%3==0?2.7:step%3==1?4.0:3.6);
                QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"changeZoom",Q_ARG(QVariant,scale),Q_ARG(QVariant,anchor.x()),Q_ARG(QVariant,anchor.y())));
                QTest::qWait(16);QVERIFY(page());
                QCOMPARE(surface->property("zoom").toDouble(),scale);
                const auto actual=page()->mapFromItem(view,anchor)/scale;
                QVERIFY2(QLineF(point,actual).length()<0.5,qPrintable(QString("Zoom anchor drift: %1 pt step=%2 initial=(%3,%4) actual=(%5,%6) zoom=%7 width=%8").arg(QLineF(point,actual).length()).arg(step).arg(point.x()).arg(point.y()).arg(actual.x()).arg(actual.y()).arg(readerSurfaceForTest(window)->property("zoom").toDouble()).arg(view->width())));
            }
            QTRY_VERIFY_WITH_TIMEOUT(page() && page()->property("texturesReady").toBool(),10000);QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),facing?5:6);
            // Retain a specifically selected right-hand page as well as the row anchor.
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,6),Q_ARG(QVariant,-page()->mapToItem(view,QPointF(0,0)).y()/readerSurfaceForTest(window)->property("zoom").toDouble())));
            const double bookmarkY=qMax(0.0,-page()->mapToItem(view,QPointF(0,0)).y()/readerSurfaceForTest(window)->property("zoom").toDouble());
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"addBookmark"));
            const auto bookmarks=[&]{return workspace.activeReader()->data().value("marks").toMap().value("bookmarks").toList();};
            QTRY_COMPARE_WITH_TIMEOUT(bookmarks().size(),1,10000);QCOMPARE(bookmarks().first().toMap().value("page").toInt(),6);
            QVERIFY(qAbs(bookmarks().first().toMap().value("yPt").toDouble()-bookmarkY)<0.5);
            const auto before=page()->mapToItem(view,QPointF(0,0));
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"jumpFromPreview",Q_ARG(QVariant,2),Q_ARG(QVariant,80.0)));
            QTest::qWait(20);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"goBack"));
            QTRY_VERIFY(page() && qAbs(page()->mapToItem(view,QPointF(0,0)).y()-before.y())<1);
            QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),6);
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"saveReadingPosition"));saved=workspace.viewState(workspace.activeReader());
            savedPoint=page()->mapFromItem(view,QPointF(view->width()/2,180))/readerSurfaceForTest(window)->property("zoom").toDouble();
            QCOMPARE(saved.value("page").toInt(),6);QCOMPARE(saved.value("viewportAnchor").toMap().value("page").toInt(),facing?5:6);
            if(legacy){auto previous=saved;previous.remove("viewportAnchor");previous.remove("documentX");workspace.saveViewState(workspace.activeReader(),previous);}
        }
        {
            WorkspaceController workspace;QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);
            engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
            auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);
            // Force the startup autosave ordering seen on XWayland before the
            // asynchronous layout/position restore has completed.
            connect(workspace.activeReader(),&ReaderController::openFinished,window,[window](bool success){if(success)QMetaObject::invokeMethod(readerSurfaceForTest(window),"saveReadingPosition");});
            workspace.openFile(url);
            QTRY_COMPARE_WITH_TIMEOUT(workspace.activeReader()->pageCount(),9,10000);QTRY_COMPARE_WITH_TIMEOUT(workspace.activeReader()->pendingCommands(),0,10000);
            auto *view=window->findChild<QQuickItem *>("pageList");QVERIFY(view);
            const auto page=[&]{return visualItem(window->contentItem(),"pdfPage6");};
            QTimer::singleShot(2000,window,[window,view,&workspace,saved] {
                auto *target=visualItem(window->contentItem(),"pdfPage6");
                QVariantMap state{{"expected",saved},{"stored",workspace.viewState(workspace.activeReader())},{"page",readerSurfaceForTest(window)->property("currentPage")},{"zoom",readerSurfaceForTest(window)->property("zoom")},{"pendingPosition",readerSurfaceForTest(window)->property("pendingPosition")},{"contentY",view->property("contentY")},{"originY",view->property("originY")},{"pageExists",bool(target)}};
                if(target){state.insert("sceneY",target->mapToItem(view,QPointF(0,0)).y());state.insert("texturesReady",target->property("texturesReady"));}
                qInfo().noquote()<<"lyra-reader-restore-pending:"<<QJsonDocument::fromVariant(state).toJson(QJsonDocument::Compact);
            });
            QTRY_VERIFY_WITH_TIMEOUT(page() && page()->property("texturesReady").toBool(),10000);
            QTRY_COMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),6);QCOMPARE(readerSurfaceForTest(window)->property("zoom").toDouble(),saved.value("zoom").toDouble());
            const double expected=-saved.value("viewportAnchor").toMap().value("y").toDouble()*readerSurfaceForTest(window)->property("zoom").toDouble();
            QTRY_VERIFY(qAbs(page()->mapToItem(view,QPointF(0,0)).y()-expected)<1);
            if(!legacy)QVERIFY(QLineF(savedPoint,page()->mapFromItem(view,QPointF(view->width()/2,180))/readerSurfaceForTest(window)->property("zoom").toDouble()).length()<0.5);
        }
    }

void ReaderChecks::viewportPolishKeepsAnExplicitFacingPage() {
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);
        view.workspace.openFile(QUrl::fromLocalFile(QCoreApplication::applicationDirPath()+"/fixtures/qt-nine-pages.pdf"));
        auto *reader=view.workspace.activeReader();
        QTRY_VERIFY(reader->pageCount()==9 && !reader->loading() && !reader->pendingCommands());
        QVERIFY(settleReaderViewport(window));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setPageLayout",Q_ARG(QVariant,"Facing")));
        QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(settleReaderViewport(window));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"changeZoom",Q_ARG(QVariant,3.6),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));
        QVERIFY(settleReaderViewport(window));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,6),Q_ARG(QVariant,150.)));
        QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),6);
        auto *canvas=visualItem(window->contentItem(),"documentCanvas");QVERIFY(canvas);
        // Reproduce ListView settling a fractional offset to a whole pixel, even
        // when this screen's calibration happens to give an integral offset.
        auto *list=visualItem(window->contentItem(),"pageList");QVERIFY(list);
        const double scale=readerSurfaceForTest(window)->property("zoom").toDouble();
        QVERIFY(settleReaderViewport(window));
        auto *page=visualItem(window->contentItem(),"pdfPage6");QVERIFY(page);
        const double previousY=list->property("contentY").toDouble();
        const double top=previousY+page->mapToItem(list,QPointF()).y();
        const QVariantMap anchor{{"page",6},{"y",(std::floor(previousY)+0.25-top)/scale}};
        QVERIFY(QMetaObject::invokeMethod(canvas,"restoreViewportAnchor",Q_ARG(QVariant,anchor),Q_ARG(QVariant,0)));
        const double fractionalY=list->property("contentY").toDouble();
        QVERIFY(std::abs(fractionalY-std::round(fractionalY))>0.1);
        QVERIFY(list->setProperty("contentY",std::round(fractionalY)));
        QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),6);
        // Width/panel polish can be queued after explicit navigation or a saved
        // right-page restore, without a new reading gesture.
        QVERIFY(QMetaObject::invokeMethod(canvas,"viewportChanged"));
        QVERIFY(QMetaObject::invokeMethod(canvas,"settleViewport"));
        QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),6);
        QVERIFY(settleReaderViewport(window));
        QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),6);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"saveReadingPosition"));
        QCOMPARE(view.workspace.viewState(reader).value("page").toInt(),6);
        QCOMPARE(view.workspace.viewState(reader).value("viewportAnchor").toMap().value("page").toInt(),5);
        QVERIFY(list->setProperty("contentY",list->property("contentY").toDouble()+40));
        QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),5);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,0),Q_ARG(QVariant,0)));
        readerSurfaceForTest(window)->setProperty("currentPage",6);
        QVERIFY(QMetaObject::invokeMethod(canvas,"viewportChanged"));
        QVERIFY(QMetaObject::invokeMethod(canvas,"settleViewport"));
        QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),0);
    }

void ReaderChecks::pageMenusTargetTheirOwnRevisionAndResetRotation() {
    QTest::failOnWarning(QRegularExpression(".*(TypeError:|ReferenceError:|Binding loop|Required property|Unable to assign).*"));
    QTemporaryDir scratch;
    QVERIFY(scratch.isValid());
    const auto path=scratch.filePath("pages.pdf");
    QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",path));
    NativeCorpus::Viewer view;
    auto *window=view.window;
    QVERIFY(window);
    auto *pane=readerSurfaceForTest(window);
    pane->setProperty("reduceMotion",true);
    view.workspace.openFile(QUrl::fromLocalFile(path));
    auto *reader=view.workspace.activeReader();
    QTRY_VERIFY(reader->pageCount()==3 && !reader->pendingCommands());
    QVERIFY(settleReaderViewport(window));
    window->requestActivate();
    QTRY_COMPARE(QGuiApplication::focusWindow(),window);
    const auto item=[&](const QString &name){return visualItem(window->contentItem(),name);};
    auto *menu=window->findChild<QObject *>("pageContextMenu");
    QVERIFY(menu);
    const auto showMenu=[&](const QString &name, bool keyboard) {
        QTRY_VERIFY(item(name) && item(name)->isVisible());
        auto *target=item(name);
        if (keyboard) {
            target->forceActiveFocus(Qt::TabFocusReason);
            QTest::keyClick(window,Qt::Key_Menu);
        } else {
            const auto at=target->mapToScene(target->boundingRect().center()).toPoint();
            QVERIFY(QRect(QPoint(),window->size()).contains(at));
            QTest::mouseClick(window,Qt::RightButton,Qt::NoModifier,at);
        }
        QTRY_VERIFY(menu->property("opened").toBool());
    };
    const auto trigger=[&](const QString &name) {
        QTRY_VERIFY(item(name) && item(name)->isVisible() && item(name)->isEnabled());
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,item(name)->mapToScene(item(name)->boundingRect().center()).toPoint());
        QTRY_VERIFY(!menu->property("visible").toBool());
        QTRY_VERIFY(!reader->pendingCommands() && !pane->property("pageEditBusy").toBool());
    };
    const auto landscape=[&](int page) {
        const auto size=reader->pages().at(page).toMap();
        return size.value("width").toDouble()>size.value("height").toDouble();
    };
    pane->setProperty("overviewVisible",true);
    showMenu("overviewPage0",false);
    QCOMPARE(menu->property("page").toInt(),0);
    trigger("selectContextPage");
    showMenu("overviewPage2",true);
    QCOMPARE(pane->property("selectedPages").toList(),QVariantList{0});
    trigger("selectContextRange");
    QCOMPARE(pane->property("selectedPages").toList(),QVariantList({0,1,2}));
    const auto clickTool=[&](const QString &name) {
        QTRY_VERIFY(item(name) && item(name)->isVisible() && item(name)->isEnabled());
        auto *button=item(name);
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,button->mapToScene(button->boundingRect().center()).toPoint());
    };
    clickTool("overviewRotateRight");
    QTRY_VERIFY(!reader->pendingCommands() && !pane->property("pageEditBusy").toBool()
                && landscape(0) && landscape(1) && landscape(2));
    QTRY_COMPARE(pane->property("selectedPages").toList(),QVariantList({0,1,2}));
    // Rotation also queues viewport restoration and an overview row reflow.
    QVERIFY(settleReaderViewport(window));
    auto *operations=window->findChild<QObject *>("overviewOperations");
    QVERIFY(operations);
    clickTool("overviewMore");
    QTRY_VERIFY(operations->property("opened").toBool());
    QTRY_VERIFY(item("overviewResetRotation") && item("overviewResetRotation")->isVisible()
                && item("overviewResetRotation")->isEnabled());
    QTRY_COMPARE(operations->property("currentIndex").toInt(),0);
    if(qEnvironmentVariableIsSet("LYRA_READER_QT_UI_CAPTURE")) {
        QTest::qWait(80);
        QVERIFY(window->grabWindow().save(qEnvironmentVariable("LYRA_READER_QT_UI_CAPTURE")+"/overview-menu.png"));
    }
    // The highlighted menu index alone does not establish keyboard focus.
    QTRY_VERIFY(item("overviewResetRotation") && item("overviewResetRotation")->hasActiveFocus());
    QTest::keyClick(window,Qt::Key_Return);
    QTRY_VERIFY(!operations->property("visible").toBool());
    QTRY_VERIFY(!reader->pendingCommands() && !landscape(0) && !landscape(1) && !landscape(2));
    QCOMPARE(pane->property("selectedPages").toList(),QVariantList({0,1,2}));
    reader->submit("page_undo");
    QTRY_VERIFY(!reader->pendingCommands() && landscape(0) && landscape(1) && landscape(2));
    reader->submit("page_redo");
    QTRY_VERIFY(!reader->pendingCommands() && !landscape(0) && !landscape(1) && !landscape(2));
    reader->submit("page_discard");
    QTRY_VERIFY(!reader->pendingCommands() && !pane->property("pageEditsPending").toBool());
    for(int i=0;i<3;++i) {
        auto *cell=item("overviewPage"+QString::number(i));QVERIFY(cell);
        auto *paper=cell->findChild<PageItem *>();QVERIFY(paper);
        QTRY_VERIFY(paper->texturesReady());
    }
    showMenu("overviewPage0",false);
    if(qEnvironmentVariableIsSet("LYRA_READER_QT_UI_CAPTURE")) {
        QTest::qWait(80);
        QVERIFY(window->grabWindow().save(qEnvironmentVariable("LYRA_READER_QT_UI_CAPTURE")+"/context.png"));
    }
    trigger("rotateContextPage");
    QTRY_VERIFY(landscape(0) && !landscape(1));
    QCOMPARE(pane->property("selectedPages").toList(),QVariantList{0});
    QVERIFY(QMetaObject::invokeMethod(pane,"movePages",Q_ARG(QVariant,2)));
    QTRY_VERIFY(!reader->pendingCommands() && !landscape(0) && landscape(1) && !landscape(2));
    QVERIFY(QMetaObject::invokeMethod(pane,"showSidebar",Q_ARG(QVariant,"thumbnails")));
    showMenu("thumbnailPaper1",false);
    QCOMPARE(menu->property("page").toInt(),1);
    QVERIFY(item("openPageSeparate") && !item("openPageSeparate")->isEnabled());
    trigger("resetContextRotation");
    QTRY_VERIFY(!landscape(1));
    reader->submit("page_undo");
    QTRY_VERIFY(!reader->pendingCommands() && landscape(1));
    reader->submit("page_discard");
    QTRY_VERIFY(!reader->pendingCommands() && !landscape(1) && !pane->property("pageEditsPending").toBool());
    showMenu("thumbnailPaper0",false);
    view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));
    QTRY_VERIFY(!menu->property("visible").toBool());
    QTRY_COMPARE(view.workspace.activeReader()->pageCount(),1);
    pane->setProperty("overviewVisible",true);
    showMenu("overviewPage0",true);
    QVERIFY(item("deleteContextPage") && !item("deleteContextPage")->isEnabled());
    QVERIFY(item("openPageSeparate") && item("openPageSeparate")->isEnabled());
    QTest::keyClick(window,Qt::Key_Escape);
    QTRY_VERIFY(!menu->property("visible").toBool());
    QTRY_VERIFY(item("overviewPage0")->hasActiveFocus());
}

void ReaderChecks::overviewReflowsMixedPagesAndTargetsInsertionGaps() {
    QTest::failOnWarning(QRegularExpression(".*(TypeError:|ReferenceError:|Binding loop|Required property|Unable to assign).*"));
    QTemporaryDir scratch;
    QVERIFY(scratch.isValid());
    const QString path = scratch.filePath("mixed-overview.pdf");
    {
        QPdfWriter pdf(path);
        pdf.setResolution(72);
        QVERIFY(pdf.setPageSize(QPageSize(QSizeF(240,1200), QPageSize::Point)));
        pdf.setPageMargins(QMarginsF());
        QPainter painter(&pdf);
        QVERIFY(painter.isActive());
        painter.fillRect(0, 0, 240, 1200, Qt::darkCyan);
        for (int index = 1; index < 7; ++index) {
            QVERIFY(pdf.setPageSize(QPageSize(QSizeF(480,240), QPageSize::Point)));
            QVERIFY(pdf.newPage());
            painter.drawText(40, 40, QString::number(index + 1));
        }
        QVERIFY(painter.end());
    }
    NativeCorpus::Viewer view;
    auto *window = view.window;
    QVERIFY(window);
    auto *pane = readerSurfaceForTest(window);
    window->resize(768, 680);
    view.workspace.openFile(QUrl::fromLocalFile(path));
    auto *reader = view.workspace.activeReader();
    QTRY_VERIFY(reader->pageCount() == 7 && !reader->pendingCommands());
    QVERIFY(settleReaderViewport(window));
    window->requestActivate();
    QTRY_VERIFY(window->isActive());
    pane->setProperty("overviewVisible", true);
    auto *grid = visualItem(window->contentItem(), "pageOverview");
    QVERIFY(grid);
    const auto cell = [&](int page) { return visualItem(grid, "overviewPage" + QString::number(page)); };
    QTRY_COMPARE(grid->property("columns").toInt(), 3);
    QTRY_VERIFY(cell(0) && cell(1));
    const auto paper = [&](int page) { return cell(page)->findChild<PageItem *>(); };
    QVERIFY(paper(0) && paper(1));
    QTRY_COMPARE(paper(0)->width(), 178.);
    QCOMPARE(paper(0)->height(), 898.);
    QCOMPARE(paper(1)->height(), 88.);
    QTRY_VERIFY(paper(0)->texturesReady());
    const auto center = [&](int page) {
        auto *item = cell(page);
        return item->mapToItem(grid, item->boundingRect().center());
    };
    QTRY_VERIFY(qAbs(center(1).y() - center(0).y()) < 1.);
    const auto gap = [&](QPointF point) {
        QVariant result;
        if (!QMetaObject::invokeMethod(grid, "insertionGap", Q_RETURN_ARG(QVariant, result),
                                       Q_ARG(QVariant, point))) return -2;
        return result.toInt();
    };
    QTRY_VERIFY(center(1).y() > 0 && center(1).y() < grid->height());
    QCOMPARE(gap(center(1) - QPointF(10, 0)), 1);
    QCOMPARE(gap(center(1) + QPointF(10, 0)), 2);
    QCOMPARE(gap(QPointF(-1, 10)), -1);
    if (qEnvironmentVariableIsSet("LYRA_READER_QT_UI_CAPTURE"))
        QVERIFY(window->grabWindow().save(qEnvironmentVariable("LYRA_READER_QT_UI_CAPTURE") + "/overview-long.png"));
    const auto dragFrom = grid->mapToScene(center(0)).toPoint();
    const auto dragTo = grid->mapToScene(center(1) + QPointF(36, 0)).toPoint();
    const auto drag = [&](QPoint release) {
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, dragFrom);
        for (int step = 1; step <= 8; ++step)
            QTest::mouseMove(window, dragFrom + (dragTo - dragFrom) * step / 8, 12);
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, release);
    };
    drag(QPoint(dragTo.x(), 5));
    QVERIFY(!pane->property("pageEditBusy").toBool());
    QVERIFY(!pane->property("pageEditsPending").toBool());
    drag(dragTo);
    const auto isTall = [&](int page) {
        const auto size = reader->pages().at(page).toMap();
        return size.value("height").toDouble() > size.value("width").toDouble();
    };
    QTRY_VERIFY(!reader->pendingCommands() && isTall(1) && !isTall(0));
    reader->submit("page_undo");
    QTRY_VERIFY(!reader->pendingCommands() && isTall(0) && !isTall(1));
    QTRY_VERIFY(cell(0) && cell(1) && paper(0) && paper(0)->height() == 898.);
    cell(1)->forceActiveFocus();
    QTest::keyClick(window, Qt::Key_Down);
    QTRY_VERIFY(cell(4) && cell(4)->hasActiveFocus());
    QTRY_VERIFY(center(4).y() >= 0 && center(4).y() < grid->height());
    QTest::keyClick(window, Qt::Key_Space);
    QTRY_COMPARE(pane->property("selectedPages").toList(), QVariantList{4});
    window->resize(660, 680);
    QTRY_COMPARE(grid->property("columns").toInt(), 2);
    QTRY_VERIFY(cell(4) && cell(4)->hasActiveFocus() && cell(6));
    QTRY_VERIFY(center(6).y() < grid->height() && center(6).y() > center(4).y());
    QCOMPARE(gap(center(6) - QPointF(0, 10)), 6);
    QCOMPARE(gap(center(6) + QPointF(0, 10)), 7);
    QTest::keyClick(window, Qt::Key_Up);
    QTRY_VERIFY(cell(2) && cell(2)->hasActiveFocus());
    QTest::keyClick(window, Qt::Key_Return);
    QTRY_VERIFY(!pane->property("overviewVisible").toBool());
    QTRY_COMPARE(pane->property("currentPage").toInt(), 2);
}

void ReaderChecks::pageOverviewSupportsAccessibleSelectionAndKeyboardReading() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto file=scratch.path()+"/overview.pdf";QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",file));
        WorkspaceController workspace;QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);
        engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);workspace.openFile(QUrl::fromLocalFile(file));
        QTRY_COMPARE_WITH_TIMEOUT(workspace.activeReader()->pageCount(),3,10000);QTRY_COMPARE_WITH_TIMEOUT(workspace.activeReader()->pendingCommands(),0,10000);
        QTRY_VERIFY_WITH_TIMEOUT(visualItem(window->contentItem(),"pdfPage0") && visualItem(window->contentItem(),"pdfPage0")->property("texturesReady").toBool(),10000);
        auto *pane=readerSurfaceForTest(window);
        window->resize(1100,740);
        window->requestActivate();
        QTRY_VERIFY(window->isActive());
        pane->setProperty("overviewVisible",true);
        QTRY_VERIFY(visualItem(window->contentItem(),"overviewPage2"));
        auto *tools=visualItem(window->contentItem(),"overviewToolRow");
        auto *side=visualItem(window->contentItem(),"sidebarToggle");
        auto *zoom=visualItem(window->contentItem(),"zoomMenuButton");
        auto *left=visualItem(window->contentItem(),"overviewRotateLeft");
        QVERIFY(tools && side && zoom && left);
        QTRY_COMPARE(tools->parentItem()->parentItem()->height(),46);
        QTRY_COMPARE(tools->width(),pane->property("width").toDouble());
        QVERIFY(!side->property("selected").toBool() && !zoom->isEnabled());
        QVERIFY(!left->isEnabled());
        auto *third=visualItem(window->contentItem(),"overviewPage2");auto *first=visualItem(window->contentItem(),"overviewPage0");QVERIFY(third && first);
        auto *interface=QAccessible::queryAccessibleInterface(third);QVERIFY(interface);QCOMPARE(interface->role(),QAccessible::ListItem);QCOMPARE(interface->text(QAccessible::Name),QString("Overview page 3"));QVERIFY(interface->state().selectable);
        auto *action=interface->actionInterface();QVERIFY(action);QVERIFY(action->actionNames().contains(QAccessibleActionInterface::pressAction()));action->doAction(QAccessibleActionInterface::pressAction());
        QTRY_COMPARE(readerSurfaceForTest(window)->property("selectedPages").toList(),QVariantList({2}));QVERIFY(interface->state().selected);
        auto *highlight=visualItem(window->contentItem(),"overviewHighlight2");
        QVERIFY(highlight);
        QTRY_VERIFY(left->isEnabled());
        QVERIFY(highlight->width()<=188.01 && highlight->width()<third->width());
        QVERIFY(highlight->property("chosen").toBool());
        if (qEnvironmentVariableIsSet("LYRA_READER_QT_UI_CAPTURE")) {
            QTest::mouseMove(window,QPoint(window->width()*3/4,window->height()*3/4));
            QVERIFY(settleRasterWork(workspace.activeReader()));
            QTest::qWait(100);
            QVERIFY(window->grabWindow().save(qEnvironmentVariable("LYRA_READER_QT_UI_CAPTURE")+"/overview.png"));
        }
        auto *more=visualItem(window->contentItem(),"overviewMore");
        auto *operations=window->findChild<QObject *>("overviewOperations");
        QVERIFY(more && operations);
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,more->mapToScene(more->boundingRect().center()).toPoint());
        QTRY_VERIFY(operations->property("visible").toBool());
        QVERIFY(!pane->property("documentKeysEnabled").toBool());
        QTest::keyClick(window,Qt::Key_Escape);
        QTRY_VERIFY(!operations->property("visible").toBool());
        QVERIFY(pane->property("overviewVisible").toBool());
        QCOMPARE(pane->property("selectedPages").toList(),QVariantList{2});
        auto *canvas=window->findChild<QQuickItem *>("pageList");QVERIFY(canvas);
        canvas->setProperty("contentY",workspace.activeReader()->pages().at(1).toMap().value("top").toDouble()*readerSurfaceForTest(window)->property("zoom").toDouble());QTest::qWait(50);
        QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),2); // Hidden canvas reflow must not change the overview's keyboard target.
        third->forceActiveFocus();QTest::keyClick(window,Qt::Key_Space,Qt::ControlModifier);QCOMPARE(readerSurfaceForTest(window)->property("selectedPages").toList(),QVariantList{});
        first->forceActiveFocus();QTest::keyClick(window,Qt::Key_Space,Qt::ShiftModifier);QCOMPARE(readerSurfaceForTest(window)->property("selectedPages").toList(),QVariantList({0,1,2}));
        QTest::keyClick(window,Qt::Key_Space);QCOMPARE(readerSurfaceForTest(window)->property("selectedPages").toList(),QVariantList({0}));
        QTest::keyClick(window,Qt::Key_Right);QTRY_VERIFY(visualItem(window->contentItem(),"overviewPage1")->hasActiveFocus());
        QTest::keyClick(window,Qt::Key_Return);QTRY_VERIFY(!readerSurfaceForTest(window)->property("overviewVisible").toBool());QTRY_COMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),1);
        pane->setProperty("overviewVisible",true);
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,side->mapToScene(side->boundingRect().center()).toPoint());
        QTRY_VERIFY(!pane->property("overviewVisible").toBool());
        QVERIFY(pane->property("sidebarVisible").toBool() && zoom->isEnabled());
    }

void ReaderChecks::homeUsesCachedCoversAndMacLayout_data() {
        QTest::addColumn<QSize>("viewport");QTest::addColumn<bool>("dark");
        QTest::newRow("wide-light")<<QSize(1200,820)<<false;
        QTest::newRow("narrow-dark")<<QSize(700,600)<<true;
        QTest::newRow("compact-light")<<QSize(640,440)<<false;
    }

void ReaderChecks::homeUsesCachedCoversAndMacLayout() {
        QFETCH(QSize,viewport);QFETCH(bool,dark);
        QTest::failOnWarning(QRegularExpression(".*(TypeError:|ReferenceError:|Binding loop|Required property).*"));
        QTemporaryDir scratch;QVERIFY(scratch.isValid());QSettings settings;
        const auto previous=settings.value("reader/recentDocuments");
        const auto restore=qScopeGuard([&]{settings.setValue("reader/recentDocuments",previous);});
        QImage image(280,376,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::white);
        {QPainter p(&image);p.setPen(Qt::black);p.setFont(QFont("Sans Serif",12));p.drawText(18,35,"Public synthetic cover");for(int i=0;i<24;++i)p.drawLine(18,60+i*10,250,60+i*10);}
        QVariantList entries;
        for(int i=0;i<8;++i) {
            const auto id=QString::fromLatin1(QCryptographicHash::hash(QByteArray::number(i),QCryptographicHash::Sha256).toHex());
            QString error;const auto key=RecentCoverCache::write(id,image,&error);QVERIFY2(!key.isEmpty(),qPrintable(error));
            entries.append(QVariantMap{{"url",QUrl::fromLocalFile(scratch.filePath(QString("Synthetic & paper %1.pdf").arg(i))).toString()},
                {"title",QString("Synthetic & paper %1.pdf").arg(i)},{"documentId",id},{"coverKey",key},
                {"openedAt",i ? QString{} : QString("2024-01-02T03:04:05.000Z")}});
        }
        settings.setValue("reader/recentDocuments",entries);
        NativeCorpus::Viewer view;QVERIFY(view.window);auto *window=view.window;
        readerSurfaceForTest(window)->setProperty("appearance",dark?"dark":"light");readerSurfaceForTest(window)->setProperty("paperAppearance","original");
        window->setMaximumSize(viewport);window->resize(viewport);QTRY_COMPARE(window->size(),viewport);
        auto *home=visualItem(window->contentItem(),"welcomeView"),*grid=visualItem(window->contentItem(),"recentDocuments"),*hero=visualItem(window->contentItem(),"welcomeDropPanel");QVERIFY(home && grid && hero);
        QTRY_COMPARE(grid->property("count").toInt(),5);QVERIFY(hero->isVisible());
        QCOMPARE(view.workspace.recentDocuments().size(),8);QVERIFY(!view.workspace.recentDocuments()[0].toMap().value("openedDate").toString().isEmpty());
        QVERIFY(view.workspace.recentDocuments()[1].toMap().value("openedDate").toString().isEmpty());
        QCOMPARE(visualItem(window->contentItem(),"tabStrip")->property("count").toInt(),0);
        QCOMPARE(visualItem(window->contentItem(),"zoomMenuButton")->property("text").toString(),QString("100% ▾"));
        QQuickItem *cover=nullptr;QTRY_VERIFY((cover=visualItem(window->contentItem(),"recentDocumentCover0")));QTRY_COMPARE(cover->property("status").toInt(),1);
        QCOMPARE(view.workspace.activeReader()->completedRasters(),quint64(0));QCOMPARE(view.workspace.activeReader()->pageCount(),0);
        auto *open=visualItem(window->contentItem(),"welcomeOpen");QVERIFY(open);QCOMPARE(open->property("text").toString(),QString("Open Files…"));
        auto *header=grid->property("headerItem").value<QQuickItem *>();QVERIFY(header);
        qInfo()<<"Home viewport extents"<<grid->property("originY")<<grid->property("contentHeight")<<grid->height()<<header->y()<<header->height()<<grid->property("contentY");
        auto *palette=readerSurfaceForTest(window)->property("colors").value<QObject *>();QVERIFY(palette);
        QCOMPARE(palette->property("accentFg").value<QColor>(),QColor(dark?"#2D2417":"#FFFFFF"));
        const auto foreground=palette->property("accentFg").value<QColor>();int foregroundPixels=0;
        const auto foregroundReady=[&] {
            const auto capture=window->grabWindow();if(capture.isNull())return false;
            const auto region=open->mapRectToScene(open->boundingRect());const auto ratio=double(capture.width())/window->width();foregroundPixels=0;
            for(int y=qMax(0,qFloor(region.top()*ratio));y<qMin(capture.height(),qCeil(region.bottom()*ratio));++y)
                for(int x=qMax(0,qFloor(region.left()*ratio));x<qMin(capture.width(),qCeil(region.right()*ratio));++x) {
                    const auto p=capture.pixelColor(x,y);if(qAbs(p.red()-foreground.red())<10 && qAbs(p.green()-foreground.green())<10 && qAbs(p.blue()-foreground.blue())<10)++foregroundPixels;
                }
            return foregroundPixels>10;
        };
        QTRY_VERIFY2(foregroundReady(),qPrintable(QString("Action ink %1, viewport offset %2, current card %3, button y %4")
            .arg(foregroundPixels).arg(grid->property("contentY").toDouble()).arg(grid->property("currentIndex").toInt()).arg(open->mapToScene(QPointF()).y())));
        auto *recentMenu=window->findChild<QObject *>("recentContextMenu");
        auto *firstCard=visualItem(window->contentItem(),"recentDocument0");
        QVERIFY(firstCard && recentMenu);
        firstCard->forceActiveFocus(Qt::TabFocusReason);
        QTest::keyClick(window,Qt::Key_F10,Qt::ShiftModifier);
        QTRY_VERIFY(recentMenu->property("opened").toBool());
        QTest::keyClick(window,Qt::Key_Down);
        QTRY_COMPARE(recentMenu->property("currentIndex").toInt(),2);
        QTest::keyClick(window,Qt::Key_Escape);
        QTRY_VERIFY(firstCard->hasActiveFocus());
        const auto evidence=qEnvironmentVariable("LYRA_READER_HOME_EVIDENCE");
        if(!evidence.isEmpty()){QTest::qWait(50);QVERIFY(window->grabWindow().save(evidence+"-"+QString::fromLatin1(QTest::currentDataTag())+".png"));}
        auto *all=visualItem(window->contentItem(),"viewAllRecentDocuments");QVERIFY(all);QVERIFY(QMetaObject::invokeMethod(all,"clicked"));
        QTRY_COMPARE(grid->property("count").toInt(),8);QTRY_VERIFY(!hero->isVisible());
        auto *back=visualItem(window->contentItem(),"recentDocumentsBack");QVERIFY(back);QTRY_VERIFY(back->hasActiveFocus());
        QVERIFY(QMetaObject::invokeMethod(home,"focusCard",Q_ARG(QVariant,7)));
        QTRY_COMPARE(grid->property("currentIndex").toInt(),7);
        auto *last=visualItem(window->contentItem(),"recentDocument7");QVERIFY(last);QTRY_VERIFY(last->hasActiveFocus());
        QTRY_VERIFY(last->mapRectToItem(grid,last->boundingRect()).top()>=-1 && last->mapRectToItem(grid,last->boundingRect()).bottom()<=grid->height()+1);
        QTest::keyClick(window,Qt::Key_Home);QTRY_COMPARE(grid->property("currentIndex").toInt(),0);
        QVERIFY(QMetaObject::invokeMethod(back,"clicked"));QTRY_COMPARE(grid->property("count").toInt(),5);QTRY_VERIFY(hero->isVisible());
        auto *clear=visualItem(window->contentItem(),"clearRecentDocuments");QVERIFY(clear);QVERIFY(QMetaObject::invokeMethod(clear,"clicked"));
        QTRY_COMPARE(grid->property("count").toInt(),0);QVERIFY(view.workspace.recentDocuments().isEmpty());
    }

void ReaderChecks::recentCoversReuseCompletedRastersWithoutReopeningSources() {
        // A reader restored to a later page has never requested the first page.
        // A cover still uses the immutable source after its original URL is moved.
        {
            QTemporaryDir late;QVERIFY(late.isValid());const auto path=late.filePath("late-page-cover.pdf");
            QVERIFY(QFile::copy(QCoreApplication::applicationDirPath()+"/fixtures/qt-nine-pages.pdf",path));
            WorkspaceController workspace;workspace.clearRecentDocuments();workspace.openFile(QUrl::fromLocalFile(path));auto *reader=workspace.activeReader();
            QTRY_VERIFY(reader->pageCount()==9 && !reader->loading() && !reader->pendingCommands());
            QVERIFY(QFile::rename(path,path+".moved"));reader->requestPage(7,.3,true);
            QTRY_COMPARE(reader->pendingRasters(),0);QCOMPARE(reader->completedRasters(),qulonglong(1));
            QVERIFY(reader->cachedPage(0,.3,true).isNull());QVERIFY(reader->cachedBackdrop(0).isNull());
            QTRY_VERIFY_WITH_TIMEOUT(!workspace.recentDocuments().first().toMap().value("coverKey").toString().isEmpty(),10000);
            QString error;const auto cover=RecentCoverCache::read(workspace.recentDocuments().first().toMap().value("coverKey").toString(),&error);
            QVERIFY2(!cover.isNull(),qPrintable(error));QVERIFY(cover.width()<=280 && cover.height()<=376);
            int ink=0;for(int y=0;y<cover.height();++y)for(int x=0;x<cover.width();++x)if(cover.pixelColor(x,y).lightness()<160)++ink;
            QVERIFY2(ink>20,"The fallback cover must contain real page ink");QVERIFY(!QFileInfo::exists(path));
            workspace.clearRecentDocuments();
        }
        {
            QTemporaryDir burst;QVERIFY(burst.isValid());QList<std::shared_ptr<WorkspaceController>> readers;
            WorkspaceController observer;observer.clearRecentDocuments();
            for(int i=0;i<8;++i) {
                const auto path=burst.filePath(QString("cover-%1.pdf").arg(i));QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
                auto workspace=std::make_shared<WorkspaceController>();workspace->openFile(QUrl::fromLocalFile(path));readers.append(std::move(workspace));
            }
            QTRY_COMPARE_WITH_TIMEOUT(observer.recentDocuments().size(),8,10000);
            const auto complete=[&] {for(const auto &entry:observer.recentDocuments())if(entry.toMap().value("coverKey").toString().isEmpty())return false;return true;};
            QTRY_VERIFY_WITH_TIMEOUT(complete(),10000);
            for(const auto &workspace:readers)QCOMPARE(workspace->activeReader()->completedRasters(),qulonglong(0));
            observer.clearRecentDocuments();QCoreApplication::processEvents();QVERIFY(observer.recentDocuments().isEmpty());
        }
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("recent-cover.pdf");
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        WorkspaceController workspace;workspace.clearRecentDocuments();workspace.openFile(QUrl::fromLocalFile(path));auto *reader=workspace.activeReader();
        QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());
        QVERIFY(RecentCoverCache::validDocumentId(reader->data().value("document_id").toString()));
        reader->requestPage(0,.3,true);QTRY_COMPARE(reader->pendingRasters(),0);
        QTRY_VERIFY(!workspace.recentDocuments().first().toMap().value("coverKey").toString().isEmpty());
        const auto entry=workspace.recentDocuments().first().toMap();const auto count=reader->completedRasters();
        QString error;const auto pixels=RecentCoverCache::read(entry.value("coverKey").toString(),&error);QVERIFY2(!pixels.isNull(),qPrintable(error));
        QVERIFY(pixels.width()<=280 && pixels.height()<=376);QVERIFY(QFile::rename(path,path+".moved"));
        NativeCorpus::Viewer home;QVERIFY(home.window);QTRY_COMPARE(home.workspace.recentDocuments().size(),1);
        QQuickItem *cover=nullptr;QTRY_VERIFY((cover=visualItem(home.window->contentItem(),"recentDocumentCover0")));QTRY_COMPARE(cover->property("status").toInt(),1);
        QCOMPARE(reader->completedRasters(),count);QCOMPARE(home.workspace.activeReader()->pageCount(),0);QVERIFY(!QFileInfo::exists(path));
        auto *card=visualItem(home.window->contentItem(),"recentDocument0");QVERIFY(card);card->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(card->hasActiveFocus());
        QVERIFY(QFile::rename(path+".moved",path));
        QFile original(path);QVERIFY(original.open(QIODevice::ReadOnly));const auto bytes=original.readAll();original.close();
        const auto generation=reader->documentGeneration();
        reader->submit("page_stage",{{"operation",QVariantMap{{"Rotate",QVariantMap{{"pages",QVariantList{0}},{"quarter_turns",1}}}}}});
        QTRY_VERIFY(reader->documentGeneration()!=generation && !reader->pendingCommands());QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));
        reader->requestPage(0,.3,true);QTRY_COMPARE(reader->pendingRasters(),0);
        QTRY_VERIFY(workspace.recentDocuments().first().toMap().value("coverKey")!=entry.value("coverKey"));
        QCOMPARE(visualItem(home.window->contentItem(),"recentDocument0"),card);QVERIFY(card->hasActiveFocus());
        QVERIFY(original.open(QIODevice::ReadOnly));QCOMPARE(original.readAll(),bytes);original.close();
        reader->submit("document_discard",{});QTRY_COMPARE(reader->pendingCommands(),0);
        workspace.clearRecentDocuments();QTRY_VERIFY(home.workspace.recentDocuments().isEmpty());QVERIFY(QFileInfo::exists(path));
    }

void ReaderChecks::recentCoverCacheRejectsTraversalChangedBytesAndOversizedHeaders() {
        const auto id=QString(64,'a');QImage image(140,188,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::white);
        QString error;const auto key=RecentCoverCache::write(id,image,&error);QVERIFY2(!key.isEmpty(),qPrintable(error));
        QVERIFY(!RecentCoverCache::read(key,&error).isNull());QVERIFY(RecentCoverCache::read("../"+key,&error).isNull());
        const auto folder=QStandardPaths::writableLocation(QStandardPaths::CacheLocation)+"/RecentCovers/";
        QFile file(folder+key+".png");QVERIFY(file.open(QIODevice::Append));QCOMPARE(file.write("changed"),qint64(7));file.close();
        QVERIFY(RecentCoverCache::read(key,&error).isNull());QVERIFY(error.contains("changed"));
        QImage wide(281,1,QImage::Format_ARGB32_Premultiplied);wide.fill(Qt::white);QByteArray encoded;QBuffer output(&encoded);QVERIFY(output.open(QIODevice::WriteOnly));QVERIFY(wide.save(&output,"PNG"));
        const auto badKey=id+"-"+QString::fromLatin1(QCryptographicHash::hash(encoded,QCryptographicHash::Sha256).toHex());
        QFile malformed(folder+badKey+".png");QVERIFY(malformed.open(QIODevice::WriteOnly));QCOMPARE(malformed.write(encoded),qint64(encoded.size()));malformed.close();
        QVERIFY(RecentCoverCache::read(badKey,&error).isNull());QVERIFY(error.contains("dimensions"));
    }

void ReaderChecks::recentDocumentsAndNarrowWindowRemainKeyboardReachable() {
        WorkspaceController workspace;workspace.clearRecentDocuments();
        workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/multipage.pdf"));
        QTRY_COMPARE_WITH_TIMEOUT(workspace.activeReader()->pageCount(),3,10000);
        QTRY_COMPARE(workspace.recentDocuments().size(),1);
        auto *original=workspace.activeReader();workspace.newTab();
        QQmlApplicationEngine engine;engine.addImageProvider("lyrapreview",new NativeImageProvider);
        engine.rootContext()->setContextProperty("workspace",&workspace);engine.rootContext()->setContextProperty("reader",workspace.activeReader());
        engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto *window=qobject_cast<QQuickWindow *>(engine.rootObjects().first());QVERIFY(window);if(QGuiApplication::platformName()!="offscreen")window->setMaximumSize(QSize(640,440));window->resize(640,440);
        QTRY_VERIFY_WITH_TIMEOUT(window->width()<=640 && window->height()<=440,5000);
        auto *recent=window->findChild<QQuickItem *>("recentDocuments");QVERIFY(recent);
        QTRY_COMPARE(recent->property("count").toInt(),1);
        QTRY_VERIFY(visualItem(window->contentItem(),"recentDocument0"));
        auto *row=visualItem(window->contentItem(),"recentDocument0");QVERIFY(row);QTest::qWait(150);
        QVERIFY(row->isVisible());row->forceActiveFocus(Qt::TabFocusReason);
        auto *recentInterface=QAccessible::queryAccessibleInterface(row);QVERIFY(recentInterface);QVERIFY(recentInterface->actionInterface());QVERIFY(recentInterface->actionInterface()->actionNames().contains(QAccessibleActionInterface::pressAction()));
        QTRY_VERIFY(row->mapToScene(QPointF(0,row->height())).y()<=window->height());
        row->forceActiveFocus();QTest::keyClick(window,Qt::Key_Space);
        QTRY_COMPARE(workspace.activeReader(),original);QCOMPARE(workspace.tabs().size(),2);
        QTRY_COMPARE_WITH_TIMEOUT(original->pendingCommands(),0,10000);
        auto *more=window->findChild<QQuickItem *>("moreCommands");auto *search=window->findChild<QQuickItem *>("searchButton");
        auto *sidebar=window->findChild<QQuickItem *>("readerSidebar");auto *area=window->findChild<QQuickItem *>("readingArea");
        QVERIFY(more && search && sidebar && area);QTRY_VERIFY(search->isVisible());QTest::qWait(150);
        const auto moreBounds=more->mapRectToScene(QRectF(0,0,more->width(),more->height()));
        const auto searchBounds=search->mapRectToScene(QRectF(0,0,search->width(),search->height()));
        QVERIFY(moreBounds.right()<=searchBounds.left());QVERIFY(searchBounds.right()<=window->width());
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,moreBounds.center().toPoint());
        auto *menu=window->findChild<QObject *>("moreCommandsMenu");QVERIFY(menu);QTRY_VERIFY(menu->property("visible").toBool());
        QTest::keyClick(window,Qt::Key_Escape);QTRY_VERIFY(!menu->property("visible").toBool());
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,searchBounds.center().toPoint());QTRY_VERIFY(readerSurfaceForTest(window)->property("searchVisible").toBool());auto *query=visualItem(window->contentItem(),"panelSearchField");QVERIFY(query);QTRY_VERIFY(query->hasActiveFocus());
        readerSurfaceForTest(window)->setProperty("sidebarVisible",true);
        QTRY_VERIFY(!sidebar->isVisible());QTRY_VERIFY(area->width()>350);
        readerSurfaceForTest(window)->setProperty("searchVisible",false);QTRY_VERIFY(sidebar->isVisible());
        workspace.selectTab(1);QTRY_VERIFY(recent->isVisible());
        auto *clear=window->findChild<QQuickItem *>("clearRecentDocuments");QVERIFY(clear);clear->forceActiveFocus();QTest::keyClick(window,Qt::Key_Space);
        QTRY_VERIFY(workspace.recentDocuments().isEmpty());QTRY_COMPARE(recent->property("count").toInt(),0);
        const auto snapshots=qEnvironmentVariable("LYRA_READER_CHECK_SNAPSHOTS");
        if(!snapshots.isEmpty())QVERIFY(window->grabWindow().save(snapshots+"/lyrareader-welcome-narrow.png"));
    }

namespace {
// This fixture is 595 x 842 pt. At 2.5 pixels/pt an untiled page still fits
// the reader's full-page tier. A 149% view on a 2x display uses visible
// tiles instead (see exactTilesPreserveLcdInkAtFractionalScenePlacement).
double untiledFixtureZoom(const QQuickWindow &window) {
    return qMin(1.49, 2.5 / window.effectiveDevicePixelRatio());
}
}

void ReaderChecks::settledPageRasterCoversItsScreenPixels_data() {
        QTest::addColumn<bool>("embedded");
        QTest::newRow("main-untiled") << false;
        QTest::newRow("thumbnail-132-pixels") << true;
    }

void ReaderChecks::settledPageRasterCoversItsScreenPixels() {
        QFETCH(bool,embedded);
        const auto evidencePdf=qEnvironmentVariable("LYRA_READER_RASTER_EVIDENCE_PDF");
        const auto input=evidencePdf.isEmpty()?root+"/tests/fixtures/text-page.pdf":evidencePdf;
        QFile file(input);QVERIFY(file.open(QIODevice::ReadOnly));const auto originalHash=QCryptographicHash::hash(file.readAll(),QCryptographicHash::Sha256);file.close();
        ReaderController reader;reader.openFile(QUrl::fromLocalFile(input));
        QTRY_VERIFY(reader.pageCount()>0);QTRY_COMPARE(reader.pendingCommands(),0);
        const auto size=reader.pages().first().toMap();
        const double w=size.value("width").toDouble(),h=size.value("height").toDouble();
        QQuickWindow window;window.setColor(Qt::white);window.resize(evidencePdf.isEmpty()?1100:1700,evidencePdf.isEmpty()?900:1350);
        const double mainZoom = evidencePdf.isEmpty() ? untiledFixtureZoom(window)
            : 1372.0/(w*window.effectiveDevicePixelRatio());
        const double scale = embedded ? 132.0/w : mainZoom;
        PageItem page;page.setParentItem(window.contentItem());page.setController(&reader);
        page.setPageIndex(0);page.setRasterScale(scale);page.setEmbeddedAnnotations(embedded);
        page.setSize(QSizeF(w*scale,h*scale));window.show();
        QTRY_VERIFY_WITH_TIMEOUT(page.refined() && page.texturesReady(),10000);
        const auto required=scale*window.effectiveDevicePixelRatio();
        const auto image=reader.cachedPage(0,required,embedded,page.screenText());
        QVERIFY2(!image.isNull(),"A settled raster must cover the requested screen scale, including fractional zoom and DPR");
        qInfo()<<"screen raster coverage"<<embedded<<"requested"<<required
               <<"pixels"<<image.size()<<"target"<<QSizeF(w*required,h*required);
        QVERIFY(image.width()>=std::ceil(w*required));
        QVERIFY(image.height()>=std::ceil(h*required));
        const auto snapshot=qEnvironmentVariable("LYRA_READER_RASTER_EVIDENCE");
        if(!snapshot.isEmpty()) {
            const auto name=snapshot+(embedded?"-thumbnail":"-main");
            QVERIFY(image.save(name+"-source.png"));
            QTest::qWait(100);QVERIFY(window.grabWindow().save(name+"-scene.png"));
        }
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(QCryptographicHash::hash(file.readAll(),QCryptographicHash::Sha256),originalHash);
    }

void ReaderChecks::screenTextRasterKeepsIndependentOpaqueAndCropContracts() {
        ReaderController reader;reader.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));
        QTRY_VERIFY(reader.pageCount()==1 && !reader.loading() && !reader.pendingCommands());
        const auto info=reader.pages().first().toMap();const double w=info.value("width").toDouble(),h=info.value("height").toDouble();
        QQuickWindow window;window.resize(1100,900);
        PageItem page;page.setParentItem(window.contentItem());page.setController(&reader);page.setPageIndex(0);
        const double scale=untiledFixtureZoom(window),density=scale*window.effectiveDevicePixelRatio();
        page.setRasterScale(scale);page.setSize(QSizeF(w*scale,h*scale));window.show();
        QTRY_VERIFY_WITH_TIMEOUT(page.refined() && page.texturesReady(),10000);QVERIFY(page.screenText());
        const auto display=reader.cachedPage(0,density,false,true);QVERIFY(!display.isNull());
        QString error;const QRectF region(0,0,w,h);
        const auto gray=reader.renderSource()->crop(0,region,density,false,false,&error);
        const auto lcd=reader.renderSource()->crop(0,region,density,false,false,&error,nullptr,true);
        QVERIFY2(error.isEmpty(),qPrintable(error));QCOMPARE(display,lcd);QCOMPARE(display.size(),gray.size());
        QCOMPARE(display.size(), QSize(qCeil(w*density),qCeil(h*density)));
        // The same physical request as the tiled case must not be mislabeled
        // as LCD coverage if the single-image Rust crop hits the byte cap.
        constexpr double dense = 1.49 * 2;
        double actual = 0;
        const auto reduced = reader.renderSource()->crop(0,region,dense,false,false,&error,&actual,true);
        QVERIFY2(!reduced.isNull(),qPrintable(error));
        QVERIFY(actual>0 && actual<dense);
        const auto reducedGray = reader.renderSource()->crop(0,region,dense,false,false,&error);
        QVERIFY2(!reducedGray.isNull(),qPrintable(error));
        QCOMPARE(reduced,reducedGray);
        int subpixels=0;
        for(int y=0;y<gray.height();++y)for(int x=0;x<gray.width();++x) {
            const auto g=gray.pixelColor(x,y),d=display.pixelColor(x,y);
            QCOMPARE(d.alpha(),255);
            if(g.red()==g.green() && g.green()==g.blue() &&
               std::max({d.red(),d.green(),d.blue()})-std::min({d.red(),d.green(),d.blue()})>8)++subpixels;
        }
        QVERIFY2(subpixels>100,"Screen text fell back to grayscale alpha coverage");
        QVERIFY(reader.cachedPage(0,density).isNull());
        QVERIFY(settleRasterWork(&reader));const auto completed=reader.completedRasters();
        for(const auto &appearance:{"warm","night","nightWhite","original"}) {
            page.setPaperAppearance(appearance);QTest::qWait(80);
            QVERIFY(page.screenText());QVERIFY(page.refined() && page.texturesReady());
            QCOMPARE(reader.completedRasters(),completed);
            QCOMPARE(reader.cachedPage(0,density,false,true),display);
            QVERIFY(reader.cachedPage(0,density).isNull());
        }
        // A raw/print consumer can coexist at the same density without borrowing LCD pixels.
        reader.requestPage(0,density);
        QTRY_VERIFY_WITH_TIMEOUT(!reader.cachedPage(0,density).isNull(),10000);
        QCOMPARE(reader.cachedPage(0,density),gray);
        QCOMPARE(reader.cachedPage(0,density,false,true),display);
        const auto transparent=reader.renderSource()->crop(0,region,density,false,true,&error);
        QVERIFY(!transparent.isNull());QVERIFY(transparent.pixelColor(0,0).alpha()==0);
        error.clear();QVERIFY(reader.renderSource()->crop(0,region,density,false,true,&error,nullptr,true).isNull());
        QVERIFY(error.contains("opaque"));
    }

void ReaderChecks::readerScenePreservesScreenTextAtFractionalPlacement_data() {
        QTest::addColumn<double>("physicalWidth");
        QTest::newRow("chrome-size")<<816.;
        QTest::newRow("reader-size")<<922.;
        QTest::newRow("fractional-size")<<917.375;
    }

void ReaderChecks::readerScenePreservesScreenTextAtFractionalPlacement() {
        QFETCH(double,physicalWidth);
        const auto external=qEnvironmentVariable("LYRA_READER_RASTER_EVIDENCE_PDF");
        const auto path=external.isEmpty()?root+"/tests/fixtures/text-page.pdf":external;
        QFile file(path);QVERIFY(file.open(QIODevice::ReadOnly));const auto hash=QCryptographicHash::hash(file.readAll(),QCryptographicHash::Sha256);file.close();
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);window->resize(1237,1321);
        readerSurfaceForTest(window)->setProperty("reduceMotion",true);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_VERIFY(reader->pageCount()>0 && !reader->loading() && !reader->pendingCommands());QVERIFY(settleReaderViewport(window));
        const auto info=reader->pages().first().toMap();const double w=info.value("width").toDouble(),h=info.value("height").toDouble();
        const double density=physicalWidth/w,zoom=density/window->effectiveDevicePixelRatio();
        readerSurfaceForTest(window)->setProperty("fitting",false);readerSurfaceForTest(window)->setProperty("zoom",zoom);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,0),Q_ARG(QVariant,0)));
        auto *page=qobject_cast<PageItem *>(visualItem(window->contentItem(),"pdfPage0"));QVERIFY(page);
        QTRY_VERIFY_WITH_TIMEOUT(page->refined() && page->texturesReady(),10000);QVERIFY(page->screenText());
        // Isolate the PDF from the page counter when the counter overlaps
        // the bottom of the sample. Keep the entire raster and threshold.
        auto *pill = window->findChild<QQuickItem *>("pagePill");
        QVERIFY(pill && pill->isVisible());
        pill->setOpacity(0);
        // Exercise fractional centering and a fractional scroll phase in the real reader tree.
        auto *list=visualItem(window->contentItem(),"pageList");QVERIFY(list);
        list->setProperty("contentY",list->property("contentY").toDouble()+.375);
        QTest::qWait(150);QTRY_VERIFY(page->refined() && page->texturesReady());
        const auto native=reader->cachedPage(0,density,false,true);QVERIFY(!native.isNull());
        const auto scene=window->grabWindow();QVERIFY(!scene.isNull());
        const auto origin=page->mapToScene(QPointF(0,0))*window->effectiveDevicePixelRatio();
        const auto logicalClip=list->mapRectToScene(list->boundingRect());
        const QRectF clip(logicalClip.topLeft()*window->effectiveDevicePixelRatio(),logicalClip.size()*window->effectiveDevicePixelRatio());
        // At a subpixel translation either adjacent raster phase is valid. It must still
        // be a preserved native texel, rather than an interpolation of neighboring texels.
        double best=1e9;QPoint bestOffset;
        for(int oy=-1;oy<=1;++oy)for(int ox=-1;ox<=1;++ox) {
            double sum=0;quint64 channels=0;const int dx=qRound(origin.x())+ox,dy=qRound(origin.y())+oy;
            for(int y=40;y<std::min(native.height()-30,scene.height()-dy-40);++y)
                for(int x=40;x<std::min(native.width()-30,scene.width()-dx-30);++x) {
                    if(x+dx<0 || y+dy<0 || !clip.adjusted(2,2,-2,-2).contains(QPointF(x+dx,y+dy)))continue;
                    const auto a=native.pixelColor(x,y),b=scene.pixelColor(x+dx,y+dy);
                    // Use ink only: page margins must not hide softened glyphs in a white average.
                    if(a.red()>245 && a.green()>245 && a.blue()>245 && b.red()>245 && b.green()>245 && b.blue()>245)continue;
                    sum+=qAbs(a.red()-b.red())+qAbs(a.green()-b.green())+qAbs(a.blue()-b.blue());channels+=3;
                }
            if(channels && sum/channels<best){best=sum/channels;bestOffset={dx,dy};}
        }
        qInfo()<<"Reader native ink MAE"<<best<<"origin"<<origin<<"offset"<<bestOffset<<"density"<<density;
        const auto prefix=qEnvironmentVariable("LYRA_READER_RASTER_EVIDENCE");
        if(!prefix.isEmpty()) {
            const auto name=prefix+"-reader-"+QString::fromLatin1(QTest::currentDataTag());
            QVERIFY(native.save(name+"-source.png"));QVERIFY(scene.save(name+"-scene.png"));
            QFile geometry(name+"-geometry.json");QVERIFY(geometry.open(QIODevice::WriteOnly));
            geometry.write(QJsonDocument(QJsonObject{{"x",bestOffset.x()},{"y",bestOffset.y()},{"origin_x",origin.x()},{"origin_y",origin.y()},{"width",native.width()},{"height",native.height()},{"ink_mae",best},{"dpr",window->effectiveDevicePixelRatio()},{"zoom",zoom}}).toJson());
        }
        QVERIFY2(best<.4,qPrintable(QString("The real reader filtered native glyph pixels again: %1").arg(best)));
        QVERIFY(file.open(QIODevice::ReadOnly));QCOMPARE(QCryptographicHash::hash(file.readAll(),QCryptographicHash::Sha256),hash);
    }

void ReaderChecks::settledPageKeepsNativeRasterPixels() {
        ReaderController reader;reader.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));
        QTRY_VERIFY(reader.pageCount()==1 && !reader.loading() && !reader.pendingCommands());
        const auto info=reader.pages().first().toMap();const double w=info.value("width").toDouble(),h=info.value("height").toDouble();
        QQuickWindow window;window.setColor(Qt::white);window.resize(1100,900);
        const double scale=untiledFixtureZoom(window),density=scale*window.effectiveDevicePixelRatio();
        PageItem page;page.setParentItem(window.contentItem());page.setController(&reader);page.setPageIndex(0);
        page.setRasterScale(scale);page.setSize(QSizeF(w*scale,h*scale));window.show();
        QTRY_VERIFY_WITH_TIMEOUT(page.refined() && page.texturesReady(),10000);
        const auto cached=reader.cachedPage(0,density,false,page.screenText());QVERIFY(!cached.isNull());
        QString error;const auto native=reader.renderSource()->crop(0,QRectF(0,0,w,h),density,false,false,&error,nullptr,page.screenText());
        QVERIFY2(!native.isNull(),qPrintable(error));QCOMPARE(cached,native);
        QTest::qWait(100);const auto scene=window.grabWindow();QVERIFY(!scene.isNull());
        double difference=0;quint64 channels=0;
        for(int y=40;y<std::min(scene.height()-20,native.height()-20);++y)
            for(int x=40;x<std::min(scene.width()-20,native.width()-20);++x) {
                const auto a=scene.pixelColor(x,y),b=native.pixelColor(x,y);
                difference+=std::abs(a.red()-b.red())+std::abs(a.green()-b.green())+std::abs(a.blue()-b.blue());channels+=3;
            }
        const double mean=difference/channels;
        qInfo()<<"Native raster to settled scene mean channel difference"<<mean;
        QVERIFY2(mean<.35,qPrintable(QString("The displayed page resampled its native text pixels: %1").arg(mean)));
    }

void ReaderChecks::pagedReadingTurnsByScreenAndKeepsSpreadsTogether() {
    QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign|Required property).*"));
    QTemporaryDir scratch;
    const auto path=scratch.filePath("paged.pdf");
    QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",path));
    NativeCorpus::Viewer view;
    auto *window=view.window;
    QVERIFY(window);
    window->resize(1100,800);
    view.workspace.openFile(QUrl::fromLocalFile(path));
    auto *reader=view.workspace.activeReader();
    QTRY_COMPARE(reader->pageCount(),3);
    QTRY_COMPARE(reader->pendingCommands(),0);
    QVERIFY(settleReaderViewport(window));
    auto *pane=readerSurfaceForTest(window);
    auto *list=visualItem(window->contentItem(),"pageList");
    QVERIFY(list);
    window->requestActivate();
    QTRY_VERIFY(window->isActive());
    auto page=[&]{return pane->property("currentPage").toInt();};
    auto top=[&]{return list->property("contentY").toDouble()-list->property("originY").toDouble();};
    auto wheel=[&](int delta,Qt::ScrollPhase phase=Qt::NoScrollPhase) {
        const auto at=list->mapToScene(QPointF(list->width()/2,list->height()/2));
        const bool precise=phase!=Qt::NoScrollPhase;
        QWheelEvent event(at,window->mapToGlobal(at.toPoint()),precise ? QPoint(0,delta) : QPoint(),
                          precise ? QPoint() : QPoint(0,delta),Qt::NoButton,Qt::NoModifier,phase,false);
        QGuiApplication::sendEvent(window,&event);
    };
    pane->setProperty("fitting",false);
    QVERIFY(QMetaObject::invokeMethod(pane,"changeZoom",Q_ARG(QVariant,.50),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));
    QVERIFY(QMetaObject::invokeMethod(pane,"navigate",Q_ARG(QVariant,0),Q_ARG(QVariant,0)));
    QVERIFY(settleReaderViewport(window));
    QVERIFY(pane->property("continuousScrolling").toBool());
    wheel(-120);
    QTRY_VERIFY(top()>1);
    auto *button=visualItem(window->contentItem(),"viewMenuButton");
    QVERIFY(button);
    QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,button->mapToScene(button->boundingRect().center()).toPoint());
    auto *menu=window->findChild<QObject *>("viewSettingsMenu");
    QVERIFY(menu);
    QTRY_VERIFY(menu->property("opened").toBool());
    auto *toggle=visualItem(window->contentItem(),"viewContinuousScrolling");
    QVERIFY(toggle && toggle->isVisible());
    QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,toggle->mapToScene(toggle->boundingRect().center()).toPoint());
    QTRY_VERIFY(!pane->property("continuousScrolling").toBool());
    QVERIFY(menu->property("visible").toBool());
    QTest::keyClick(window,Qt::Key_Escape);
    QTRY_VERIFY(!menu->property("visible").toBool());
    QVERIFY(settleReaderViewport(window));
    QTRY_VERIFY(qAbs(top())<1);
    wheel(-120);
    QTRY_COMPARE(page(),1);
    QTRY_VERIFY(pane->property("readerPageNavigationEnabled").toBool());
    QTest::keyClick(window,Qt::Key_PageDown);
    QTRY_COMPARE(page(),2);
    wheel(-120);
    QCOMPARE(page(),2);
    wheel(3,Qt::ScrollBegin);
    QCOMPARE(page(),2);
    wheel(14,Qt::ScrollUpdate);
    QTRY_COMPARE(page(),1);
    wheel(45,Qt::ScrollUpdate);
    wheel(35,Qt::ScrollMomentum);
    QCOMPARE(page(),1);
    wheel(19,Qt::ScrollBegin);
    QTRY_COMPARE(page(),0);
    QVERIFY(QMetaObject::invokeMethod(pane,"setPageLayout",Q_ARG(QVariant,"Facing")));
    QTRY_COMPARE(reader->pendingCommands(),0);
    QVERIFY(settleReaderViewport(window));
    wheel(-120);
    QTRY_COMPARE(page(),1);
    wheel(-120);
    QCOMPARE(page(),1);
    list->forceActiveFocus();
    QTest::keyClick(window,Qt::Key_Up);
    QTRY_COMPARE(page(),0);
    QTest::keyClick(window,Qt::Key_Down);
    QTRY_COMPARE(page(),1);
    QTest::keyClick(window,Qt::Key_Right,Qt::ControlModifier);
    QCOMPARE(page(),1);
    wheel(120);
    QTRY_COMPARE(page(),0);
    QVERIFY(QMetaObject::invokeMethod(pane,"changeZoom",Q_ARG(QVariant,2.0),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));
    QVERIFY(settleReaderViewport(window));
    wheel(-120);
    QCOMPARE(page(),0);
    QTRY_VERIFY(qAbs(top()-.9*list->height())<1.5);
    QTest::keyClick(window,Qt::Key_Right,Qt::ControlModifier);
    QTRY_COMPARE(page(),1);
    wheel(120);
    QTRY_COMPARE(page(),0);
    QTRY_VERIFY(top()>.9*list->height());
    QVERIFY(QMetaObject::invokeMethod(pane,"changeZoom",Q_ARG(QVariant,.50),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));
    QVERIFY(settleReaderViewport(window));
    QCOMPARE(page(),0);
    QTRY_VERIFY(qAbs(top())<1);
    QVERIFY(QMetaObject::invokeMethod(pane,"setContinuousScrolling",Q_ARG(QVariant,true)));
    QVERIFY(settleReaderViewport(window));
    const auto prior=top();
    wheel(-120);
    QTRY_VERIFY(qAbs(top()-prior-QGuiApplication::styleHints()->wheelScrollLines()*25)<1.5);
}

void ReaderChecks::readerWheelUsesScreenLinesAndAppliesPreciseMotionOnce_data() {
        QTest::addColumn<double>("zoom");
        QTest::newRow("normal")<<1.;
        QTest::newRow("fractional")<<1.49;
    }

void ReaderChecks::readerWheelUsesScreenLinesAndAppliesPreciseMotionOnce() {
        QFETCH(double,zoom);
        QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:).*"));
        const int previousLines=QGuiApplication::styleHints()->wheelScrollLines();
        const auto restore=qScopeGuard([&]{QGuiApplication::styleHints()->setWheelScrollLines(previousLines);});
        QGuiApplication::styleHints()->setWheelScrollLines(3);
        NativeCorpus::Viewer view;QVERIFY(view.window);
        view.workspace.openFile(QUrl::fromLocalFile(QCoreApplication::applicationDirPath()+"/fixtures/qt-nine-pages.pdf"));
        auto *reader=view.workspace.activeReader();
        QTRY_VERIFY(reader->pageCount()==9 && !reader->loading() && !reader->pendingCommands());
        QVERIFY(settleReaderViewport(view.window));
        readerSurfaceForTest(view.window)->setProperty("fitting",false);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"changeZoom",Q_ARG(QVariant,zoom),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"navigate",Q_ARG(QVariant,3),Q_ARG(QVariant,100)));
        auto *canvas=visualItem(view.window->contentItem(),"documentCanvas"),*list=visualItem(view.window->contentItem(),"pageList");
        QVERIFY(canvas && list);QVERIFY(settleReaderViewport(view.window));
        auto point=list->mapToScene(QPointF(list->width()/2,list->height()/2));
        const auto wheel=[&](QPoint pixels,QPoint angle,Qt::KeyboardModifiers modifiers=Qt::NoModifier) {
            QWheelEvent event(point,view.window->mapToGlobal(point.toPoint()),pixels,angle,
                              Qt::NoButton,modifiers,Qt::NoScrollPhase,false);
            QGuiApplication::sendEvent(view.window,&event);
        };
        const auto position=[&]{return list->property("contentY").toDouble()-list->property("originY").toDouble();};
        // Fractional-height ListView rows can shift their virtual origin by one
        // logical pixel when the burst instantiates another row.
        constexpr double tolerance=1.01;
        auto y=position();
        wheel({},QPoint(0,-120));
        QTRY_VERIFY(qAbs(position()-y-75)<tolerance);
        y=position();wheel({},QPoint(0,-360));
        QTRY_VERIFY2(qAbs(position()-y-225)<tolerance,qPrintable(QString("Wheel displacement %1, expected 225").arg(position()-y)));
        y=position();wheel({},QPoint(0,-60));
        QTRY_VERIFY(qAbs(position()-y-37.5)<tolerance);
        y=position();wheel(QPoint(0,-17),QPoint(0,-120));
        QTRY_VERIFY(qAbs(position()-y-17)<tolerance);
        QVERIFY(!list->property("moving").toBool());
        const auto stopped=position();QTest::qWait(100);
        QVERIFY2(qAbs(position()-stopped)<tolerance,
            qPrintable(QString("Post-input displacement %1").arg(position()-stopped)));
        QVERIFY(!list->property("moving").toBool());
        auto *lane=visualItem(view.window->contentItem(),"documentVerticalScrollBar");
        QVERIFY(lane && lane->isVisible());
        QCOMPARE(lane->width(),13.0);
        auto *hit=lane->property("contentItem").value<QQuickItem *>();
        auto *capsule=visualItem(lane,"readerScrollCapsule");
        QVERIFY(hit && capsule);
        QVERIFY(hit->height()>=43.99);
        QTest::mouseMove(view.window,point.toPoint());
        QTRY_COMPARE(capsule->width(),6.0);
        QTRY_COMPARE(capsule->opacity(),0.0);
        const bool reduceMotion=zoom>1;
        readerSurfaceForTest(view.window)->setProperty("reduceMotion",reduceMotion);
        const auto originalWidth=list->width();
        const auto center=hit->mapToScene(hit->boundingRect().center()).toPoint();
        QTest::mouseMove(view.window,center);
        if (reduceMotion) QCOMPARE(capsule->opacity(),1.0);
        QTRY_COMPARE(capsule->opacity(),1.0);
        QTRY_COMPARE(capsule->width(),9.0);
        QTRY_COMPARE(capsule->y(),hit->y());
        QCOMPARE(capsule->height(),hit->height());
        QCOMPARE(list->width(),originalWidth);
        if (qEnvironmentVariableIsSet("LYRA_READER_QT_UI_CAPTURE")) {
            QTest::qWait(40);
            const auto path=qEnvironmentVariable("LYRA_READER_QT_UI_CAPTURE")+"/scroll-"+QTest::currentDataTag()+".png";
            QVERIFY(view.window->grabWindow().save(path));
        }
        QTest::mousePress(view.window,Qt::LeftButton,Qt::NoModifier,center);
        QTRY_VERIFY(lane->property("pressed").toBool());
        QTest::mouseMove(view.window,center+QPoint(-45,40));
        QTest::mouseRelease(view.window,Qt::LeftButton,Qt::NoModifier,center+QPoint(-45,40));
        QTRY_VERIFY(position()>stopped+40);
        const auto track=lane->mapToScene(QPointF(6,lane->height()*.85));
        y=position();
        QTest::mouseClick(view.window,Qt::LeftButton,Qt::NoModifier,track.toPoint());
        QTRY_VERIFY(qAbs(position()-y-list->height()*.9)<tolerance);
        const auto middle=point;
        point=track;
        y=position();
        wheel({},QPoint(0,-120));
        QTRY_VERIFY(qAbs(position()-y-75)<tolerance);
        if (reduceMotion) QCOMPARE(capsule->y(),hit->y());
        point=middle;
        const auto oldZoom=readerSurfaceForTest(view.window)->property("zoom").toDouble();
        wheel({},QPoint(0,120),Qt::ControlModifier);
        QTRY_VERIFY(readerSurfaceForTest(view.window)->property("zoom").toDouble()>oldZoom);
    }

void ReaderChecks::pointerZoomPreservesThePointOnLateVirtualRows_data() {
        QTest::addColumn<bool>("facing");QTest::addColumn<bool>("pinch");
        QTest::newRow("continuous-wheel")<<false<<false;
        QTest::newRow("facing-wheel")<<true<<false;
        QTest::newRow("continuous-pinch")<<false<<true;
        QTest::newRow("facing-pinch")<<true<<true;
    }

void ReaderChecks::pointerZoomPreservesThePointOnLateVirtualRows() {
        QFETCH(bool,facing);QFETCH(bool,pinch);
        QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:).*"));
        QTemporaryDir scratch;QVERIFY(scratch.isValid());
        const auto path=scratch.filePath("wheel-anchor.pdf");
        QVERIFY(QFile::copy(QCoreApplication::applicationDirPath()+"/fixtures/qt-nine-pages.pdf",path));
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);
        window->resize(1693,1385);view.workspace.openFile(QUrl::fromLocalFile(path));
        auto *reader=view.workspace.activeReader();
        QTRY_VERIFY(reader->pageCount()==9 && !reader->loading() && !reader->pendingCommands());
        QVERIFY(settleReaderViewport(window));
        if(facing) {
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setPageLayout",Q_ARG(QVariant,"Facing")));
            QTRY_COMPARE(reader->pendingCommands(),0);
        }
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"fitWidth"));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,7),Q_ARG(QVariant,0)));
        QVERIFY(settleReaderViewport(window));
        auto *list=visualItem(window->contentItem(),"pageList");QVERIFY(list);
        const auto page=[&]{return visualItem(window->contentItem(),"pdfPage7");};
        QTRY_VERIFY_WITH_TIMEOUT(page() && page()->property("texturesReady").toBool(),10000);
        const QPointF anchor=page()->mapToItem(list,QPointF(page()->width()*.55,page()->height()*.35)).toPoint();
        QVERIFY(anchor.y()>0 && anchor.y()<list->height());
        const auto original=page()->mapFromItem(list,anchor)/readerSurfaceForTest(window)->property("zoom").toDouble();
        const auto point=list->mapToScene(anchor);
        const auto oldZoom=readerSurfaceForTest(window)->property("zoom").toDouble();
        if(pinch) {
            // Exercise the native touchpad gesture path. A touchscreen first
            // presses the annotation MouseArea and has a separate grab policy.
            static auto *device=QTest::createTouchDevice(QInputDevice::DeviceType::TouchPad);
            const auto gesture=[&](Qt::NativeGestureType type,double value) {
                QNativeGestureEvent event(type,device,2,point,point,window->mapToGlobal(point.toPoint()),value,{});
                QGuiApplication::sendEvent(window,&event);QTest::qWait(20);
            };
            gesture(Qt::BeginNativeGesture,0);
            gesture(Qt::ZoomNativeGesture,.2);
            gesture(Qt::ZoomNativeGesture,.2);
            gesture(Qt::EndNativeGesture,0);
        } else {
            QWheelEvent event(point,window->mapToGlobal(point.toPoint()),{},QPoint(0,360),
                              Qt::NoButton,Qt::ControlModifier,Qt::NoScrollPhase,false);
            QGuiApplication::sendEvent(window,&event);
        }
        QTRY_VERIFY(readerSurfaceForTest(window)->property("zoom").toDouble()>oldZoom);
        QVERIFY(settleReaderViewport(window));QVERIFY(page());
        const auto actual=page()->mapFromItem(list,anchor)/readerSurfaceForTest(window)->property("zoom").toDouble();
        QVERIFY2(QLineF(original,actual).length()<.5,qPrintable(QString("Pointer anchor moved %1 pt: (%2,%3) -> (%4,%5), page=%6")
            .arg(QLineF(original,actual).length()).arg(original.x()).arg(original.y()).arg(actual.x()).arg(actual.y()).arg(readerSurfaceForTest(window)->property("currentPage").toInt())));
    }

void ReaderChecks::toolbarFeedbackAndSelectedAccessibilityFollowMac_data() {
        QTest::addColumn<QString>("appearance");QTest::newRow("light")<<QString("light");QTest::newRow("dark")<<QString("dark");
    }

void ReaderChecks::toolbarFeedbackAndSelectedAccessibilityFollowMac() {
        QFETCH(QString,appearance);QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign).*"));
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);readerSurfaceForTest(window)->setProperty("appearance",appearance);readerSurfaceForTest(window)->setProperty("reduceMotion",true);window->resize(1100,800);
        view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());QVERIFY(settleReaderViewport(window));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setSecondaryRow",Q_ARG(QVariant,"lyra"),Q_ARG(QVariant,false)));
        auto *button=visualItem(window->contentItem(),"lyraButton");QVERIFY(button);auto *background=button->property("background").value<QQuickItem *>();QVERIFY(background);
        auto *accessible=QAccessible::queryAccessibleInterface(button);QVERIFY(accessible);QVERIFY(accessible->state().selected);
        auto *colors=readerSurfaceForTest(window)->property("colors").value<QObject *>();QVERIFY(colors);const auto color=[&](const char *key){return colors->property(key).value<QColor>();};
        QVERIFY(color("selectedBg").isValid() && color("pressedBg").isValid() && color("hoverBg").isValid());
        const auto evidence=qEnvironmentVariable("LYRA_READER_TOOLBAR_EVIDENCE");
        if(!evidence.isEmpty())QVERIFY(window->grabWindow().save(evidence+"-selected-"+appearance+".png"));
        const auto geometry=button->mapRectToScene(button->boundingRect());QCOMPARE(background->property("color").value<QColor>(),color("selectedBg"));QCOMPARE(background->property("radius").toDouble(),6.);
        window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);button->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(button->hasActiveFocus());QTRY_COMPARE(QQmlProperty(background,"border.width").read().toInt(),2);
        QTest::keyPress(window,Qt::Key_Space);QVERIFY(button->property("down").toBool());QVERIFY(accessible->state().selected);QCOMPARE(background->property("color").value<QColor>(),color("pressedBg"));QCOMPARE(button->mapRectToScene(button->boundingRect()),geometry);
        if(!evidence.isEmpty())QVERIFY(window->grabWindow().save(evidence+"-pressed-"+appearance+".png"));
        QTest::keyRelease(window,Qt::Key_Space);QTRY_VERIFY(!button->property("selected").toBool());QVERIFY(!accessible->state().selected);QCOMPARE(readerSurfaceForTest(window)->property("secondaryRow").toString(),QString());
        QVERIFY(button->property("hoverEnabled").toBool());
        QTest::mouseMove(window,QPoint(5,5),20);QTest::mouseMove(window,button->mapToScene(QPointF(button->width()/2,button->height()/2)).toPoint(),20);QTRY_VERIFY(button->property("hovered").toBool());QCOMPARE(background->property("color").value<QColor>(),color("hoverBg"));
        button->setEnabled(false);QCOMPARE(background->property("color").value<QColor>(),QColor("transparent"));QCOMPARE(QQmlProperty(button,"icon.color").read().value<QColor>(),color("textDisabled"));QCOMPARE(QQmlProperty(button,"palette.buttonText").read().value<QColor>(),color("textDisabled"));
        if(!evidence.isEmpty())QVERIFY(window->grabWindow().save(evidence+"-feedback-"+appearance+".png"));
    }

void ReaderChecks::sidebarSegmentsKeepMacSurfacesAndPressedFeedback_data() {
        QTest::addColumn<QString>("appearance");QTest::newRow("light")<<QString("light");QTest::newRow("dark")<<QString("dark");
    }

void ReaderChecks::sidebarSegmentsKeepMacSurfacesAndPressedFeedback() {
        QFETCH(QString,appearance);QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign).*"));
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);window->resize(900,750);readerSurfaceForTest(window)->setProperty("appearance",appearance);readerSurfaceForTest(window)->setProperty("reduceMotion",true);
        view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/outlined.pdf"));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==3 && !reader->loading() && !reader->pendingCommands());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showSidebar",Q_ARG(QVariant,"thumbnails")));QVERIFY(settleReaderViewport(window));
        auto *sidebar=visualItem(window->contentItem(),"readerSidebar");QVERIFY(sidebar);
        const auto find=[&](const QString &name){const auto visit=[&](auto &&self,QQuickItem *item)->QQuickItem *{if(item->property("text").toString()==name && item->property("selected").isValid())return item;for(auto *child:item->childItems())if(auto *result=self(self,child))return result;return nullptr;};return visit(visit,sidebar);};
        auto *thumb=find("Thumbnails"),*outline=find("Outline");QVERIFY(thumb && outline);
        auto *colors=readerSurfaceForTest(window)->property("colors").value<QObject *>();QVERIFY(colors);auto *normal=outline->property("background").value<QQuickItem *>();auto *selected=thumb->property("background").value<QQuickItem *>();QVERIFY(normal && selected);
        QCOMPARE(normal->property("color").value<QColor>(),colors->property("hoverBg").value<QColor>());QCOMPARE(selected->property("color").value<QColor>(),colors->property("selectedBg").value<QColor>());
        const auto geometry=thumb->mapRectToScene(thumb->boundingRect());const auto page=readerSurfaceForTest(window)->property("currentPage");window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);thumb->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(thumb->hasActiveFocus());
        QTest::keyPress(window,Qt::Key_Space);QVERIFY(thumb->property("down").toBool());QCOMPARE(selected->property("color").value<QColor>(),colors->property("pressedBg").value<QColor>());QCOMPARE(thumb->mapRectToScene(thumb->boundingRect()),geometry);
        QTest::keyRelease(window,Qt::Key_Space);QVERIFY(readerSurfaceForTest(window)->property("sidebarVisible").toBool());QCOMPARE(readerSurfaceForTest(window)->property("sidebarTab").toString(),QString("thumbnails"));QCOMPARE(readerSurfaceForTest(window)->property("currentPage"),page);
        outline->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(window,Qt::Key_Space);QCOMPARE(readerSurfaceForTest(window)->property("sidebarTab").toString(),QString("outline"));auto *outlineAccessible=QAccessible::queryAccessibleInterface(outline),*thumbAccessible=QAccessible::queryAccessibleInterface(thumb);QVERIFY(outlineAccessible && thumbAccessible);QVERIFY(outlineAccessible->state().selected);QVERIFY(!thumbAccessible->state().selected);QCOMPARE(selected->property("color").value<QColor>(),colors->property("hoverBg").value<QColor>());QCOMPARE(readerSurfaceForTest(window)->property("currentPage"),page);
        const auto evidence=qEnvironmentVariable("LYRA_READER_TOOLBAR_EVIDENCE");if(!evidence.isEmpty())QVERIFY(window->grabWindow().save(evidence+"-sidebar-segments-"+appearance+".png"));
    }

void ReaderChecks::outlineRowsKeepMacHierarchyAndCompactTargets_data() {
        QTest::addColumn<QString>("appearance");QTest::newRow("light")<<QString("light");QTest::newRow("dark")<<QString("dark");
    }

void ReaderChecks::outlineRowsKeepMacHierarchyAndCompactTargets() {
        QFETCH(QString,appearance);QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign).*"));
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);window->resize(900,750);readerSurfaceForTest(window)->setProperty("appearance",appearance);readerSurfaceForTest(window)->setProperty("reduceMotion",true);
        view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/outlined.pdf"));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==3 && !reader->loading() && !reader->pendingCommands());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showSidebar",Q_ARG(QVariant,"outline")));QVERIFY(settleReaderViewport(window));
        auto *outline=visualItem(window->contentItem(),"outlineSidebar");QVERIFY(outline);QTRY_COMPARE(outline->property("count").toInt(),3);
        auto *model=qobject_cast<OutlineSidebarModel *>(reader->outlineModel());QVERIFY(model);
        for(int id:{0,1,3,4}){QVERIFY(model->toggle(id));QCoreApplication::processEvents();}
        QTRY_COMPARE(outline->property("count").toInt(),8);
        const QStringList titles{"Chapter One","Background","Prior work","Chapter Two","Method","Detail","Setup","Chapter Three"};
        auto *colors=readerSurfaceForTest(window)->property("colors").value<QObject *>();QVERIFY(colors);
        for(int i=0;i<8;++i) {
            QQuickItem *row=nullptr;QTRY_VERIFY((row=visualItem(outline,"outlineRow"+QString::number(i))));auto *title=visualItem(row,"outlineTitle"+QString::number(i));auto *target=visualItem(row,"outlineTarget"+QString::number(i));auto *page=visualItem(row,"outlinePage"+QString::number(i));QVERIFY(title && target && page);
            QVERIFY(!visualItem(row,"outlineNumber"+QString::number(i)));QCOMPARE(title->property("text").toString(),titles[i]);QCOMPARE(QQmlProperty(title,"font.pixelSize").read().toInt(),14);QCOMPARE(QQmlProperty(page,"font.pixelSize").read().toInt(),12);
            QCOMPARE(row->property("depth").toInt(),reader->data().value("outline").toList()[i].toMap().value("depth").toInt());QVERIFY(row->height()>=36);
            QCOMPARE(target->mapToItem(row,QPointF()).x(),31.+row->property("depth").toInt()*12);
            const auto entry=reader->data().value("outline").toList()[i].toMap();QCOMPARE(page->property("visible").toBool(),!entry.value("page").isNull());
            auto *accessible=QAccessible::queryAccessibleInterface(target);QVERIFY(accessible);QCOMPARE(accessible->role(),QAccessible::TreeItem);QVERIFY(accessible->text(QAccessible::Name).contains(titles[i]));
        }
        auto *header=visualItem(outline,"outlineTarget3");QVERIFY(header);const auto oldPage=readerSurfaceForTest(window)->property("currentPage");
        window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);header->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(header->hasActiveFocus());QTest::keyClick(window,Qt::Key_Space);QCOMPARE(readerSurfaceForTest(window)->property("currentPage"),oldPage);QTRY_COMPARE(outline->property("count").toInt(),5);
        QVERIFY(model->toggle(3));QTRY_COMPARE(outline->property("count").toInt(),8);QVERIFY(settleReaderViewport(window));
        QPointer<QQuickItem> detail;QTRY_VERIFY((detail=visualItem(outline,"outlineTarget5")) && detail->isVisible());
        auto *background=detail->property("background").value<QQuickItem *>();QVERIFY(background);detail->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY2(detail && detail->hasActiveFocus(),qPrintable(window->activeFocusItem()?window->activeFocusItem()->objectName():QString("no active item")));QCOMPARE(QQmlProperty(background,"border.width").read().toInt(),2);
        QTest::keyPress(window,Qt::Key_Space);QCOMPARE(background->property("color").value<QColor>(),colors->property("pressedBg").value<QColor>());QTest::keyRelease(window,Qt::Key_Space);QTRY_COMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),2);
        QTest::mouseMove(window,QPoint(5,5),20);QCOMPARE(background->property("color").value<QColor>(),QColor("transparent"));
        const auto evidence=qEnvironmentVariable("LYRA_READER_TOOLBAR_EVIDENCE");if(!evidence.isEmpty())QVERIFY(window->grabWindow().save(evidence+"-outline-"+appearance+".png"));
        const QString longTitle="A long <b>literal title</b> with several sections and paragraphs that must remain readable without moving the target page outside a narrow sidebar";
        model->setEntries({QVariantMap{{"title",longTitle},{"depth",0},{"page",1},{"y_pt",160.}}});
        for(int width:{700,1100}) {
            window->setWidth(width);QVERIFY(settleReaderViewport(window));QQuickItem *row=nullptr,*title=nullptr,*page=nullptr;
            QTRY_VERIFY((row=visualItem(outline,"outlineRow0")) && (title=visualItem(row,"outlineTitle0")) && (page=visualItem(row,"outlinePage0")));
            QTRY_COMPARE(qRound(row->width()),width<850 ? 210 : 250);QTRY_VERIFY(title->property("lineCount").toInt()>2);QVERIFY(!title->property("truncated").toBool());QCOMPARE(title->property("text").toString(),longTitle);QCOMPARE(title->property("textFormat").toInt(),int(Qt::PlainText));
            QVERIFY(title->width()>30);QVERIFY(page->x()>=title->x()+title->width()+7.9);
            QTRY_VERIFY(page->mapToItem(row,QPointF(page->width(),0)).x()<=row->width()-15.9);
            QTRY_VERIFY(qAbs(page->y()+page->baselineOffset()-title->y()-title->baselineOffset())<.1);
        }
        if(!evidence.isEmpty())QVERIFY(window->grabWindow().save(evidence+"-outline-long-"+appearance+".png"));
        auto *target=visualItem(outline,"outlineTarget0");QVERIFY(target);target->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(window,Qt::Key_Space);QTRY_COMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),1);
        QVariant location;QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"currentNavigationLocation",Q_RETURN_ARG(QVariant,location)));
        QCOMPARE(location.toMap().value("anchor").toMap().value("page").toInt(),1);QVERIFY(qAbs(location.toMap().value("anchor").toMap().value("y").toDouble()-160.)<2.);
    }

void ReaderChecks::outlineDisclosureAndReadingHighlightFollowTheNativeBaseline() {
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);
        window->resize(1100,780);readerSurfaceForTest(window)->setProperty("reduceMotion",true);
        view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/outline-positions.pdf"));
        auto *reader=view.workspace.activeReader();
        QTRY_VERIFY(reader->pageCount()==3 && !reader->loading() && !reader->pendingCommands());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showSidebar",Q_ARG(QVariant,"outline")));
        QVERIFY(settleReaderViewport(window));readerSurfaceForTest(window)->setProperty("fitting",false);readerSurfaceForTest(window)->setProperty("zoom",2.);
        QVERIFY(settleReaderViewport(window));auto *outline=visualItem(window->contentItem(),"outlineSidebar");QVERIFY(outline);
        QTRY_COMPARE(outline->property("count").toInt(),3);
        QVERIFY(!visualItem(outline,"outlineNumber1"));
        auto *first=visualItem(outline,"outlineDisclosure1");QVERIFY(first);
        QVERIFY(QMetaObject::invokeMethod(first,"clicked"));QTRY_COMPARE(outline->property("count").toInt(),5);
        QQuickItem *second=nullptr;QTRY_VERIFY((second=visualItem(outline,"outlineDisclosure2")));
        QVERIFY(QMetaObject::invokeMethod(second,"clicked"));QTRY_COMPARE(outline->property("count").toInt(),6);
        auto *target=visualItem(outline,"outlineTarget2");QVERIFY(target);
        QVERIFY(QMetaObject::invokeMethod(target,"clicked"));QVERIFY(settleReaderViewport(window));
        auto *model=reader->property("outlineModel").value<QObject *>();QVERIFY(model);
        QTRY_COMPARE(model->property("currentEntry").toInt(),2);
        auto *pages=visualItem(window->contentItem(),"pageList");QVERIFY(pages);
        QVERIFY(QQmlProperty(pages,"contentY").write(pages->property("contentY").toDouble()+300.));
        QVERIFY(settleReaderViewport(window));QTRY_COMPARE(model->property("currentEntry").toInt(),3);
        first=visualItem(outline,"outlineDisclosure1");QVERIFY(first);
        QVERIFY(QMetaObject::invokeMethod(first,"clicked"));QTRY_COMPARE(outline->property("count").toInt(),3);
        QTRY_COMPARE(model->property("currentEntry").toInt(),1);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,0),Q_ARG(QVariant,480)));
        QVERIFY(settleReaderViewport(window));QCOMPARE(outline->property("count").toInt(),3);
        QTRY_COMPARE(model->property("currentEntry").toInt(),1);
        const auto evidence=qEnvironmentVariable("LYRA_READER_TOOLBAR_EVIDENCE");
        if(!evidence.isEmpty()) {
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,0),Q_ARG(QVariant,0)));QVERIFY(settleReaderViewport(window));
            QTRY_COMPARE(model->property("currentEntry").toInt(),0);QTRY_COMPARE(outline->property("count").toInt(),3);
            auto *page=visualItem(window->contentItem(),"pdfPage0");QVERIFY(page);QTRY_VERIFY(page->property("texturesReady").toBool());
            QVERIFY(window->grabWindow().save(evidence+"-outline-current.png"));
        }
    }

void ReaderChecks::upstreamOutlinePositionsReachTheExistingQtNavigation() {
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);
        window->resize(1100,780);readerSurfaceForTest(window)->setProperty("reduceMotion",true);
        view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/outline-positions.pdf"));
        auto *reader=view.workspace.activeReader();
        QTRY_VERIFY(reader->pageCount()==3 && !reader->loading() && !reader->pendingCommands());
        QTRY_COMPARE(reader->data().value("outline").toList().size(),6);
        const auto entries=reader->data().value("outline").toList();
        QCOMPARE(entries[1].toMap().value("y_pt").toDouble(),192.);
        QCOMPARE(entries[2].toMap().value("y_pt").toDouble(),342.);
        QCOMPARE(entries[3].toMap().value("y_pt").toDouble(),492.);
        QVERIFY(entries[5].toMap().value("y_pt").isNull());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showSidebar",Q_ARG(QVariant,"outline")));
        QVERIFY(settleReaderViewport(window));readerSurfaceForTest(window)->setProperty("fitting",false);readerSurfaceForTest(window)->setProperty("zoom",2.);
        QVERIFY(settleReaderViewport(window));
        auto *outline=visualItem(window->contentItem(),"outlineSidebar");QVERIFY(outline);
        auto *disclosure=visualItem(outline,"outlineDisclosure1");QVERIFY(disclosure);QVERIFY(QMetaObject::invokeMethod(disclosure,"clicked"));
        QQuickItem *row=nullptr;QTRY_VERIFY((row=visualItem(outline,"outlineTarget2")));
        QVERIFY(QMetaObject::invokeMethod(row,"clicked"));QVERIFY(settleReaderViewport(window));
        QVariant location;
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"currentNavigationLocation",Q_RETURN_ARG(QVariant,location)));
        const auto anchor=location.toMap().value("anchor").toMap();
        QCOMPARE(anchor.value("page").toInt(),entries[2].toMap().value("page").toInt());
        QVERIFY2(qAbs(anchor.value("y").toDouble()-342.)<2.,qPrintable(QString::number(anchor.value("y").toDouble())));
    }

void ReaderChecks::outlineModelPreservesSourceHierarchyAndMatchesVisibleAncestors() {
        OutlineSidebarModel model;QAbstractItemModelTester tester(&model,QAbstractItemModelTester::FailureReportingMode::QtTest);
        const QVariantList entries{
            QVariantMap{{"title","Unnumbered root"},{"depth",0},{"page",0},{"y_pt",120.}},
            QVariantMap{{"title","No destination"},{"depth",2}},
            QVariantMap{{"title","Nested section"},{"depth",100},{"page",0},{"y_pt",240.}},
            QVariantMap{{"title","Same destination"},{"depth",2},{"page",0},{"y_pt",240.}},
            QVariantMap{{"title","Saved bookmark"},{"depth",0},{"page",0},{"y_pt",300.},{"bookmark_id","saved"}},
            QVariantMap{{"title","Bookmark subtree"},{"depth",0},{"page",0},{"y_pt",320.},{"is_bookmark_subtree",true}},
            QVariantMap{{"title","Later chapter"},{"depth",0},{"page",2},{"y_pt",std::numeric_limits<double>::quiet_NaN()}},
            QVariantMap{{"title","Invalid destination"},{"depth",-1},{"page",-1}}};
        const auto source=entries;model.setEntries(entries);QCOMPARE(entries,source);QCOMPARE(model.rowCount(),5);QCOMPARE(model.entryForRow(1),4);QCOMPARE(model.currentEntry(),-1);
        model.setPosition(0,0);QCOMPARE(model.activeEntry(),0);QCOMPARE(model.currentEntry(),0);
        QVERIFY(model.toggle(0));QCOMPARE(model.rowCount(),7);QCOMPARE(model.data(model.index(1),OutlineSidebarModel::Title).toString(),QString("No destination"));QVERIFY(!model.entry(1).value("navigable").toBool());
        QVERIFY(model.toggle(1));QCOMPARE(model.rowCount(),8);QCOMPARE(model.data(model.index(2),OutlineSidebarModel::Depth).toInt(),2);
        model.setPosition(0,237.9);QCOMPARE(model.activeEntry(),0);model.setPosition(0,238.);QCOMPARE(model.activeEntry(),2);QCOMPARE(model.currentEntry(),2);
        model.setPosition(0,400);QCOMPARE(model.activeEntry(),2);QVERIFY(model.toggle(0));QCOMPARE(model.currentEntry(),0);QCOMPARE(model.rowCount(),5);
        const auto revision=model.revision();model.setEntries(entries);QCOMPARE(model.revision(),revision);QCOMPARE(model.rowCount(),5);
        QVERIFY(model.toggle(0));QCOMPARE(model.rowCount(),8);QCOMPARE(model.currentEntry(),2);QVERIFY(model.entry(1).value("expanded").toBool());
        model.setPosition(1,0);QCOMPARE(model.activeEntry(),2);model.setPosition(2,0);QCOMPARE(model.activeEntry(),6);QCOMPARE(model.entry(6).value("y").toDouble(),0.);
        model.setPosition(-1,0);QCOMPARE(model.currentEntry(),-1);model.setPosition(0,std::numeric_limits<double>::infinity());QCOMPARE(model.currentEntry(),-1);
        model.setEntries({});QCOMPARE(model.rowCount(),0);QCOMPARE(model.currentEntry(),-1);QVERIFY(!model.toggle(-1));QVERIFY(model.entry(900).isEmpty());
        model.setEntries({QVariantMap{{"title","Future"},{"page",2},{"y_pt",200.}}});model.setPosition(1,900);QCOMPARE(model.currentEntry(),-1);model.setPosition(2,0);QCOMPARE(model.currentEntry(),0);
    }

void ReaderChecks::outlinePresentationBoundsDoNotAlterSourceTitles() {
        OutlineSidebarModel model;QAbstractItemModelTester tester(&model,QAbstractItemModelTester::FailureReportingMode::QtTest);
        const QString title=QString(4095,QChar('x'))+QString::fromUcs4(U"😀")+"tail";
        const QVariantList source{QVariantMap{{"title",title},{"page",0}}};model.setEntries(source);QVERIFY(!model.notice().isEmpty());
        const auto shown=model.data(model.index(0),OutlineSidebarModel::Title).toString();QCOMPARE(shown.size(),4096);QVERIFY(shown.endsWith(QChar(0x2026)));QVERIFY(!shown[4094].isHighSurrogate());QCOMPARE(source[0].toMap().value("title").toString(),title);
        QVariantList large;large.reserve(65537);for(int i=0;i<65537;++i)large.append(QVariantMap{{"title","Heading"},{"page",0}});
        model.setEntries(large);QCOMPARE(model.rowCount(),0);QVERIFY(model.notice().contains("too large"));QVERIFY(!model.toggle(0));
        model.setEntries({QVariantMap{{"title","Normal"},{"page",0}}});QCOMPARE(model.rowCount(),1);QVERIFY(model.notice().isEmpty());
    }

void ReaderChecks::outlineKeyboardDisclosureAndTabOwnershipRejectStaleActions() {
        QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign).*"));
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);window->resize(1100,780);readerSurfaceForTest(window)->setProperty("reduceMotion",true);
        view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/outline-positions.pdf"));auto *first=view.workspace.activeReader();QTRY_VERIFY(first->pageCount()==3 && !first->loading() && !first->pendingCommands());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showSidebar",Q_ARG(QVariant,"outline")));QVERIFY(settleReaderViewport(window));auto *outline=visualItem(window->contentItem(),"outlineSidebar");QVERIFY(outline);
        window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);auto *target=visualItem(outline,"outlineTarget1");QVERIFY(target);target->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(target->hasActiveFocus());
        QTest::keyClick(window,Qt::Key_Right);QTRY_COMPARE(outline->property("count").toInt(),5);QTRY_VERIFY(target->hasActiveFocus());QTest::keyClick(window,Qt::Key_Right);
        QQuickItem *child=nullptr;QTRY_VERIFY((child=visualItem(outline,"outlineTarget2")) && child->hasActiveFocus());QTest::keyClick(window,Qt::Key_Right);QTRY_COMPARE(outline->property("count").toInt(),6);
        QTest::keyClick(window,Qt::Key_Down);QQuickItem *grandchild=nullptr;QTRY_VERIFY((grandchild=visualItem(outline,"outlineTarget3")) && grandchild->hasActiveFocus());QTest::keyClick(window,Qt::Key_Left);QTRY_VERIFY(child->hasActiveFocus());QTest::keyClick(window,Qt::Key_Left);QTRY_COMPARE(outline->property("count").toInt(),5);
        QTRY_VERIFY(child->hasActiveFocus());QTest::keyClick(window,Qt::Key_Return);QVERIFY(settleReaderViewport(window));
        QVariant location;QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"currentNavigationLocation",Q_RETURN_ARG(QVariant,location)));QVERIFY(qAbs(location.toMap().value("anchor").toMap().value("y").toDouble()-342.)<2.);
        QTest::keyClick(window,Qt::Key_Home);QTRY_VERIFY(visualItem(outline,"outlineTarget0")->hasActiveFocus());QTest::keyClick(window,Qt::Key_End);QTRY_VERIFY(visualItem(outline,"outlineTarget5")->hasActiveFocus());
        QVariant ticket;QVERIFY(QMetaObject::invokeMethod(outline,"context",Q_RETURN_ARG(QVariant,ticket),Q_ARG(QVariant,5)));
        view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/outlined.pdf"));auto *second=view.workspace.activeReader();QVERIFY(first!=second);QTRY_VERIFY(second->pageCount()==3 && !second->loading() && !second->pendingCommands());QVERIFY(settleReaderViewport(window));QTRY_COMPARE(outline->property("count").toInt(),3);
        QVERIFY(QMetaObject::invokeMethod(outline,"activate",Q_ARG(QVariant,ticket)));QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),0);
        view.workspace.selectTab(0);QTRY_COMPARE(view.workspace.activeReader(),first);QVERIFY(settleReaderViewport(window));QTRY_COMPARE(outline->property("count").toInt(),5);
        const auto firstModel=qobject_cast<OutlineSidebarModel *>(first->outlineModel());QVERIFY(firstModel);QVERIFY(firstModel->entry(1).value("expanded").toBool());QVERIFY(!firstModel->entry(2).value("expanded").toBool());
        const auto generation=first->documentGeneration();first->openFile(QUrl::fromLocalFile(root+"/tests/fixtures/outline-positions.pdf"));QTRY_VERIFY(first->documentGeneration()!=generation && first->pageCount()==3 && !first->loading() && !first->pendingCommands());QVERIFY(settleReaderViewport(window));QTRY_COMPARE(outline->property("count").toInt(),3);
        QVERIFY(QMetaObject::invokeMethod(outline,"activate",Q_ARG(QVariant,ticket)));QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),0);
    }

void ReaderChecks::annotationColourMenuKeepsMacExpandedFeedback_data() {
        QTest::addColumn<QString>("appearance");QTest::newRow("light")<<QString("light");QTest::newRow("dark")<<QString("dark");
    }

void ReaderChecks::annotationColourMenuKeepsMacExpandedFeedback() {
        QFETCH(QString,appearance);QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign).*"));
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);window->resize(1100,750);readerSurfaceForTest(window)->setProperty("appearance",appearance);readerSurfaceForTest(window)->setProperty("reduceMotion",true);
        view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setSecondaryRow",Q_ARG(QVariant,"annotate"),Q_ARG(QVariant,false)));QVERIFY(settleReaderViewport(window));
        auto *button=visualItem(window->contentItem(),"annotateColour");QVERIFY(button);QQmlExpression popup(QQmlEngine::contextForObject(button),button,"colours");auto *menu=popup.evaluate().value<QObject *>();QVERIFY(!popup.hasError());QVERIFY(menu);
        auto *accessible=QAccessible::queryAccessibleInterface(button);QVERIFY(accessible);QCOMPARE(accessible->text(QAccessible::Name),QString("Annotation colour and stroke options"));QVERIFY(!accessible->state().selected);
        auto *background=button->property("background").value<QQuickItem *>();auto *colors=readerSurfaceForTest(window)->property("colors").value<QObject *>();QVERIFY(background && colors);const auto geometry=button->mapRectToScene(button->boundingRect());const auto original=readerSurfaceForTest(window)->property("brushColor");
        window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);button->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(button->hasActiveFocus());
        QTest::keyClick(window,Qt::Key_Space);QTRY_VERIFY(menu->property("visible").toBool());QVERIFY(accessible->state().selected);
        QCOMPARE(background->property("color").value<QColor>(),colors->property("selectedBg").value<QColor>());QCOMPARE(accessible->text(QAccessible::Description),QString("Expanded"));QCOMPARE(button->mapRectToScene(button->boundingRect()),geometry);QCOMPARE(readerSurfaceForTest(window)->property("brushColor"),original);
        const auto evidence=qEnvironmentVariable("LYRA_READER_TOOLBAR_EVIDENCE");if(!evidence.isEmpty())QVERIFY(window->grabWindow().save(evidence+"-colour-expanded-"+appearance+".png"));
        QTest::keyClick(window,Qt::Key_Escape);QTRY_VERIFY(!menu->property("visible").toBool());QTRY_VERIFY(button->hasActiveFocus());QVERIFY(!accessible->state().selected);QCOMPARE(accessible->text(QAccessible::Description),QString("Collapsed"));QCOMPARE(readerSurfaceForTest(window)->property("brushColor"),original);
        QTest::mouseMove(window,QPoint(5,5),20);QTest::mouseMove(window,button->mapToScene(QPointF(button->width()/2,button->height()/2)).toPoint(),20);QTRY_VERIFY(button->property("hovered").toBool());QCOMPARE(background->property("color").value<QColor>(),colors->property("hoverBg").value<QColor>());
        button->forceActiveFocus(Qt::TabFocusReason);QTest::keyPress(window,Qt::Key_Space);QCOMPARE(background->property("color").value<QColor>(),colors->property("pressedBg").value<QColor>());QTest::keyRelease(window,Qt::Key_Space);QTRY_VERIFY(menu->property("visible").toBool());
        QVERIFY(menu->setProperty("currentIndex",1));QTest::keyClick(window,Qt::Key_Return);QTRY_VERIFY(!menu->property("visible").toBool());QCOMPARE(readerSurfaceForTest(window)->property("brushColor").toString(),QString("#EFA77D"));QVERIFY(!accessible->state().selected);QCOMPARE(button->mapRectToScene(button->boundingRect()),geometry);
        auto *content=button->property("contentItem").value<QQuickItem *>();QVERIFY(content);QVERIFY(!content->childItems().isEmpty());auto *swatch=content->childItems().first();QCOMPARE(swatch->width(),17.);QCOMPARE(swatch->height(),17.);QCOMPARE(swatch->property("color").value<QColor>(),QColor("#EFA77D"));
        const QStringList presets{"#E8BC5552","#EFA77D4d","#90B79A47","#7DADD642","#AB9ACB47","#D99A9B47"};
        QCOMPARE(readerSurfaceForTest(window)->property("markupColor").toString(),presets[1]);
        for (int index = 0; index < presets.size(); ++index) {
            button->forceActiveFocus(Qt::TabFocusReason);
            QTest::keyClick(window,Qt::Key_Space);
            QTRY_VERIFY(menu->property("visible").toBool());
            QVERIFY(menu->setProperty("currentIndex",index));
            QTest::keyClick(window,Qt::Key_Return);
            QTRY_VERIFY(!menu->property("visible").toBool());
            QCOMPARE(readerSurfaceForTest(window)->property("markupColor").toString(),presets[index]);
        }
        button->setEnabled(false);QCOMPARE(background->property("color").value<QColor>(),QColor("transparent"));QVERIFY(!menu->property("visible").toBool());
    }

void ReaderChecks::pageCornerBookmarksKeepFixedHoverGeometryAndCreateTheAnchoredDefault_data() {
        QTest::addColumn<QString>("appearance");QTest::newRow("light")<<QString("light");QTest::newRow("dark")<<QString("dark");
    }

void ReaderChecks::pageCornerBookmarksKeepFixedHoverGeometryAndCreateTheAnchoredDefault() {
        QFETCH(QString,appearance);QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign).*"));
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("page-corner.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",path));
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);window->resize(1100,800);readerSurfaceForTest(window)->setProperty("appearance",appearance);readerSurfaceForTest(window)->setProperty("reduceMotion",true);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==3 && !reader->loading() && !reader->pendingCommands());QVERIFY(settleReaderViewport(window));
        auto *canvas=visualItem(window->contentItem(),"documentCanvas");QVERIFY(canvas);QQuickItem *hover=nullptr,*button=nullptr,*page=nullptr;
        QTRY_VERIFY((hover=visualItem(canvas,"pageBookmarkHover0")) && (button=visualItem(canvas,"pageBookmarkButton0")) && (page=visualItem(canvas,"pdfPage0")));
        window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);QTest::mouseMove(window,QPoint(5,5),20);QTRY_VERIFY(!button->isVisible());
        QCOMPARE(hover->width(),60.);QCOMPARE(hover->height(),56.);QCOMPARE(button->position(),QPointF(28,0));QCOMPARE(button->size(),QSizeF(22,36));
        const auto corner=hover->mapToItem(page,QPointF());QCOMPARE(corner,QPointF(page->width()-62,-6));
        const auto outsideButton=hover->mapToScene(QPointF(5,30)).toPoint();QTest::mouseMove(window,outsideButton,20);QTRY_VERIFY(button->isVisible());
        QSignalSpy commands(reader,&ReaderController::commandFinished);QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,outsideButton);QTest::qWait(30);QCOMPARE(reader->data().value("marks").toMap().value("bookmarks").toList().size(),0);
        for(const auto &signal:commands)QVERIFY(signal[1].toString()!="bookmark_create");
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,button->mapToScene(QPointF(11,18)).toPoint());
        auto *editor=window->findChild<QObject *>("bookmarkEditor");QVERIFY(editor);QTRY_VERIFY(editor->property("visible").toBool());QTRY_COMPARE(reader->pendingCommands(),0);
        const auto bookmarks=reader->data().value("marks").toMap().value("bookmarks").toList();QCOMPARE(bookmarks.size(),1);QCOMPARE(bookmarks.first().toMap().value("title").toString(),QString("Page 1"));QCOMPARE(bookmarks.first().toMap().value("yPt").toDouble(),0.);
        auto *field=visualItem(window->contentItem(),"bookmarkNameField");QVERIFY(field);QTRY_VERIFY(field->hasActiveFocus());QCOMPARE(field->property("selectedText").toString(),QString("Page 1"));
        const auto evidence=qEnvironmentVariable("LYRA_READER_TOOLBAR_EVIDENCE");if(!evidence.isEmpty())QVERIFY(window->grabWindow().save(evidence+"-page-corner-"+appearance+".png"));
        QTest::keyClick(window,Qt::Key_Escape);QTRY_VERIFY(!editor->property("visible").toBool());QTest::mouseMove(window,QPoint(5,5),20);QVERIFY(button->isVisible());
        auto *accessible=QAccessible::queryAccessibleInterface(button);QVERIFY(accessible);QCOMPARE(accessible->text(QAccessible::Name),QString("Edit bookmark on page 1"));
        button->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(window,Qt::Key_Space);QTRY_VERIFY(editor->property("visible").toBool());QCOMPARE(reader->data().value("marks").toMap().value("bookmarks").toList(),bookmarks);
        QTest::keyClick(window,Qt::Key_Escape);QTRY_VERIFY(!editor->property("visible").toBool());
        reader->submit("marks_undo");QTRY_COMPARE(reader->pendingCommands(),0);QTRY_VERIFY(reader->data().value("marks").toMap().value("bookmarks").toList().isEmpty());
        QTest::mouseMove(window,QPoint(5,5),20);QTRY_VERIFY(!button->isVisible());
        QFile cache(reader->data().value("marks").toMap().value("path").toString());QVERIFY(cache.open(QIODevice::Append));QCOMPARE(cache.write("\n"),qint64(1));cache.close();QVERIFY(cache.open(QIODevice::ReadOnly));const auto external=cache.readAll();cache.close();
        QVERIFY(QMetaObject::invokeMethod(hover,"activate"));QTRY_VERIFY(!reader->pendingCommands() && !reader->error().isEmpty());QVERIFY(!editor->property("visible").toBool());QVERIFY(!readerSurfaceForTest(window)->property("operationStatus").toString().isEmpty());QVERIFY(reader->data().value("marks").toMap().value("bookmarks").toList().isEmpty());QVERIFY(cache.open(QIODevice::ReadOnly));QCOMPARE(cache.readAll(),external);
    }

void ReaderChecks::pageCornerBookmarksFollowZoomFacingScrollAndRejectLateOwners() {
        QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign).*"));
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("corner-layout.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",path));
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);window->resize(1200,850);readerSurfaceForTest(window)->setProperty("reduceMotion",true);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==3 && !reader->loading() && !reader->pendingCommands());QVERIFY(settleReaderViewport(window));
        auto *canvas=visualItem(window->contentItem(),"documentCanvas");QVERIFY(canvas);
        for(const QString mode:{QString("Continuous"),QString("Facing")}) {
            QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setPageLayout",Q_ARG(QVariant,mode)));QTRY_COMPARE(reader->pendingCommands(),0);
            for(double zoom:{.25,1.,3.}) {
                readerSurfaceForTest(window)->setProperty("fitting",false);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"changeZoom",Q_ARG(QVariant,zoom),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));
                QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,2),Q_ARG(QVariant,0)));QVERIFY(settleReaderViewport(window));
                QQuickItem *hover=nullptr,*page=nullptr,*button=nullptr;QTRY_VERIFY((hover=visualItem(canvas,"pageBookmarkHover2")) && (page=visualItem(canvas,"pdfPage2")) && (button=visualItem(canvas,"pageBookmarkButton2")));
                QCOMPARE(hover->mapToItem(page,QPointF()),QPointF(page->width()-62,-6));QCOMPARE(hover->size(),QSizeF(60,56));QCOMPARE(button->size(),QSizeF(22,36));
                const auto scene=hover->mapToItem(canvas,QPointF());const auto frame=hover->property("viewportFrame").toRectF();QVERIFY(QLineF(scene,frame.topLeft()).length()<.01);
                const bool intersects=QRectF(scene,hover->size()).intersects(QRectF(QPointF(),canvas->size()));QCOMPARE(hover->property("inViewport").toBool(),intersects);
            }
        }
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setPageLayout",Q_ARG(QVariant,"Continuous")));QTRY_COMPARE(reader->pendingCommands(),0);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"changeZoom",Q_ARG(QVariant,1.),Q_ARG(QVariant,0),Q_ARG(QVariant,0)));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,0),Q_ARG(QVariant,0)));QVERIFY(settleReaderViewport(window));
        QVERIFY(reader->captureAiRegion(0,{{"x",40},{"y",80},{"width",180},{"height",70}},1));QTRY_VERIFY(reader->aiRegion().contains("image_png"));
        auto *card=window->findChild<QObject *>("aiRegionCard");QVERIFY(card);QVERIFY(QMetaObject::invokeMethod(card,"open"));QTRY_VERIFY(reader->aiRegionPaper().contains("rows") && !reader->aiRegionPaper().value("loading").toBool());
        QTRY_VERIFY(visualItem(canvas,"pageBookmarkHover0"));const auto countFlags=[&](auto &&self,QQuickItem *item)->int{int count=item->objectName()=="pageBookmarkHover0";for(auto *child:item->childItems())count+=self(self,child);return count;};QCOMPARE(countFlags(countFlags,canvas),1);
        auto *paper=visualItem(canvas,"pdfPage0");QVERIFY(paper);QCOMPARE(visualItem(canvas,"pageBookmarkHover0")->mapToItem(paper,QPointF()),QPointF(paper->width()-62,-6));
        reader->clearAiRegion();QVERIFY(settleReaderViewport(window));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,0),Q_ARG(QVariant,0)));QVERIFY(settleReaderViewport(window));
        auto *flag=visualItem(canvas,"pageBookmarkHover0");QVERIFY(flag);auto *editor=window->findChild<QObject *>("bookmarkEditor");QVERIFY(editor);QVERIFY(QMetaObject::invokeMethod(flag,"activate"));
        view.workspace.newTab();QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(!editor->property("visible").toBool());QCOMPARE(reader->data().value("marks").toMap().value("bookmarks").toList().size(),1);QVERIFY(!view.workspace.activeReader()->hasUnsavedChanges());
        view.workspace.selectTab(0);QTRY_VERIFY(readerSurfaceForTest(window)->property("currentReader").value<QObject *>()==reader);QVERIFY(settleReaderViewport(window));
        reader->submit("bookmark_create",{{"page",0},{"title","Second bookmark on the same page"}});QTRY_COMPARE(reader->pendingCommands(),0);
        QTRY_VERIFY((flag=visualItem(canvas,"pageBookmarkHover0")));QVERIFY(QMetaObject::invokeMethod(flag,"activate"));QTRY_VERIFY(editor->property("visible").toBool());
        auto *field=visualItem(window->contentItem(),"bookmarkNameField");QVERIFY(field);QCOMPARE(field->property("text").toString(),QString("Page 1"));QVERIFY(QQmlProperty(field,"text").write("Saved corner name"));QVERIFY(QMetaObject::invokeMethod(field,"accepted"));QTRY_VERIFY(!editor->property("visible").toBool());QTRY_COMPARE(reader->pendingCommands(),0);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"saveDocument",Q_ARG(QVariant,false)));QTRY_VERIFY_WITH_TIMEOUT(!reader->pendingCommands() && !reader->hasUnsavedChanges(),15000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));
        ReaderController reopened;reopened.openFile(QUrl::fromLocalFile(path));QTRY_VERIFY(reopened.pageCount()==3 && !reopened.loading() && !reopened.pendingCommands());QCOMPARE(reopened.data().value("marks").toMap().value("bookmarks").toList().first().toMap().value("title").toString(),QString("Saved corner name"));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,2),Q_ARG(QVariant,0)));QVERIFY(settleReaderViewport(window));QTRY_VERIFY((flag=visualItem(canvas,"pageBookmarkHover2")));QVERIFY(QMetaObject::invokeMethod(flag,"activate"));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,0),Q_ARG(QVariant,0)));QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(!editor->property("visible").toBool());QCOMPARE(reader->data().value("marks").toMap().value("bookmarks").toList().last().toMap().value("page").toInt(),2);
    }

void ReaderChecks::pageCornerBookmarksRemainLocalOnReadOnlyPdfKinds_data() {
        QTest::addColumn<QString>("fixture");QTest::newRow("xfa")<<QString("xfa-refusal.pdf");QTest::newRow("signed")<<QString("signed-signature.pdf");
    }

void ReaderChecks::pageCornerBookmarksRemainLocalOnReadOnlyPdfKinds() {
        QFETCH(QString,fixture);QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign).*"));
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("read-only-corner.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/"+fixture,path));QFile pdf(path);QVERIFY(pdf.open(QIODevice::ReadOnly));const auto original=pdf.readAll();pdf.close();
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);readerSurfaceForTest(window)->setProperty("reduceMotion",true);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()>0 && !reader->loading() && !reader->pendingCommands());QVERIFY(settleReaderViewport(window));
        auto *flag=visualItem(window->contentItem(),"pageBookmarkHover0");QVERIFY(flag);QVERIFY(flag->property("contextCurrent").toBool());QVERIFY(QMetaObject::invokeMethod(flag,"activate"));auto *editor=window->findChild<QObject *>("bookmarkEditor");QVERIFY(editor);QTRY_VERIFY(editor->property("visible").toBool());QTRY_COMPARE(reader->pendingCommands(),0);
        QCOMPARE(reader->data().value("marks").toMap().value("bookmarks").toList().size(),1);QVERIFY(pdf.open(QIODevice::ReadOnly));QCOMPARE(pdf.readAll(),original);
    }

void ReaderChecks::bookmarkSidebarKeepsMacRowsAndAnchoredEditor_data() {
        QTest::addColumn<QString>("appearance");QTest::newRow("light")<<QString("light");QTest::newRow("dark")<<QString("dark");
    }

void ReaderChecks::bookmarkSidebarKeepsMacRowsAndAnchoredEditor() {
        QFETCH(QString,appearance);QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign).*"));
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("bookmark-sidebar.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",path));
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);window->resize(1100,800);readerSurfaceForTest(window)->setProperty("appearance",appearance);readerSurfaceForTest(window)->setProperty("reduceMotion",true);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==3 && !reader->loading() && !reader->pendingCommands());
        reader->submit("bookmark_create",{{"page",0},{"title",""},{"yPt",120.}});reader->submit("bookmark_create",{{"page",2},{"title","A long bookmark title with <b>literal text</b> and enough words to occupy two compact lines"},{"yPt",60.}});QTRY_VERIFY(!reader->pendingCommands());QCOMPARE(reader->data().value("marks").toMap().value("bookmarks").toList().size(),2);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showSidebar",Q_ARG(QVariant,"bookmarks")));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,0),Q_ARG(QVariant,0)));QVERIFY(settleReaderViewport(window));auto *list=visualItem(window->contentItem(),"bookmarksSidebar");QVERIFY(list);
        QQmlExpression item(QQmlEngine::contextForObject(list),list,"itemAtIndex(0)");QQuickItem *first=nullptr;QTRY_VERIFY((first=item.evaluate().value<QQuickItem *>()));QVERIFY(!item.hasError());auto *colors=readerSurfaceForTest(window)->property("colors").value<QObject *>();auto *background=first->property("background").value<QQuickItem *>();QVERIFY(colors && background);
        QCOMPARE(background->property("color").value<QColor>(),colors->property("selectedBg").value<QColor>());QCOMPARE(background->property("radius").toDouble(),8.);
        QCOMPARE(first->width(),list->width());
        QCOMPARE(background->mapRectToItem(first,background->boundingRect()),QRectF(8,0,first->width()-16,first->height()));
        QCOMPARE(first->property("leftPadding").toDouble(),18.);QCOMPARE(first->property("rightPadding").toDouble(),18.);
        auto *title=visualItem(first,"bookmarkTitle0"),*page=visualItem(first,"bookmarkPage0"),*flag=visualItem(first,"bookmarkFlag0");QVERIFY(title && page && flag);QCOMPARE(title->property("text").toString(),QString("Page 1"));QCOMPARE(page->property("text").toString(),QString("Page 1"));QCOMPARE(title->property("maximumLineCount").toInt(),2);QCOMPARE(QQmlProperty(title,"font.pixelSize").read().toInt(),13);QCOMPARE(QQmlProperty(title,"font.weight").read().toInt(),int(QFont::Medium));
        QQmlExpression secondItem(QQmlEngine::contextForObject(list),list,"itemAtIndex(1)");auto *second=secondItem.evaluate().value<QQuickItem *>();QVERIFY(second);auto *secondTitle=visualItem(second,"bookmarkTitle1");QVERIFY(secondTitle);QTRY_VERIFY(secondTitle->property("lineCount").toInt()==2);QVERIFY(secondTitle->property("truncated").toBool());
        window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);second->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(window,Qt::Key_Space);QTRY_COMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),2);QVariant location;QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"currentNavigationLocation",Q_RETURN_ARG(QVariant,location)));QCOMPARE(location.toMap().value("anchor").toMap().value("page").toInt(),2);QVERIFY(qAbs(location.toMap().value("anchor").toMap().value("y").toDouble()-60.)<2.);
        first->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(window,Qt::Key_Space);QTRY_COMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),0);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"currentNavigationLocation",Q_RETURN_ARG(QVariant,location)));QVERIFY(qAbs(location.toMap().value("anchor").toMap().value("y").toDouble()-120.)<2.);
        auto *more=visualItem(first,"bookmarkOptions0");QVERIFY(more);window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);more->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(window,Qt::Key_Space);auto *menu=first->findChild<QObject *>("bookmarkOptionsMenu0");QVERIFY(menu);QTRY_VERIFY(menu->property("visible").toBool());
        QStringList names;for(int i=0;i<5;++i){QQmlExpression entry(QQmlEngine::contextForObject(menu),menu,QString("itemAt(%1)").arg(i));auto *action=entry.evaluate().value<QObject *>();QVERIFY(action);if(i!=2)names.append(action->property("text").toString());}QCOMPARE(names,QStringList({"Rename…","Remove Bookmark","Move Up","Move Down"}));
        for(int index:{0,1,3,4}){QQmlExpression entry(QQmlEngine::contextForObject(menu),menu,QString("itemAt(%1)").arg(index));auto *action=entry.evaluate().value<QObject *>();QVERIFY(action);const auto icon=QQmlProperty(action,"icon.source").read().toUrl();QVERIFY(!icon.isEmpty());QVERIFY(QFile::exists(":"+icon.path()));QCOMPARE(QQmlProperty(action,"icon.width").read().toInt(),14);QCOMPARE(QQmlProperty(action,"icon.color").read().value<QColor>(),colors->property("iconPrimary").value<QColor>());QCOMPARE(action->property("implicitHeight").toInt(),30);}
        QVERIFY(menu->setProperty("currentIndex",0));QTest::keyClick(window,Qt::Key_Return);QTRY_VERIFY(!menu->property("visible").toBool());auto *editor=window->findChild<QObject *>("bookmarkEditor");QVERIFY(editor);QTRY_VERIFY(editor->property("visible").toBool());QCOMPARE(editor->property("width").toDouble(),280.);QVERIFY(editor->property("x").toDouble()>=8);QVERIFY(editor->property("x").toDouble()+280<=window->width()-8);
        auto *dialogBackground=editor->property("background").value<QQuickItem *>();QVERIFY(dialogBackground);auto *dialogAccessible=QAccessible::queryAccessibleInterface(dialogBackground->parentItem());QVERIFY(dialogAccessible);QCOMPARE(dialogAccessible->role(),QAccessible::Dialog);QCOMPARE(dialogAccessible->text(QAccessible::Name),QString("Edit Bookmark"));
        QCOMPARE(dialogBackground->property("color").value<QColor>(),colors->property("menuBg").value<QColor>());QCOMPARE(dialogBackground->property("radius").toDouble(),8.);
        QCOMPARE(QQmlProperty(dialogBackground,"border.width").read().toInt(),1);QCOMPARE(QQmlProperty(dialogBackground,"border.color").read().value<QColor>(),colors->property("controlBorder").value<QColor>());
        auto *field=visualItem(window->contentItem(),"bookmarkNameField");QVERIFY(field);QTRY_VERIFY(field->hasActiveFocus());
        QCOMPARE(QQmlProperty(field,"font.pixelSize").read().toInt(),12);QCOMPARE(field->property("leftPadding").toDouble(),9.);QCOMPARE(field->property("topPadding").toDouble(),7.);
        auto *fieldBackground=field->property("background").value<QQuickItem *>();QVERIFY(fieldBackground);QCOMPARE(fieldBackground->property("radius").toDouble(),5.);QCOMPARE(fieldBackground->property("color").value<QColor>(),colors->property("fieldBg").value<QColor>());QCOMPARE(QQmlProperty(fieldBackground,"border.color").read().value<QColor>(),colors->property("focusRing").value<QColor>());
        const auto capture=qEnvironmentVariable("LYRA_READER_TOOLBAR_EVIDENCE");if(!capture.isEmpty())QVERIFY(window->grabWindow().save(capture+"-bookmark-editor-"+appearance+".png"));QVERIFY(QQmlProperty(field,"text").write("  Renamed bookmark \n"));QTest::keyClick(window,Qt::Key_Return);QTRY_VERIFY(!reader->pendingCommands());QTRY_VERIFY(!editor->property("visible").toBool());
        const auto records=reader->data().value("marks").toMap().value("bookmarks").toList();QCOMPARE(records.first().toMap().value("title").toString(),QString("Renamed bookmark"));QCOMPARE(records.first().toMap().value("yPt").toDouble(),120.);
        const auto evidence=qEnvironmentVariable("LYRA_READER_TOOLBAR_EVIDENCE");if(!evidence.isEmpty())QVERIFY(window->grabWindow().save(evidence+"-bookmark-sidebar-"+appearance+".png"));
    }

void ReaderChecks::bookmarkEditorRejectsChangedReadersAndKeepsWriteFailures() {
        QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign).*"));
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("bookmark-owner.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",path));
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);readerSurfaceForTest(window)->setProperty("reduceMotion",true);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==3 && !reader->loading() && !reader->pendingCommands());
        reader->submit("bookmark_create",{{"page",0},{"title","Original name"},{"yPt",120.}});QTRY_VERIFY(!reader->pendingCommands());const auto original=reader->data().value("marks").toMap().value("bookmarks").toList().first();
        const auto open=[&]{return QMetaObject::invokeMethod(readerSurfaceForTest(window),"editBookmark",Q_ARG(QVariant,original),Q_ARG(QVariant,0));};
        window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);QVERIFY(open());auto *popup=window->findChild<QObject *>("bookmarkEditor");QVERIFY(popup);QTRY_VERIFY(popup->property("visible").toBool());auto *field=visualItem(window->contentItem(),"bookmarkNameField");QVERIFY(field);QVERIFY(QQmlProperty(field,"text").write("Not submitted"));
        view.workspace.newTab();QTRY_VERIFY(!popup->property("visible").toBool());QCOMPARE(reader->data().value("marks").toMap().value("bookmarks").toList().first(),original);QVERIFY(!view.workspace.activeReader()->hasUnsavedChanges());
        view.workspace.selectTab(0);QTRY_COMPARE(view.workspace.activeReader(),reader);QVERIFY(open());QTRY_VERIFY(popup->property("visible").toBool());QVERIFY(QQmlProperty(field,"text").write("Stale same URL"));const auto generation=reader->documentGeneration();reader->openFile(QUrl::fromLocalFile(path));QTRY_VERIFY(reader->documentGeneration()!=generation && !reader->loading() && !reader->pendingCommands());QTRY_VERIFY(!popup->property("visible").toBool());QCOMPARE(reader->data().value("marks").toMap().value("bookmarks").toList().first(),original);
        QVERIFY(open());QTRY_VERIFY(popup->property("visible").toBool());QTRY_VERIFY(field->hasActiveFocus());const QString tooLong(4097,'x');QVERIFY(QQmlProperty(field,"text").write(tooLong));QTest::keyClick(window,Qt::Key_Return);QTRY_VERIFY(!reader->pendingCommands() && !reader->error().isEmpty());QVERIFY(popup->property("visible").toBool());QCOMPARE(field->property("text").toString(),tooLong);QCOMPARE(reader->data().value("marks").toMap().value("bookmarks").toList().first(),original);
        reader->dismissError();QVERIFY(QQmlProperty(field,"text").write(QString(QChar(0xfeff))+"Kept BOM"));QCOMPARE(field->property("text").toString(),QString(QChar(0xfeff))+"Kept BOM");QTest::keyClick(window,Qt::Key_Return);QTRY_VERIFY(!reader->pendingCommands() && !popup->property("visible").toBool());
        // Qt 6.10.2's JSON UTF-8 string fast path drops a leading BOM in the read-only
        // QVariant view. Verify durable bytes rather than mistaking that view for storage.
        QFile cache(reader->data().value("marks").toMap().value("path").toString());QVERIFY(cache.open(QIODevice::ReadOnly));const auto durable=cache.readAll();cache.close();QVERIFY(durable.contains(QByteArray::fromHex("efbbbf")+"Kept BOM"));
        const auto renamed=reader->data().value("marks").toMap().value("bookmarks").toList().first();QSignalSpy unchanged(reader,&ReaderController::commandFinished);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"editBookmark",Q_ARG(QVariant,renamed),Q_ARG(QVariant,0)));QTRY_VERIFY(popup->property("visible").toBool());QTest::keyClick(window,Qt::Key_Return);QTRY_VERIFY(!popup->property("visible").toBool());for(const auto &signal:unchanged)QVERIFY(signal[1].toString()!="bookmark_update");QVERIFY(cache.open(QIODevice::ReadOnly));QCOMPARE(cache.readAll(),durable);cache.close();
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"editBookmark",Q_ARG(QVariant,renamed),Q_ARG(QVariant,0)));QTRY_VERIFY(popup->property("visible").toBool());QVERIFY(QQmlProperty(field,"text").write(" "));
        QVERIFY(cache.open(QIODevice::Append));QCOMPARE(cache.write("\n"),qint64(1));cache.close();QVERIFY(cache.open(QIODevice::ReadOnly));const auto external=cache.readAll();cache.close();
        QTest::keyClick(window,Qt::Key_Return);QTRY_VERIFY(!reader->pendingCommands() && !reader->error().isEmpty());QVERIFY(popup->property("visible").toBool());QCOMPARE(field->property("text").toString(),QString(" "));QCOMPARE(reader->data().value("marks").toMap().value("bookmarks").toList().first(),renamed);QVERIFY(cache.open(QIODevice::ReadOnly));QCOMPARE(cache.readAll(),external);QTest::keyClick(window,Qt::Key_Escape);QTRY_VERIFY(!popup->property("visible").toBool());
    }

void ReaderChecks::bookmarkOptionsUseSharedMovesAndUnchangedDoneKeepsTheDocumentClean() {
        QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign).*"));
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("bookmark-options.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",path));NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);readerSurfaceForTest(window)->setProperty("reduceMotion",true);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==3 && !reader->loading() && !reader->pendingCommands());
        reader->submit("bookmark_create",{{"page",0},{"title","First"},{"yPt",120.}});reader->submit("bookmark_create",{{"page",1},{"title","Second"},{"yPt",60.}});QTRY_VERIFY(!reader->pendingCommands());
        const auto records=[&]{return reader->data().value("marks").toMap().value("bookmarks").toList();};const auto initial=records();QCOMPARE(initial.size(),2);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showSidebar",Q_ARG(QVariant,"bookmarks")));QVERIFY(settleReaderViewport(window));window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);
        const auto menuAt=[&](int index)->QObject *{auto *button=visualItem(window->contentItem(),"bookmarkOptions"+QString::number(index));if(!button)return nullptr;button->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(window,Qt::Key_Space);return button->findChild<QObject *>("bookmarkOptionsMenu"+QString::number(index));};
        auto *menu=menuAt(0);QVERIFY(menu);QTRY_VERIFY(menu->property("visible").toBool());QVERIFY(menu->setProperty("currentIndex",3));QTest::keyClick(window,Qt::Key_Return);QTRY_VERIFY(!reader->pendingCommands());QCOMPARE(records(),initial);
        reader->submit("marks_undo");QTRY_VERIFY(!reader->pendingCommands());QCOMPARE(records(),QVariantList{initial.first()});reader->submit("marks_redo");QTRY_VERIFY(!reader->pendingCommands());QCOMPARE(records(),initial);QVERIFY(settleReaderViewport(window));
        menu=menuAt(0);QVERIFY(menu);QTRY_VERIFY(menu->property("visible").toBool());QVERIFY(menu->setProperty("currentIndex",4));QTest::keyClick(window,Qt::Key_Return);QTRY_VERIFY(!reader->pendingCommands());QCOMPARE(records(),QVariantList({initial.last(),initial.first()}));reader->submit("marks_undo");QTRY_VERIFY(!reader->pendingCommands());QCOMPARE(records(),initial);QVERIFY(settleReaderViewport(window));
        menu=menuAt(0);QVERIFY(menu);QTRY_VERIFY(menu->property("visible").toBool());QVERIFY(menu->setProperty("currentIndex",1));QTest::keyClick(window,Qt::Key_Return);QTRY_VERIFY(!reader->pendingCommands());QCOMPARE(records(),QVariantList{initial.last()});reader->submit("marks_undo");QTRY_VERIFY(!reader->pendingCommands());QCOMPARE(records(),initial);
        auto *save=window->findChild<QObject *>("saveDocumentAction");QVERIFY(save);QVERIFY(QMetaObject::invokeMethod(save,"trigger"));QTRY_VERIFY_WITH_TIMEOUT(!reader->pendingCommands() && !reader->hasUnsavedChanges(),15000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));
        const auto clean=reader->data().value("marks").toMap();const auto first=records().first();QSignalSpy finished(reader,&ReaderController::commandFinished);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"editBookmark",Q_ARG(QVariant,first),Q_ARG(QVariant,0)));auto *editor=window->findChild<QObject *>("bookmarkEditor");QVERIFY(editor);QTRY_VERIFY(editor->property("visible").toBool());auto *field=visualItem(window->contentItem(),"bookmarkNameField");QVERIFY(field);QTRY_VERIFY(field->hasActiveFocus());QTest::keyClick(window,Qt::Key_Return);QTRY_VERIFY(!editor->property("visible").toBool());QVERIFY(!reader->hasUnsavedChanges());QCOMPARE(reader->data().value("marks").toMap().value("can_undo"),clean.value("can_undo"));for(const auto &signal:finished)QVERIFY(signal[1].toString()!="bookmark_update");
        auto *anchor=visualItem(window->contentItem(),"pageNumber");QVERIFY(anchor);QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"editBookmarkAt",Q_ARG(QVariant,first),Q_ARG(QVariant,0),Q_ARG(QVariant,QVariant::fromValue(anchor))));QTRY_VERIFY(editor->property("visible").toBool());auto *background=editor->property("background").value<QQuickItem *>();QVERIFY(background);QCOMPARE(background->window(),window);
        const auto inBounds=[&]{const auto b=background->mapRectToScene(background->boundingRect());return b.left()>=7.9 && b.right()<=window->width()-7.9 && b.top()>=7.9 && b.bottom()<=window->height()-7.9;};
        const auto boundsMessage=[&]{return QString("Popup %1,%2 %3x%4 in window %5x%6").arg(background->mapToScene({0,0}).x()).arg(background->mapToScene({0,0}).y()).arg(background->width()).arg(background->height()).arg(window->width()).arg(window->height());};
        QTRY_VERIFY2(inBounds(),qPrintable("Initial bottom anchor: "+boundsMessage()));
        window->resize(700,480);
        QTRY_VERIFY2(inBounds(),qPrintable("After resize: "+boundsMessage()));QTRY_VERIFY(field->hasActiveFocus());
        const auto beforeHeight=editor->property("height").toDouble();QVERIFY(QQmlProperty(field,"text").write(QString(4097,'x')));QTest::keyClick(window,Qt::Key_Return);QTRY_VERIFY(!reader->pendingCommands() && !reader->error().isEmpty());QVERIFY(editor->property("visible").toBool());QTRY_VERIFY(editor->property("height").toDouble()>beforeHeight);QTRY_VERIFY(inBounds());
        const auto capture=qEnvironmentVariable("LYRA_READER_TOOLBAR_EVIDENCE");if(!capture.isEmpty())QVERIFY(window->grabWindow().save(capture+"-bookmark-error-bounds.png"));QTest::keyClick(window,Qt::Key_Escape);QTRY_VERIFY(!editor->property("visible").toBool());QVERIFY(!reader->hasUnsavedChanges());
    }

void ReaderChecks::primaryCategoriesDoNotFollowDocumentDrawers() {
        QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign).*"));
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);window->resize(2000,900);readerSurfaceForTest(window)->setProperty("reduceMotion",true);
        view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());QVERIFY(settleReaderViewport(window));
        auto *categories=visualItem(window->contentItem(),"primaryCategoryTools");QVERIFY(categories);
        const auto center=[&]{return categories->mapToScene(QPointF(categories->width()/2,0)).x();};const auto initial=center();
        for(const auto &state:{QPair<bool,bool>{false,false},{true,true},{false,true},{true,false}}) {
            readerSurfaceForTest(window)->setProperty("sidebarVisible",state.first);readerSurfaceForTest(window)->setProperty("searchVisible",state.second);QVERIFY(settleReaderViewport(window));
            QTRY_VERIFY2(qAbs(center()-initial)<1.01,qPrintable(QString("Category center moved from %1 to %2 with document drawers").arg(initial).arg(center())));
        }
    }

void ReaderChecks::primaryCategoryBoundsFollowZoomDividerAndSearch() {
        QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign).*"));
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);readerSurfaceForTest(window)->setProperty("reduceMotion",true);
        view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());
        for(int width:{700,849,850,999,1000,1200,1600,2000}) {
            window->resize(width,850);QVERIFY(settleReaderViewport(window));
            auto *categories=visualItem(window->contentItem(),"primaryCategoryTools"),*space=visualItem(window->contentItem(),"primaryCategorySpace"),*divider=visualItem(window->contentItem(),"primaryZoomDivider"),*search=visualItem(window->contentItem(),width<850?"searchButton":"searchField");QVERIFY(categories && space && divider && search && search->isVisible());
            const auto actual=categories->mapRectToScene(categories->boundingRect()),available=space->mapRectToScene(space->boundingRect());
            QVERIFY(actual.left()>=available.left()-.5 && actual.right()<=available.right()+.5);
            const auto center=(divider->mapToScene(QPointF(divider->width(),0)).x()+search->mapToScene(QPointF()).x())/2;
            if(center-actual.width()/2>=available.left() && center+actual.width()/2<=available.right())QVERIFY2(qAbs(center-actual.center().x())<1.01,qPrintable(QString("Width %1: category %2 vs divider/search %3").arg(width).arg(actual.center().x()).arg(center)));
        }
    }

void ReaderChecks::toolbarHierarchyAndLyraToolsMatchMac() {
        QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:).*"));
        NativeCorpus::Viewer view;QVERIFY(view.window);
        view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));
        auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());
        readerSurfaceForTest(view.window)->setProperty("reduceMotion",true);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"setSecondaryRow",Q_ARG(QVariant,"lyra"),Q_ARG(QVariant,false)));
        const QStringList primary{"annotateButton","editPdfButton","fillSignButton","exportButton","lyraButton"};
        const QStringList secondary{"lyraRegionTool","lyraWorkspacesummary","lyraWorkspacetranslation","lyraWorkspacechat","lyraReadingNotes"};
        const QStringList icons{"interleaf","summary","translation","chat","note"};
        for(int width:{1600,1200,700}) {
            view.window->setWidth(width);QTest::qWait(120);
            auto *reading=visualItem(view.window->contentItem(),"readingArea");
            auto *categories=visualItem(view.window->contentItem(),"primaryCategoryTools");
            QVERIFY(reading && categories);
            double previous=-1;
            for(const auto &name:primary) {
                auto *button=visualItem(view.window->contentItem(),name);QVERIFY(button && button->isVisible());
                const auto frame=button->mapRectToScene(button->boundingRect());
                QVERIFY(frame.left()>previous && frame.left()>=0 && frame.right()<=width);previous=frame.left();
                const auto font=qvariant_cast<QFont>(button->property("font"));QCOMPARE(font.pixelSize(),14);QCOMPARE(font.weight(),QFont::Medium);
            }
            previous=-1;
            for(int i=0;i<secondary.size();++i) {
                auto *button=visualItem(view.window->contentItem(),secondary[i]);QVERIFY(button && button->isVisible());
                const auto frame=button->mapRectToScene(button->boundingRect());
                QVERIFY(frame.left()>previous && frame.left()>=0 && frame.right()<=width);previous=frame.left();
                QCOMPARE(button->property("symbol").toString(),icons[i]);
                const auto font=qvariant_cast<QFont>(button->property("font"));QCOMPARE(font.pixelSize(),12);QCOMPARE(font.weight(),QFont::Normal);
            }
            if(width==1600) {
                auto *divider=visualItem(view.window->contentItem(),"primaryZoomDivider"),*search=visualItem(view.window->contentItem(),"searchField");QVERIFY(divider && search);
                const auto center=(divider->mapToScene(QPointF(divider->width(),0)).x()+search->mapToScene(QPointF()).x())/2;
                const auto actual=categories->mapToScene(QPointF(categories->width()/2,0)).x();
                QVERIFY2(qAbs(center-actual)<1.01,qPrintable(QString("Toolbar center %1, divider/search center %2").arg(actual).arg(center)));
                const auto capture=qEnvironmentVariable("LYRA_READER_TOOLBAR_EVIDENCE");
                if(!capture.isEmpty())QVERIFY(view.window->grabWindow().save(capture+".png"));
            }
        }
        QCOMPARE(visualItem(view.window->contentItem(),"lyraButton")->property("symbol").toString(),QString("lyra-quill"));
        for(const auto &entry:{QPair<const char *,const char *>{"lyra-quill","LyraAIIcon"},QPair<const char *,const char *>{"interleaf","LyraReader-Interleaf"}}) {
            QFile bundled(QString("%1/icons/%2.svg").arg(":",entry.first));
            QFile mac(root+"/apps/macos/Support/"+entry.second+".svg");
            QVERIFY(bundled.open(QIODevice::ReadOnly));QVERIFY(mac.open(QIODevice::ReadOnly));QCOMPARE(bundled.readAll(),mac.readAll());
        }
    }

void ReaderChecks::thumbnailInsetsPreservePageEdgesAspectAndScreenDensity() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("thumbnail-edge-bands.pdf");
        {QPdfWriter pdf(path);pdf.setResolution(72);pdf.setPageSize(QPageSize(QSizeF(400,500),QPageSize::Point));pdf.setPageMargins(QMarginsF(0,0,0,0));
            QPainter painter(&pdf);QVERIFY(painter.isActive());painter.fillRect(QRectF(0,0,400,500),Qt::white);
            painter.fillRect(QRectF(0,50,5,150),Qt::red);painter.fillRect(QRectF(395,50,5,150),Qt::blue);
            painter.fillRect(QRectF(50,495,150,5),Qt::green);}
        NativeCorpus::Viewer view;QVERIFY(view.window);readerSurfaceForTest(view.window)->setProperty("reduceMotion",true);readerSurfaceForTest(view.window)->setProperty("paperAppearance","original");
        view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());
        QQuickItem *raster=nullptr;
        QTRY_VERIFY((raster=visualItem(view.window->contentItem(),"thumbnailRaster0")) && raster->property("refined").toBool() && raster->property("texturesReady").toBool());
        QTest::qWait(80);const auto frame=view.window->grabWindow();QVERIFY(!frame.isNull());
        const auto rect=raster->mapRectToScene(raster->boundingRect());const double sx=double(frame.width())/view.window->width(),sy=double(frame.height())/view.window->height();
        const auto crop=frame.copy(QRect(qFloor(rect.x()*sx),qFloor(rect.y()*sy),qCeil(rect.width()*sx),qCeil(rect.height()*sy)));
        int red=0,blue=0,green=0;
        for(int y=0;y<crop.height();++y)for(int x=0;x<crop.width();++x) {
            const auto c=crop.pixelColor(x,y);
            if(c.red()>c.green()+60 && c.red()>c.blue()+60)++red;
            if(c.blue()>c.green()+60 && c.blue()>c.red()+60)++blue;
            if(c.green()>c.blue()+60 && c.green()>c.red()+60)++green;
        }
        qInfo()<<"Thumbnail edge bands"<<red<<blue<<green;
        QVERIFY(red>10);QVERIFY2(blue>10,"The right page edge was cropped by the thumbnail inset");
        QVERIFY2(green>10,"The bottom page edge was cropped by the thumbnail inset");
        QVERIFY(qAbs(raster->width()/400-raster->height()/500)<.000001);
        const double density=raster->width()/400*view.window->effectiveDevicePixelRatio();
        QTRY_VERIFY(!reader->cachedPage(0,density,true).isNull());
        QVERIFY(!reader->hasUnsavedChanges());
    }

void ReaderChecks::tabAddReturnsHomeWithoutOpeningAFilePickerOrLosingTheReader() {
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);
        view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/multipage.pdf"));
        auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==3 && !reader->pendingCommands());QVERIFY(settleReaderViewport(window));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"navigate",Q_ARG(QVariant,1),Q_ARG(QVariant,75)));QVERIFY(settleReaderViewport(window));
        reader->setEditDraft("forms",QVariantMap{{"synthetic","Keep this tab's draft"}});
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"saveReadingPosition"));const auto position=view.workspace.viewState(reader);
        const auto document=reader->documentHandle();const auto source=reader->renderSource();const auto generation=reader->documentGeneration();
        const auto tabs=view.workspace.tabs();QSignalSpy reset(reader,&ReaderController::documentReset);
        auto *add=visualItem(window->contentItem(),"openPdfTabButton");auto *picker=window->findChild<QObject *>("documentOpenDialog");QVERIFY(add && picker);
        QVERIFY(QMetaObject::invokeMethod(add,"clicked"));
        QVERIFY2(!picker->property("visible").toBool(),"New Tab returns Home; opening the picker remains an explicit Home/Open command");
        QTRY_COMPARE(readerSurfaceForTest(window)->property("currentReader").value<ReaderController *>()->pageCount(),0);
        QCOMPARE(view.workspace.activeIndex(),-1);QCOMPARE(view.workspace.tabs(),tabs);QCOMPARE(reset.count(),0);
        QCOMPARE(reader->documentHandle(),document);QCOMPARE(reader->renderSource(),source);QCOMPARE(reader->documentGeneration(),generation);
        QCOMPARE(reader->editDrafts().value("forms").toMap().value("synthetic").toString(),QString("Keep this tab's draft"));
        auto *home=view.workspace.activeReader();QVERIFY(home!=reader);QVERIFY(!home->hasEditDrafts());
        QVERIFY(QMetaObject::invokeMethod(add,"clicked"));QCOMPARE(view.workspace.activeReader(),home);QCOMPARE(view.workspace.tabs(),tabs);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"selectReaderTab",Q_ARG(QVariant,0),Q_ARG(QVariant,false)));QCOMPARE(view.workspace.activeReader(),reader);QVERIFY(settleReaderViewport(window));
        QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),1);QVERIFY(qAbs(view.workspace.viewState(reader).value("offset").toDouble()-position.value("offset").toDouble())<3);
        reader->setEditDraft("forms",{});
    }

void ReaderChecks::homeAndTabsKeepPageOperationTargetsWithTheirReader_data() {
        QTest::addColumn<bool>("restoring");QTest::newRow("settled")<<false;QTest::newRow("viewport-restoring")<<true;
    }

void ReaderChecks::homeAndTabsKeepPageOperationTargetsWithTheirReader() {
        QFETCH(bool,restoring);
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto firstPath=scratch.filePath("first.pdf"),secondPath=scratch.filePath("second.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",firstPath));QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",secondPath));
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);
        view.workspace.openFile(QUrl::fromLocalFile(firstPath));auto *first=view.workspace.activeReader();QTRY_VERIFY(first->pageCount()==3 && !first->pendingCommands());QVERIFY(settleReaderViewport(window));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"saveReadingPosition"));auto priorViewport=view.workspace.viewState(first);
        readerSurfaceForTest(window)->setProperty("selectedPages",QVariantList{0,2});
        if(restoring)readerSurfaceForTest(window)->setProperty("positionRestoring",true);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showHome",Q_ARG(QVariant,false)));
        if(restoring) {
            auto preserved=view.workspace.viewState(first);preserved.remove("pageSelection");preserved.remove("pageSelectionDocument");priorViewport.remove("pageSelection");priorViewport.remove("pageSelectionDocument");QCOMPARE(preserved,priorViewport);
        }
        view.workspace.openFile(QUrl::fromLocalFile(secondPath));auto *second=view.workspace.activeReader();QTRY_VERIFY(second->pageCount()==1 && !second->pendingCommands());QVERIFY(settleReaderViewport(window));
        QVERIFY2(readerSurfaceForTest(window)->property("selectedPages").toList().isEmpty(),"A new document must not inherit another tab's page-operation target");
        QVERIFY(readerSurfaceForTest(window)->property("operationStatus").toString()!=QString("Drag in a PDF, or press Ctrl+O to open a document"));
        readerSurfaceForTest(window)->setProperty("selectedPages",QVariantList{0});
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showHome",Q_ARG(QVariant,false)));
        view.workspace.selectTab(0);QVERIFY(settleReaderViewport(window));QCOMPARE(view.workspace.activeReader(),first);QCOMPARE(readerSurfaceForTest(window)->property("selectedPages").toList(),QVariantList({0,2}));
        view.workspace.selectTab(1);QVERIFY(settleReaderViewport(window));QCOMPARE(view.workspace.activeReader(),second);QCOMPARE(readerSurfaceForTest(window)->property("selectedPages").toList(),QVariantList({0}));
    }

void ReaderChecks::freshReadersRestorePositionWithoutInheritingPageOperationTargets_data() {
        QTest::addColumn<QString>("filename");
        QTest::newRow("ascii") << QStringLiteral("transient-page-targets.pdf");
        QTest::newRow("unicode-and-percent") << QString::fromUtf8("legacy 中文 % targets.pdf");
    }

void ReaderChecks::freshReadersRestorePositionWithoutInheritingPageOperationTargets() {
        QFETCH(QString,filename);
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath(filename);QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",path));
        NativeCorpus::Viewer first;QVERIFY(first.window);QSettings settings;first.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=first.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==3 && !reader->pendingCommands());QVERIFY(settleReaderViewport(first.window));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(first.window),"navigate",Q_ARG(QVariant,1),Q_ARG(QVariant,50)));QVERIFY(settleReaderViewport(first.window));readerSurfaceForTest(first.window)->setProperty("selectedPages",QVariantList{0,2});QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(first.window),"saveReadingPosition"));
        QCOMPARE(first.workspace.viewState(reader).value("pageSelection").toList(),QVariantList({0,2}));
        // Saved positions now live in the shared identity store next to the settings file rather
        // than under QSettings' path-hashed keys.
        const auto storePath=QFileInfo(settings.fileName()).dir().absoluteFilePath(QFileInfo(settings.fileName()).completeBaseName()+QStringLiteral("-reading-positions.json"));
        QFile store(storePath);QVERIFY(store.open(QIODevice::ReadOnly));const auto stored=QJsonDocument::fromJson(store.readAll()).object();store.close();
        const auto identity=reader->data().value("document_identity").toMap();
        const auto primary=QStringLiteral("readingPosition:v2:document:")+identity.value("document_id").toString();
        const auto entries=stored.value("entries").toObject();
        QVERIFY2(entries.contains(primary),"the position is stored under the engine DocumentId");
        const auto payload=QJsonDocument::fromJson(entries.value(primary).toObject().value("text").toString().toUtf8()).object();
        QVERIFY(!payload.contains("pageSelection") && !payload.contains("pageSelectionDocument"));
        // Previously written transient fields in the historical key must not become a fresh
        // reader's target; the migration adopts the position but the shell drops the targets.
        QVariantMap durable{{"page",1},{"fitting",false},{"zoom",1},{"pageSelection",QVariantList{0,2}},{"pageSelectionDocument",reader->fileUrl().toString()}};
        const auto legacyKey=QStringLiteral("reader/positions/")+QString::fromLatin1(QCryptographicHash::hash(QUrl::fromLocalFile(path).toEncoded(),QCryptographicHash::Sha256).toHex());
        settings.setValue(legacyKey,durable);settings.sync();QCOMPARE(settings.status(),QSettings::NoError);
        QVERIFY(QFile::remove(storePath));
        NativeCorpus::Viewer second;QVERIFY(second.window);second.workspace.openFile(QUrl::fromLocalFile(path));auto *fresh=second.workspace.activeReader();QTRY_VERIFY(fresh->pageCount()==3 && !fresh->pendingCommands());QVERIFY(settleReaderViewport(second.window));
        QCOMPARE(readerSurfaceForTest(second.window)->property("currentPage").toInt(),1);QVERIFY(readerSurfaceForTest(second.window)->property("selectedPages").toList().isEmpty());QCOMPARE(readerSurfaceForTest(first.window)->property("selectedPages").toList(),QVariantList({0,2}));QVERIFY(!reader->hasUnsavedChanges() && !fresh->hasUnsavedChanges());
    }

void ReaderChecks::savedPageOperationTargetsRejectInvalidOrForeignSettings_data() {
        QTest::addColumn<QVariant>("pages");QTest::addColumn<bool>("sameDocument");QTest::addColumn<bool>("valid");
        QTest::newRow("valid")<<QVariant(QVariantList{0,2})<<true<<true;
        QTest::newRow("legacy")<<QVariant()<<true<<true;
        QTest::newRow("wrong-type")<<QVariant(QString("0,2"))<<true<<false;
        QTest::newRow("array-like-map")<<QVariant(QVariantMap{{"0",0},{"length",1}})<<true<<false;
        QTest::newRow("outside")<<QVariant(QVariantList{0,3})<<true<<false;
        QTest::newRow("fractional")<<QVariant(QVariantList{.5})<<true<<false;
        QTest::newRow("duplicate")<<QVariant(QVariantList{1,1})<<true<<false;
        QTest::newRow("other-document")<<QVariant(QVariantList{0})<<false<<false;
    }

void ReaderChecks::savedPageOperationTargetsRejectInvalidOrForeignSettings() {
        QFETCH(QVariant,pages);QFETCH(bool,sameDocument);QFETCH(bool,valid);
        NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/multipage.pdf"));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==3 && !reader->pendingCommands());QVERIFY(settleReaderViewport(view.window));
        QVariantMap state{{"page",1},{"fitting",false},{"zoom",1},{"pageSelectionDocument",sameDocument?reader->fileUrl().toString():QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf").toString()}};
        if(pages.isValid())state.insert("pageSelection",pages);
        view.workspace.saveViewState(reader,state);readerSurfaceForTest(view.window)->setProperty("operationStatus",QString{});
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"restorePosition"));QVERIFY(settleReaderViewport(view.window));
        QCOMPARE(readerSurfaceForTest(view.window)->property("selectedPages").toList(),valid && pages.isValid()?pages.toList():QVariantList{});
        QCOMPARE(readerSurfaceForTest(view.window)->property("operationStatus").toString().contains("Saved page selection could not be restored"),!valid);
        QVERIFY(!reader->hasUnsavedChanges());
    }

void ReaderChecks::homeContentTransitionKeepsFailedAndLateDrafts_data() {
        QTest::addColumn<QString>("route");
        for(const auto *route:{"apply","failure","late"})QTest::newRow(route)<<QString::fromLatin1(route);
    }

void ReaderChecks::homeContentTransitionKeepsFailedAndLateDrafts() {
        QFETCH(QString,route);QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("home-content.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_VERIFY(reader->pageCount()==1 && !reader->pendingCommands());QVERIFY(settleReaderViewport(window));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setSecondaryRow",Q_ARG(QVariant,"edit"),Q_ARG(QVariant,false)));QTRY_COMPARE(reader->pendingCommands(),0);
        QVariantMap item;for(const auto &value:reader->data().value("content_objects").toMap().value("items").toList())if(value.toMap().value("can_edit_text").toBool()){item=value.toMap();break;}QVERIFY(!item.isEmpty());
        auto *editor=window->findChild<QObject *>("contentEditing");auto *add=visualItem(window->contentItem(),"openPdfTabButton");QVERIFY(editor && add);
        QVERIFY(QMetaObject::invokeMethod(editor,"editText",Q_ARG(QVariant,item),Q_ARG(QVariant,0)));
        QVERIFY(QMetaObject::invokeMethod(editor,"changeText",Q_ARG(QVariant,"Home keeps the edited text")));
        const QVariant style=QVariantMap{{"font",route=="failure"?"NoSuchPdfFont":"Helvetica"},{"size",12}};
        QVERIFY(QMetaObject::invokeMethod(editor,"changeStyle",Q_ARG(QVariant,style)));QVERIFY(reader->hasEditDrafts());
        QVERIFY(QMetaObject::invokeMethod(add,"clicked"));QCOMPARE(view.workspace.activeReader(),reader);
        if(route=="late")QVERIFY(QMetaObject::invokeMethod(editor,"changeText",Q_ARG(QVariant,"Late words remain in this tab")));
        QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);
        if(route=="apply") {
            QTRY_COMPARE(view.workspace.activeIndex(),-1);QVERIFY(!reader->hasEditDrafts());QVERIFY(reader->hasUnsavedChanges());
            view.workspace.selectTab(0);reader->requestText(0);QTRY_COMPARE(reader->pendingCommands(),0);
            QVERIFY(reader->textPages().value("0").toMap().value("text").toString().contains("Home keeps the edited text"));
        } else {
            QCOMPARE(view.workspace.activeReader(),reader);QCOMPARE(readerSurfaceForTest(window)->property("secondaryRow").toString(),QString("edit"));QVERIFY(reader->hasEditDrafts());
            const auto draft=reader->editDrafts().value("content").toMap();
            QCOMPARE(draft.value("command").toMap().value("ReplaceText").toMap().value("text").toString(),route=="late"?QString("Late words remain in this tab"):QString("Home keeps the edited text"));
            if(route=="failure")QVERIFY(!draft.value("error").toString().isEmpty());
            else QVERIFY(!editor->property("canCommit").toBool());
        }
        QVERIFY(!window->findChild<QObject *>("documentOpenDialog")->property("visible").toBool());
    }

void ReaderChecks::homeKeepsItsSurfaceWhileParkedTabsCloseAndOpen() {
        QTest::failOnWarning(QRegularExpression(".*(TypeError:|ReferenceError:).*"));
        NativeCorpus::Viewer view;QVERIFY(view.window);const auto first=QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"),second=QUrl::fromLocalFile(root+"/tests/fixtures/multipage.pdf");
        view.workspace.openFile(first);QPointer<ReaderController> reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==1 && !reader->pendingCommands());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"showHome",Q_ARG(QVariant,false)));auto *home=view.workspace.activeReader();QVERIFY(home!=reader);
        view.workspace.openFile(first);QCOMPARE(view.workspace.activeReader(),reader.data());QCOMPARE(view.workspace.tabs().size(),1);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"showHome",Q_ARG(QVariant,false)));view.workspace.openFile(second);auto *other=view.workspace.activeReader();QTRY_VERIFY(other->pageCount()==3 && !other->pendingCommands());QCOMPARE(view.workspace.tabs().size(),2);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"showHome",Q_ARG(QVariant,false)));QCOMPARE(view.workspace.activeReader(),home);
        view.workspace.closeTab(0);QTRY_VERIFY(reader.isNull());QCOMPARE(view.workspace.activeIndex(),-1);QCOMPARE(view.workspace.activeReader(),home);QCOMPARE(view.workspace.tabs().size(),1);
        view.workspace.closeTab(0);QCOMPARE(view.workspace.activeIndex(),-1);QVERIFY(view.workspace.tabs().isEmpty());QCOMPARE(view.workspace.activeReader(),home);
        view.window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),view.window);QTRY_VERIFY(readerSurfaceForTest(view.window)->property("documentKeysEnabled").toBool());
        QTest::keyClick(view.window,Qt::Key_Tab,Qt::ControlModifier);QTest::qWait(20);QCOMPARE(view.workspace.activeReader(),home);
        for(double invalid:{std::numeric_limits<double>::quiet_NaN(),.5})QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"selectReaderTab",Q_ARG(QVariant,invalid),Q_ARG(QVariant,false)));
        view.workspace.openFile(first);QTRY_COMPARE(view.workspace.activeReader()->pageCount(),1);QCOMPARE(view.workspace.tabs().size(),1);QCOMPARE(view.workspace.activeIndex(),0);
    }

void ReaderChecks::movingTabsToAndFromHomePreservesEveryDocumentOwner() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto first=scratch.filePath("source.pdf"),second=scratch.filePath("target.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",first));QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",second));
        NativeCorpus::Viewer origin,target;QVERIFY(origin.window && target.window);origin.workspace.openFile(QUrl::fromLocalFile(first));target.workspace.openFile(QUrl::fromLocalFile(second));auto *reader=origin.workspace.activeReader();QPointer<ReaderController> parked=target.workspace.activeReader();
        QTRY_VERIFY(reader->pageCount()==1 && parked->pageCount()==3 && !reader->pendingCommands() && !parked->pendingCommands());QVERIFY(settleReaderViewport(origin.window));QVERIFY(settleReaderViewport(target.window));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(target.window),"showHome",Q_ARG(QVariant,false)));auto *home=target.workspace.activeReader();QCOMPARE(target.workspace.activeIndex(),-1);
        const auto handle=parked->documentHandle();const auto reason=origin.workspace.transferActiveTabTo(&target.workspace);QVERIFY2(reason.isEmpty(),qPrintable(reason));
        QCOMPARE(target.workspace.activeReader(),reader);QCOMPARE(target.workspace.tabs().size(),2);QVERIFY(parked);QCOMPARE(parked->documentHandle(),handle);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(target.window),"showHome",Q_ARG(QVariant,false)));QCOMPARE(target.workspace.activeReader(),home);
        const auto back=target.workspace.transferTabTo(&origin.workspace,reader,nullptr);QVERIFY2(back.isEmpty(),qPrintable(back));QCOMPARE(target.workspace.activeReader(),home);QCOMPARE(target.workspace.activeIndex(),-1);QCOMPARE(target.workspace.tabs().size(),1);QCOMPARE(origin.workspace.activeReader(),reader);
        QVERIFY(settleReaderViewport(origin.window));
        const auto last=target.workspace.transferTabTo(&origin.workspace,parked,nullptr);QVERIFY2(last.isEmpty(),qPrintable(last));QVERIFY(target.workspace.tabs().isEmpty());QCOMPARE(target.workspace.activeReader(),home);QCOMPARE(target.workspace.activeIndex(),-1);QVERIFY(parked);
    }

void ReaderChecks::homeRejectsReentrantReaderChanges() {
        NativeCorpus::Viewer view;QVERIFY(view.window);view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));QTRY_COMPARE(view.workspace.activeReader()->pageCount(),1);view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/multipage.pdf"));QTRY_COMPARE(view.workspace.activeReader()->pageCount(),3);view.workspace.selectTab(0);
        bool reentered=false;const auto connection=connect(&view.workspace,&WorkspaceController::activeReaderAboutToChange,this,[&]{if(!reentered){reentered=true;view.workspace.showHome();view.workspace.selectTab(1);}});
        view.workspace.showHome();disconnect(connection);QVERIFY(reentered);QCOMPARE(view.workspace.activeIndex(),1);QCOMPARE(view.workspace.activeReader()->pageCount(),3);
    }

void ReaderChecks::homeTransitionAllowsSynchronousWindowOwnerRetirement_data() {
        QTest::addColumn<QString>("phase");QTest::newRow("preview")<<QString("preview");QTest::newRow("about-to-change")<<QString("about");
    }

void ReaderChecks::homeTransitionAllowsSynchronousWindowOwnerRetirement() {
        QFETCH(QString,phase);QPointer<WorkspaceController> owner(new WorkspaceController);
        const auto cleanup=qScopeGuard([&]{if(owner)delete owner.data();});
        owner->openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));QTRY_VERIFY(owner->activeReader()->pageCount()==1 && !owner->activeReader()->pendingCommands());
        const auto retire=[&]{delete owner.data();};
        const auto connection=phase=="preview" ? connect(owner->preview(),&PreviewController::changed,this,retire)
            : connect(owner,&WorkspaceController::activeReaderAboutToChange,this,retire);
        owner->showHome();disconnect(connection);QVERIFY(owner.isNull());
    }

void ReaderChecks::activeTabCornersRevealTheStripBackground() {
    NativeCorpus::Viewer view;
    QVERIFY(view.window);
    view.workspace.openFile(QUrl::fromLocalFile(root + "/tests/fixtures/text-page.pdf"));
    auto *reader = view.workspace.activeReader();
    QTRY_VERIFY(reader->pageCount() == 1 && !reader->pendingCommands());
    auto *tab = visualItem(view.window->contentItem(), "readerTab0");
    QVERIFY(tab && tab->property("emphasized").toBool());
    auto *pane = readerSurfaceForTest(view.window);
    QImage frame;
    const auto at = [&](qreal x, qreal y) {
        if (frame.isNull()) return QColor();
        const auto point = tab->mapToScene(QPointF(x, y));
        const QPoint px(qFloor(point.x() * frame.width() / view.window->width()),
                        qFloor(point.y() * frame.height() / view.window->height()));
        return frame.rect().contains(px) ? frame.pixelColor(px) : QColor();
    };
    for (const auto &theme : {"light", "dark"}) {
        QVERIFY(pane->setProperty("appearance", QString::fromLatin1(theme)));
        auto *colors = pane->property("colors").value<QObject *>();
        QVERIFY(colors);
        const auto strip = colors->property("tabbarBg").value<QColor>();
        const auto fill = colors->property("raisedBg").value<QColor>();
        QVERIFY(strip.isValid() && fill.isValid() && fill != strip);
        const auto painted = [&] {
            frame = view.window->grabWindow();
            return at(12, 3).rgba() == fill.rgba() && at(-3, 1).rgba() == strip.rgba();
        };
        QTRY_VERIFY(painted());
        QCOMPARE(at(.5, .5).name(), strip.name());
        QCOMPARE(at(tab->width() - .5, .5).name(), strip.name());
        QCOMPARE(at(1, tab->height() - 4).name(), fill.name());
        QCOMPARE(at(tab->width() - 1, tab->height() - 4).name(), fill.name());
    }
}

void ReaderChecks::tabAddButtonFollowsTheLastTabInScrollableContent() {
        NativeCorpus::Viewer view;QVERIFY(view.window);
        view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));
        QTRY_COMPARE(view.workspace.activeReader()->pageCount(),1);
        auto *strip=visualItem(view.window->contentItem(),"tabStrip");QVERIFY(strip);
        for(int count:{1,2,8}) {
            while(view.workspace.tabs().size()<count)view.workspace.newTab();
            for(int width:{1600,700}) {
                view.window->setWidth(width);
                QTRY_COMPARE(view.window->width(),width);
                QTRY_VERIFY(strip->width()>width-120 && strip->width()<=width);
                QTRY_COMPARE(view.workspace.activeIndex(),count-1);
                // The strip must reveal the active tab itself when the compositor
                // narrows a window. Manually scrolling here masks a hidden tab.
                const auto visibleInStrip=[&](const QString &name) {
                    const auto *item=visualItem(strip,name);
                    if(!item)return false;
                    const auto frame=item->mapRectToItem(strip,item->boundingRect());
                    return frame.width()>0 && frame.left()>=-1 && frame.right()<=strip->width()+1;
                };
                QTRY_VERIFY_WITH_TIMEOUT(visibleInStrip("openPdfTabButton"),2500);
                if(count==8 && width==700) {
                    view.workspace.selectTab(0);
                    QTRY_VERIFY(visibleInStrip("tabSurface0"));
                    view.workspace.selectTab(4);
                    QTRY_VERIFY(visibleInStrip("tabSurface4"));
                    view.workspace.selectTab(count-1);
                    QTRY_VERIFY(visibleInStrip("openPdfTabButton"));
                }
                QRectF last,button;
                QQuickItem *add=nullptr;
                const auto aligned=[&] {
                    auto *surface=visualItem(strip,"tabSurface"+QString::number(count-1));
                    add=visualItem(strip,"openPdfTabButton");
                    if(!surface || !add)return false;
                    last=surface->parentItem()->mapRectToItem(strip,surface->parentItem()->boundingRect());
                    button=add->mapRectToItem(strip,add->boundingRect());
                    return last.left()>=-1 && qAbs(button.left()-last.right()-4)<1.01
                        && button.left()>=0 && button.right()<=strip->width()+1;
                };
                QTRY_VERIFY2(aligned(),
                    qPrintable(QString("Plus gap %1 at %2 tabs, width %3").arg(button.left()-last.right()).arg(count).arg(width)));
                if(count==1)QVERIFY(button.right()<400);
                const auto evidence=qEnvironmentVariable("LYRA_READER_RASTER_EVIDENCE");
                if(!evidence.isEmpty() && width==700 && count!=2)
                    QVERIFY(view.window->grabWindow().save(evidence+QString("-tabs-%1.png").arg(count)));
                if(count==8) {
                    add->setFocus(false);
                    strip->setProperty("contentX",strip->property("originX"));
                    add->forceActiveFocus(Qt::TabFocusReason);
                    QTRY_VERIFY(add->mapRectToItem(strip,add->boundingRect()).right()<=strip->width()+1);
                }
                auto *accessible=QAccessible::queryAccessibleInterface(add);QVERIFY(accessible);
                QCOMPARE(accessible->text(QAccessible::Name),QString("New Tab"));
            }
        }
    }

void ReaderChecks::nativeRevealCurvesFollowMacTimingInsteadOfPolynomialApproximation() {
        NativeCorpus::Viewer view;QVERIFY(view.window);
        const auto check=[&](QObject *animation,int duration,bool symmetric) {
            QVERIFY2(animation,"The actual reader animation must be available");
            QCOMPARE(animation->property("duration").toInt(),duration);
            const auto curve=animation->property("easing").value<QEasingCurve>();
            QCOMPARE(curve.type(),QEasingCurve::BezierSpline);
            const QList<QPointF> points{{symmetric?.42:0.,0.},{.58,1.},{1.,1.}};
            QCOMPARE(curve.toCubicSpline(),points);
            // Apple UnitCurve easeOut/easeInOut golden samples, evaluated in
            // time space rather than substituting a polynomial of progress.
            const QList<double> values=symmetric?QList<double>{.129161931,.5,.870838069}
                :QList<double>{.378138131,.684643187,.906535349};
            // Qt evaluates the spline approximately. Bound the resulting
            // displacement to a quarter logical pixel at the largest drawer
            // span (520 px), while requiring the exact control points above.
            for(int i=0;i<values.size();++i)
                QVERIFY2(qAbs(curve.valueForProgress((i+1)*.25)-values[i])*520.<.25,
                    qPrintable(QString("Mac easing sample %1: %2 instead of %3 (520 px span)")
                        .arg(i).arg(curve.valueForProgress((i+1)*.25)).arg(values[i])));
        };
        for(const auto &name:{"leftSidebarDrawer","aiSidebarDrawer","editSidebarDrawer","fillSidebarDrawer","searchSidebarDrawer"}) {
            auto *drawer=visualItem(view.window->contentItem(),name);QVERIFY(drawer);
            check(drawer->property("animation").value<QObject *>(),220,false);
            if(QTest::currentTestFailed())return;
        }
        auto *secondary=visualItem(view.window->contentItem(),"secondaryTools");QVERIFY(secondary);
        check(secondary->property("revealAnimation").value<QObject *>(),180,false);
        if(QTest::currentTestFailed())return;
        auto *paper=readerSurfaceForTest(view.window)->property("regionPaper").value<QObject *>();QVERIFY(paper);
        check(paper->property("revealAnimation").value<QObject *>(),220,true);
        if (QTest::currentTestFailed()) return;

        view.workspace.openFile(QUrl::fromLocalFile(root + "/tests/fixtures/text-page.pdf"));
        auto *reader = view.workspace.activeReader();
        QTRY_VERIFY(reader->pageCount() == 1 && !reader->loading() && !reader->pendingCommands());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window), "showAiPanel", Q_ARG(QVariant, true)));
        auto *picker = visualItem(view.window->contentItem(), "aiSummaryScope");
        auto *history = visualItem(view.window->contentItem(), "aiHistoryDrawer");
        QVERIFY(picker && history);
        check(picker->property("indicatorAnimation").value<QObject *>(), 180, true);
        check(history->property("animation").value<QObject *>(), 160, true);
        auto *focus = visualItem(view.window->contentItem(), "focusModeOverlay");
        QVERIFY(focus);
        check(focus->property("hintAnimation").value<QObject *>(), 200, false);
    }

void ReaderChecks::commandMenusSelectTheFirstEnabledRowAndWrapWithoutOpeningDisabledCommands_data() {
        QTest::addColumn<QString>("menuName");QTest::addColumn<QString>("buttonName");
        QTest::addColumn<int>("first");QTest::addColumn<bool>("dark");
        for(bool dark:{false,true}) {
            QTest::newRow(dark?"view-dark":"view-light")<<QString("viewSettingsMenu")<<QString("viewMenuButton")<<4<<dark;
            QTest::newRow(dark?"more-dark":"more-light")<<QString("moreCommandsMenu")<<QString("moreCommands")<<4<<dark;
        }
    }

void ReaderChecks::commandMenusSelectTheFirstEnabledRowAndWrapWithoutOpeningDisabledCommands() {
        QFETCH(QString,menuName);QFETCH(QString,buttonName);QFETCH(int,first);QFETCH(bool,dark);
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);
        window->resize(900,700);readerSurfaceForTest(window)->setProperty("appearance",dark?"dark":"light");
        QVERIFY(!view.workspace.activeReader()->pageCount());
        auto *button=visualItem(window->contentItem(),buttonName);QVERIFY(button && button->isVisible());
        auto *menu=window->findChild<QObject *>(menuName);QVERIFY(menu);
        window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);
        button->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(button->hasActiveFocus());
        QTest::keyClick(window,Qt::Key_Space);QTRY_VERIFY(menu->property("opened").toBool());
        // Mac opens on the first enabled command, rather than waiting for Down.
        QTRY_COMPARE(menu->property("currentIndex").toInt(),first);
        const int last=menu->property("count").toInt()-1;
        QTest::keyClick(window,Qt::Key_Up);QCOMPARE(menu->property("currentIndex").toInt(),last);
        QTest::keyClick(window,Qt::Key_Down);QCOMPARE(menu->property("currentIndex").toInt(),first);
        QTest::keyClick(window,Qt::Key_Down);QCOMPARE(menu->property("currentIndex").toInt(),menuName=="moreCommandsMenu"?last:first+1);
        QTest::keyClick(window,Qt::Key_Up);QCOMPARE(menu->property("currentIndex").toInt(),first);
        QTest::keyClick(window,Qt::Key_Escape);QTRY_VERIFY(!menu->property("visible").toBool());
        QTRY_VERIFY(button->hasActiveFocus());
        QVERIFY(!view.workspace.activeReader()->pageCount());
        QVERIFY(!view.workspace.activeReader()->hasUnsavedChanges());
    }

void ReaderChecks::annotationColourMenusKeepMacSlotsAndActivateThePreviewedChoice_data() {
        QTest::addColumn<bool>("dark");
        QTest::newRow("light")<<false;QTest::newRow("dark-narrow")<<true;
    }

void ReaderChecks::annotationColourMenusKeepMacSlotsAndActivateThePreviewedChoice() {
        QFETCH(bool,dark);
        QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:).*"));
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);
        window->resize(dark?700:1200,750);readerSurfaceForTest(window)->setProperty("appearance",dark?"dark":"light");readerSurfaceForTest(window)->setProperty("reduceMotion",true);
        view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));auto *reader=view.workspace.activeReader();
        QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());
        QVERIFY(settleReaderViewport(window));QTRY_VERIFY(!readerSurfaceForTest(window)->property("windowGeometryChanging").toBool());
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"setSecondaryRow",Q_ARG(QVariant,"annotate"),Q_ARG(QVariant,false)));
        auto *button=visualItem(window->contentItem(),"annotateColour");QVERIFY(button && button->isVisible());
        auto *menu=window->findChild<QObject *>("annotationColourMenu");QVERIFY(menu);
        const auto entry=[&](int index) {
            QQmlExpression expression(QQmlEngine::contextForObject(menu),menu,QString("itemAt(%1)").arg(index));
            return expression.evaluate().value<QQuickItem *>();
        };
        const auto open=[&] {
            button->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(window,Qt::Key_Space);
        };
        window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);
        open();QTRY_VERIFY(menu->property("opened").toBool());QCOMPARE(menu->property("currentIndex").toInt(),0);
        const QList<QColor> colours{QColor("#E8BC55"),QColor("#EFA77D"),QColor("#90B79A"),QColor("#7DADD6"),QColor("#AB9ACB"),QColor("#D99A9B")};
        QVERIFY(menu->property("hasCheckmarks").toBool());QCOMPARE(menu->property("padding").toDouble(),5.);
        for(int index=0;index<colours.size();++index) {
            auto *item=entry(index);QVERIFY(item);QCOMPARE(item->height(),30.);QCOMPARE(item->property("font").value<QFont>().pixelSize(),12);
            QCOMPARE(QQmlProperty(item,"icon.width").read().toInt(),14);QCOMPARE(QQmlProperty(item,"icon.height").read().toInt(),14);
            QVERIFY(QQmlProperty(item,"icon.source").read().toUrl().toString().endsWith("/circle-filled.svg"));
            QCOMPARE(QQmlProperty(item,"icon.color").read().value<QColor>(),colours[index]);
            QVERIFY(!item->property("indicator").value<QQuickItem *>());
            auto *check=visualItem(item,"lyraMenuTrailingCheck");QVERIFY(check);
            QCOMPARE(check->parentItem(),item);
            QCOMPARE(check->x()+check->width(),item->width()-8);QCOMPARE(check->isVisible(),index==0);
            auto *accessible=QAccessible::queryAccessibleInterface(item);QVERIFY(accessible && !accessible->text(QAccessible::Name).isEmpty());
            QVERIFY(accessible->state().checkable);QCOMPARE(accessible->state().checked,index==0);
        }
        const auto capture=qEnvironmentVariable("LYRA_READER_MENU_EVIDENCE");
        if(!capture.isEmpty())QVERIFY(window->grabWindow().save(capture+(dark?"-colour-dark.png":"-colour-light.png")));
        QTest::keyClick(window,Qt::Key_Down);QCOMPARE(menu->property("currentIndex").toInt(),1);
        QTest::keyClick(window,Qt::Key_Return);QTRY_VERIFY(!menu->property("visible").toBool());
        QCOMPARE(readerSurfaceForTest(window)->property("brushColor").toString(),QString("#EFA77D"));QTRY_VERIFY(button->hasActiveFocus());
        open();QTRY_VERIFY(menu->property("opened").toBool());QCOMPARE(menu->property("currentIndex").toInt(),0);
        QVERIFY(!entry(0)->property("checked").toBool());QVERIFY(entry(1)->property("checked").toBool());
        QTest::keyClick(window,Qt::Key_Space);QTRY_VERIFY(!menu->property("visible").toBool());
        QCOMPARE(readerSurfaceForTest(window)->property("brushColor").toString(),QString("#E8BC55"));
        open();QTRY_VERIFY(menu->property("opened").toBool());
        window->resize(window->width()-24,window->height());QTRY_VERIFY(!menu->property("visible").toBool());
        QVERIFY(!reader->hasUnsavedChanges());
    }

void ReaderChecks::longCommandMenusScrollToKeyboardChoicesAndContainAnEmptyActionSet() {
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);window->resize(800,700);readerSurfaceForTest(window)->setProperty("appearance","dark");
        QTRY_VERIFY(!readerSurfaceForTest(window)->property("windowGeometryChanging").toBool());
        const auto unobscured=window->grabWindow();QVERIFY(!unobscured.isNull());
        QQmlComponent component(&view.engine);
        component.setData(R"QML(import QtQuick
import QtQuick.Controls
LyraMenu {
    id: commands
    property bool allowCommands: true
    property int activatedIndex: -1
    Repeater {
        model: 40
        LyraMenuItem {
            required property int index
            text: "Command " + index
            enabled: commands.allowCommands && index % 5 !== 0
            checkable: true
            checked: index === 3
            onTriggered: commands.activatedIndex = index
        }
    }
})QML",QUrl("qrc:/qml/CommandMenuFixture.qml"));
        std::unique_ptr<QObject> menu(component.create());QVERIFY2(menu,qPrintable(component.errorString()));
        QVERIFY(menu->setProperty("parent",QVariant::fromValue(window->contentItem())));
        const auto open=[&] {
            QQmlExpression expression(QQmlEngine::contextForObject(menu.get()),menu.get(),"popup(10, 10)");
            expression.evaluate();return !expression.hasError();
        };
        window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);
        QVERIFY(open());QTRY_VERIFY(menu->property("opened").toBool());QCOMPARE(menu->property("count").toInt(),40);
        QCOMPARE(menu->property("currentIndex").toInt(),1);
        auto *body=menu->property("contentItem").value<QQuickItem *>();QVERIFY(body);
        QVERIFY(body->height()<body->property("contentHeight").toDouble());
        QTest::keyClick(window,Qt::Key_Up);QCOMPARE(menu->property("currentIndex").toInt(),39);
        QTest::keyClick(window,Qt::Key_Down);QCOMPARE(menu->property("currentIndex").toInt(),1);
        QList<int> enabled;for(int i=0;i<40;++i)if(i%5)enabled.append(i);
        for(int step=1;step<=20;++step) {
            QTest::keyClick(window,Qt::Key_Down);QCOMPARE(menu->property("currentIndex").toInt(),enabled.at(step));
        }
        const auto visibleChoice=[&] {
            auto *item=body->property("currentItem").value<QQuickItem *>();if(!item)return false;
            const auto frame=item->mapRectToItem(body,item->boundingRect());
            return frame.top()>=-.5 && frame.bottom()<=body->height()+.5;
        };
        QTRY_VERIFY(visibleChoice());QTRY_VERIFY(!body->property("moving").toBool());
        QQmlExpression checkedRow(QQmlEngine::contextForObject(menu.get()),menu.get(),"itemAt(3)");
        auto *checkedItem=checkedRow.evaluate().value<QQuickItem *>();QVERIFY(checkedItem);
        auto *check=visualItem(checkedItem,"lyraMenuTrailingCheck");QVERIFY(check);
        QVERIFY(check->mapRectToItem(body,check->boundingRect()).bottom()<0);
        const auto noPaintAbovePopup=[&] {
            const auto image=window->grabWindow();if(image.isNull())return false;
            const double scale=double(image.width())/window->width();
            const QRect band(qRound(143*scale),0,qRound(17*scale),qRound(4*scale));
            // The first Vulkan grab and the swapchain can use different
            // channel orders. Compare every pixel in the same storage format.
            if (!image.rect().contains(band) || !unobscured.rect().contains(band)) return false;
            constexpr auto format = QImage::Format_RGBA8888_Premultiplied;
            return image.copy(band).convertToFormat(format) == unobscured.copy(band).convertToFormat(format);
        };
        QTRY_VERIFY2(noPaintAbovePopup(),"An offscreen checked row must not paint above the popup's clipped viewport");
        const auto capture=qEnvironmentVariable("LYRA_READER_MENU_EVIDENCE");if(!capture.isEmpty())QVERIFY(window->grabWindow().save(capture+"-long-menu.png"));
        QTest::keyClick(window,Qt::Key_Return);QTRY_VERIFY(!menu->property("visible").toBool());
        QCOMPARE(menu->property("activatedIndex").toInt(),enabled.at(20));
        QVERIFY(menu->setProperty("allowCommands",false));QVERIFY(open());QTRY_VERIFY(menu->property("opened").toBool());
        QCOMPARE(menu->property("currentIndex").toInt(),-1);
        for(const auto key:{Qt::Key_Up,Qt::Key_Down,Qt::Key_Return,Qt::Key_Space}) {QTest::keyClick(window,key);QVERIFY(menu->property("opened").toBool());}
        QCOMPARE(menu->property("activatedIndex").toInt(),enabled.at(20));
        QTest::keyClick(window,Qt::Key_Escape);QTRY_VERIFY(!menu->property("visible").toBool());
        QVERIFY(!view.workspace.activeReader()->hasUnsavedChanges());
    }

void ReaderChecks::nativeGeometryActivitySettlesHiddenWindowsAndRejectsOldTargets() {
        QWindow first,second;
        WindowGeometryActivity activity,independent;
        activity.setWindow(&first);independent.setWindow(&second);
        QVERIFY(!first.isVisible() && !second.isVisible());
        first.resize(640,480);QVERIFY(activity.active());QVERIFY(!independent.active());
        // There is no Qt Quick surface or animation frame for these windows.
        QTRY_VERIFY(!activity.active());
        first.resize(641,480);QVERIFY(activity.active());
        activity.setWindow(&second);QVERIFY(!activity.active());
        first.resize(642,480);QVERIFY(!activity.active());
        activity.setWindow(&first);first.resize(643,480);QVERIFY(activity.active());
        bool resizeWhenRebound=true;
        const auto reentrant=connect(&activity,&WindowGeometryActivity::activeChanged,&activity,[&] {
            if(resizeWhenRebound && !activity.active() && activity.window()==&second) {
                resizeWhenRebound=false;second.resize(700,500);
            }
        });
        activity.setWindow(&second);QVERIFY(!resizeWhenRebound);
        QVERIFY(activity.active());QVERIFY(independent.active());disconnect(reentrant);
        activity.setWindow(nullptr);QVERIFY(!activity.active());
        QTRY_VERIFY(!independent.active());
        auto *temporary=new QWindow;activity.setWindow(temporary);
        temporary->resize(500,400);QVERIFY(activity.active());
        delete temporary;QVERIFY(!activity.window());QVERIFY(!activity.active());
        second.resize(701,500);QVERIFY(independent.active());
        QTRY_VERIFY(!independent.active());QVERIFY(!activity.active());
        auto *parent=new QWindow;QPointer<WindowGeometryActivity> child=new WindowGeometryActivity(parent);
        child->setWindow(parent);parent->resize(600,400);QVERIFY(child->active());
        delete parent;QVERIFY(!child);
        QWindow target;QPointer<WindowGeometryActivity> destroyed=new WindowGeometryActivity;
        destroyed->setWindow(&target);
        connect(destroyed.data(),&WindowGeometryActivity::activeChanged,&target,[&] {
            if(destroyed && !destroyed->active())delete destroyed.data();
        });
        target.resize(610,410);QVERIFY(destroyed && destroyed->active());
        destroyed->setWindow(nullptr);QVERIFY(!destroyed);
    }

void ReaderChecks::windowSizeChangesFinishChromeMotionBeforeTheNextFrame_data() {
        QTest::addColumn<QString>("target");
        for(const auto &name:{"left","right-ai","secondary"})QTest::newRow(name)<<QString(name);
    }

void ReaderChecks::windowSizeChangesFinishChromeMotionBeforeTheNextFrame() {
        QFETCH(QString,target);
        QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:).*"));
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);
        window->resize(1600,900);readerSurfaceForTest(window)->setProperty("reduceMotion",true);
        view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));
        auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());
        QVERIFY(settleReaderViewport(window));QTRY_VERIFY(!readerSurfaceForTest(window)->property("windowGeometryChanging").toBool());
        const auto show=[&](bool visible) {
            if(target=="left")return readerSurfaceForTest(window)->setProperty("sidebarVisible",visible);
            if(target=="secondary")return readerSurfaceForTest(window)->setProperty("secondaryRow",visible?"annotate":"");
            return QMetaObject::invokeMethod(readerSurfaceForTest(window),"showAiPanel",Q_ARG(QVariant,visible));
        };
        auto *item=visualItem(window->contentItem(),target=="left"?"leftSidebarDrawer":target=="right-ai"?"aiSidebarDrawer":"secondaryTools");QVERIFY(item);
        auto *animation=item->property(target=="secondary"?"revealAnimation":"animation").value<QObject *>();QVERIFY(animation);
        const auto moving=[&]{return target=="secondary"?animation->property("running").toBool():item->property("moving").toBool();};
        QVERIFY(show(false));QTRY_VERIFY(!moving());readerSurfaceForTest(window)->setProperty("reduceMotion",false);
        QVERIFY(show(true));QTRY_VERIFY(moving());
        if(target=="secondary") {
            const auto running=animation->metaObject()->property(animation->metaObject()->indexOfProperty("running"));
            QVERIFY(running.hasNotifySignal());QSignalSpy continuity(animation,running.notifySignal());QVERIFY(continuity.isValid());
            QVERIFY(readerSurfaceForTest(window)->setProperty("secondaryRow","edit"));
            QCOMPARE(continuity.size(),0);QVERIFY(moving());
        }
        // X11 confirms a client resize asynchronously. Hold the actual animation
        // so natural completion cannot hide a missed resize notification.
        QVERIFY(QMetaObject::invokeMethod(animation,"pause"));QVERIFY(moving());
        const auto before=window->size();bool observed=false,snapped=false,activeAtResize=false;
        const auto sample=[&] {
            if(observed || window->size()==before)return;
            observed=true;activeAtResize=readerSurfaceForTest(window)->property("windowGeometryChanging").toBool();snapped=!moving();
        };
        const auto width=connect(window,&QWindow::widthChanged,window,sample,Qt::DirectConnection);
        const auto height=connect(window,&QWindow::heightChanged,window,sample,Qt::DirectConnection);
        const auto stopObserving=qScopeGuard([&]{disconnect(width);disconnect(height);});
        window->resize(window->width()-73,window->height()-27);
        QTRY_VERIFY2(observed,"The window manager must report a real logical size change");
        QVERIFY2(snapped,"A confirmed window size change must finish the active transition before the next scene frame");
        QVERIFY(activeAtResize);animation->setProperty("paused",false);
        if(target=="secondary")QCOMPARE(item->height(),46.);
        else QCOMPARE(item->width(),item->property("panelWidth").toDouble());
        QTRY_VERIFY(!readerSurfaceForTest(window)->property("windowGeometryChanging").toBool());
        QVERIFY(show(false));QTRY_VERIFY(moving());
        readerSurfaceForTest(window)->setProperty("reduceMotion",true);QVERIFY(!moving());
    }

void ReaderChecks::sidePanelDrawersKeepFixedContentAndPauseRasterDemand_data() {
        QTest::addColumn<bool>("left");QTest::newRow("left")<<true;QTest::newRow("right-ai")<<false;
    }

void ReaderChecks::sidePanelDrawersKeepFixedContentAndPauseRasterDemand() {
        QFETCH(bool,left);
        QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:).*"));
        NativeCorpus::Viewer view;QVERIFY(view.window);view.window->setWidth(1600);readerSurfaceForTest(view.window)->setProperty("reduceMotion",true);
        view.workspace.openFile(QUrl::fromLocalFile(QCoreApplication::applicationDirPath()+"/fixtures/qt-nine-pages.pdf"));
        auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==9 && !reader->loading() && !reader->pendingCommands());
        QVERIFY(settleReaderViewport(view.window));
        if(!left)QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"showAiPanel",Q_ARG(QVariant,true)));
        QTRY_VERIFY(!readerSurfaceForTest(view.window)->property("sidePanelMotionActive").toBool());
        auto *drawer=visualItem(view.window->contentItem(),left?"leftSidebarDrawer":"aiSidebarDrawer");
        auto *pane=visualItem(view.window->contentItem(),left?"readerSidebar":"aiDock");
        auto *canvas=visualItem(view.window->contentItem(),"documentCanvas");QVERIFY(drawer && pane && canvas);
        QTRY_VERIFY(drawer->width()>200);
        auto *host=drawer->property("contentHost").value<QQuickItem *>();QVERIFY(host);
        const auto full=drawer->property("panelWidth").toDouble(),contentWidth=pane->width();
        QQuickItem *page=nullptr;QTRY_VERIFY((page=visualItem(view.window->contentItem(),"pdfPage0")) && page->property("texturesReady").toBool());
        QTRY_COMPARE(reader->pendingRasters(),0);QTest::qWait(100);QTRY_COMPARE(reader->pendingRasters(),0);
        const auto completed=reader->completedRasters();const auto pageNumber=readerSurfaceForTest(view.window)->property("currentPage");
        for(double progress:{.25,.5,.75}) {
            QVERIFY(QQmlProperty::write(drawer,"progressOverride",progress));QTest::qWait(35);
            QVERIFY(qAbs(drawer->width()-full*progress)<1.01);QCOMPARE(pane->width(),contentWidth);
            QVERIFY(qAbs(host->x()-(left?drawer->width()-full:0))<1.01);
            QVERIFY(page->property("rasterDemandPaused").toBool());
            QCOMPARE(reader->completedRasters(),completed);QCOMPARE(reader->pendingRasters(),0);
            QCOMPARE(readerSurfaceForTest(view.window)->property("currentPage"),pageNumber);
            const auto evidence=qEnvironmentVariable("LYRA_READER_RASTER_EVIDENCE");
            if(!evidence.isEmpty())QVERIFY(view.window->grabWindow().save(evidence
                +QString("-drawer-%1-%2.png").arg(left?"left":"right").arg(qRound(progress*100))));
        }
        QVERIFY(QQmlProperty::write(drawer,"progressOverride",-1));QTRY_VERIFY(!readerSurfaceForTest(view.window)->property("sidePanelMotionActive").toBool());
        QTRY_VERIFY(!page->property("rasterDemandPaused").toBool());
        readerSurfaceForTest(view.window)->setProperty("reduceMotion",false);
        if(left)readerSurfaceForTest(view.window)->setProperty("sidebarVisible",false);
        else QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"showAiPanel",Q_ARG(QVariant,false)));
        QVERIFY(drawer->property("moving").toBool());QVERIFY(!host->isEnabled());
        QTRY_VERIFY_WITH_TIMEOUT(!drawer->property("moving").toBool() && !drawer->isVisible(),1500);
        if(left)readerSurfaceForTest(view.window)->setProperty("sidebarVisible",true);
        else QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"showAiPanel",Q_ARG(QVariant,true)));
        QVERIFY(drawer->property("moving").toBool());
        // Reduce Motion changed during a slide must stop it and expose its target
        // immediately, rather than waiting for another frame or animation timer.
        readerSurfaceForTest(view.window)->setProperty("reduceMotion",true);QCoreApplication::processEvents();
        QVERIFY(!drawer->property("moving").toBool());QCOMPARE(drawer->property("progress").toDouble(),1.0);
        QTRY_VERIFY(qAbs(drawer->width()-full)<1.01);
        QCOMPARE(pane->width(),contentWidth);
    }

void ReaderChecks::lyraWorkspaceButtonsToggleTheDockWithoutClosingTheirRow() {
        NativeCorpus::Viewer view;QVERIFY(view.window);view.window->setWidth(1600);readerSurfaceForTest(view.window)->setProperty("reduceMotion",true);
        view.workspace.openFile(QUrl::fromLocalFile(root+"/tests/fixtures/text-page.pdf"));
        auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());
        QVERIFY(settleReaderViewport(view.window));
        reader->setAiInput("view","chat");reader->setAiInput("question","Retained chat question");
        reader->setAiInput("view","summary");reader->setAiInput("question","Retained selection question");
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"setSecondaryRow",Q_ARG(QVariant,"lyra"),Q_ARG(QVariant,false)));
        for(const auto &name:{"lyraWorkspacesummary","lyraWorkspacetranslation","lyraWorkspacechat","lyraReadingNotes"}) {
            auto *button=visualItem(view.window->contentItem(),name);QVERIFY(button);
            QVERIFY(QMetaObject::invokeMethod(button,"clicked"));QTRY_VERIFY(readerSurfaceForTest(view.window)->property("aiPanelVisible").toBool());
            QCOMPARE(readerSurfaceForTest(view.window)->property("secondaryRow").toString(),QString("lyra"));QTRY_VERIFY(button->property("selected").toBool());
            QVERIFY(QMetaObject::invokeMethod(button,"clicked"));QTRY_VERIFY(!readerSurfaceForTest(view.window)->property("aiPanelVisible").toBool());
            QCOMPARE(readerSurfaceForTest(view.window)->property("secondaryRow").toString(),QString("lyra"));QVERIFY(!button->property("selected").toBool());
            const auto input=reader->aiState().value("input").toMap();
            QCOMPARE(input.value("selectionQuestion").toString(),QString("Retained selection question"));
            QCOMPARE(input.value("chatQuestion").toString(),QString("Retained chat question"));
        }
        auto *summary=visualItem(view.window->contentItem(),"lyraWorkspacesummary"),*chat=visualItem(view.window->contentItem(),"lyraWorkspacechat");QVERIFY(summary && chat);
        QVERIFY(QMetaObject::invokeMethod(summary,"clicked"));QTRY_VERIFY(readerSurfaceForTest(view.window)->property("aiPanelVisible").toBool());
        QVERIFY(QMetaObject::invokeMethod(chat,"clicked"));QTRY_VERIFY(readerSurfaceForTest(view.window)->property("aiPanelVisible").toBool());QTRY_VERIFY(chat->property("selected").toBool());
        QTRY_COMPARE(reader->pendingCommands(),0);QVERIFY(reader->aiState().value("plan").toMap().isEmpty());
        auto *question=visualItem(view.window->contentItem(),"aiQuestion");QVERIFY(question);
        question->forceActiveFocus(Qt::TabFocusReason);QTRY_VERIFY(question->hasActiveFocus());
        QVERIFY(QMetaObject::invokeMethod(chat,"clicked"));QTRY_VERIFY(!readerSurfaceForTest(view.window)->property("aiPanelVisible").toBool());
        auto *reading=visualItem(view.window->contentItem(),"readingArea");QVERIFY(reading);
        const auto inReading=[&] {auto *item=view.window->activeFocusItem();while(item){if(item==reading)return true;item=item->parentItem();}return false;};
        QTRY_VERIFY(inReading());
    }

void ReaderChecks::firstFitUsesConfiguredWindowWidth() {
    for (const bool manualZoom : {false,true}) {
        QTemporaryDir scratch;
        QVERIFY(scratch.isValid());
        const auto path = scratch.filePath(manualZoom ? "manual.pdf" : "first-fit.pdf");
        QVERIFY(QFile::copy(root + "/tests/fixtures/text-page.pdf",path));
        NativeCorpus::Viewer view;
        auto *window = view.window;
        QVERIFY(window);
        auto *surface = readerSurfaceForTest(window);
        QVERIFY(surface);
        // Drive the pane independently of any host window manager size constraints.
        QVERIFY(QQmlProperty::write(surface,"width",1200));
        surface->setProperty("reduceMotion",true);
        view.workspace.openFile(QUrl::fromLocalFile(path));
        auto *reader = view.workspace.activeReader();
        QVERIFY(reader);
        bool configured = false;
        QObject receiver;
        connect(reader,&ReaderController::commandFinished,&receiver,
                [&](quint64,const QString &operation,const QVariant &,const QString &error) {
            if (operation != "layout" || !error.isEmpty() || configured) return;
            // A tiling configure can arrive after the initial fit and before anchor restoration.
            configured = true;
            if (manualZoom) QVERIFY(QMetaObject::invokeMethod(surface,"actualSize"));
            QVERIFY(QQmlProperty::write(surface,"width",1548));
        });
        QTRY_VERIFY(configured && !reader->pendingCommands());
        QVERIFY(settleReaderViewport(window));
        QCOMPARE(surface->property("width").toInt(),1548);
        const auto initial = surface->property("zoomPercent").toDouble();
        if (manualZoom) {
            QCOMPARE(initial,100.);
        } else {
            QVERIFY(QMetaObject::invokeMethod(surface,"fitWidth"));
            QVERIFY(settleReaderViewport(window));
            QCOMPARE(initial,surface->property("zoomPercent").toDouble());
        }
        // A later width-only change preserves the resolved zoom.
        QVERIFY(QQmlProperty::write(surface,"width",1296));
        QVERIFY(settleReaderViewport(window));
        QCOMPARE(surface->property("zoomPercent").toDouble(),initial);
    }
}

void ReaderChecks::initialFitWaitsForSettledSidePanelGeometry() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("drawer-initial-fit.pdf");
        QVERIFY(QFile::copy(root+"/tests/fixtures/text-page.pdf",path));
        NativeCorpus::Viewer view;QVERIFY(view.window);view.window->setWidth(1200);readerSurfaceForTest(view.window)->setProperty("reduceMotion",false);
        view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();
        QTRY_VERIFY(reader->pageCount()==1 && !reader->loading() && !reader->pendingCommands());
        QVERIFY(settleReaderViewport(view.window));QTRY_VERIFY(!readerSurfaceForTest(view.window)->property("positionRestoring").toBool());
        auto *area=visualItem(view.window->contentItem(),"readingArea"),*page=visualItem(view.window->contentItem(),"pdfPage0");QVERIFY(area && page);
        QTRY_VERIFY(page->property("texturesReady").toBool());
        QVERIFY2(page->width()<=area->width()-48+1,qPrintable(QString("Initial page %1, settled viewport %2").arg(page->width()).arg(area->width())));
        QVERIFY(!readerSurfaceForTest(view.window)->property("sidePanelMotionActive").toBool());
        // A restoration or explicit fit can arrive before the next layout polish.
        readerSurfaceForTest(view.window)->setProperty("reduceMotion",true);
        readerSurfaceForTest(view.window)->setProperty("sidebarVisible",false);QVERIFY(settleReaderViewport(view.window));
        readerSurfaceForTest(view.window)->setProperty("sidebarVisible",true);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(view.window),"fitWidth"));
        QVERIFY(settleReaderViewport(view.window));
        QVERIFY2(page->width()<=area->width()-48+1,qPrintable(QString("Fit before polish: page %1, viewport %2").arg(page->width()).arg(area->width())));
    }

void ReaderChecks::thumbnailViewportSurvivesSpreadChanges() {
    NativeCorpus::Viewer view;
    QVERIFY(view.window);
    auto *pane = readerSurfaceForTest(view.window);
    pane->setProperty("reduceMotion", true);
    view.workspace.openFile(QUrl::fromLocalFile(root + "/tests/fixtures/index-past-120.pdf"));
    auto *reader = view.workspace.activeReader();
    QTRY_VERIFY(reader->pageCount() == 130 && !reader->loading() && !reader->pendingCommands());
    QVERIFY(QMetaObject::invokeMethod(pane, "showSidebar", Q_ARG(QVariant, "thumbnails")));
    QVERIFY(settleReaderViewport(view.window));
    auto *list = view.window->findChild<QQuickItem *>("pagesSidebar");
    QVERIFY(list && list->isVisible());
    const auto changeLayout = [&](const QString &mode) {
        QVERIFY(QMetaObject::invokeMethod(pane, "setPageLayout", Q_ARG(QVariant, mode)));
        QTRY_VERIFY(!reader->pendingCommands());
        QVERIFY(settleReaderViewport(view.window));
        QCOMPARE(pane->property("layoutMode").toString(), mode);
    };
    changeLayout("Facing");
    constexpr int page = 105;
    const auto visible = [&](int index) {
        auto *row = visualItem(list, "thumbnailSelection" + QString::number(index));
        if (!row) return false;
        const auto y = row->mapToItem(list, row->boundingRect().center()).y();
        return y > 0 && y < list->height();
    };
    QVERIFY(QMetaObject::invokeMethod(pane, "navigate", Q_ARG(QVariant, page), Q_ARG(QVariant, 0)));
    QVERIFY(QMetaObject::invokeMethod(pane, "fitWidth"));
    QVERIFY(settleReaderViewport(view.window));
    QTRY_COMPARE(pane->property("currentPage").toInt(), page);
    QTRY_VERIFY(visible(page));
    QVERIFY(QMetaObject::invokeMethod(pane, "fitPage"));
    QVERIFY(settleReaderViewport(view.window));
    QCOMPARE(pane->property("currentPage").toInt(), page);
    changeLayout("Continuous");
    QCOMPARE(pane->property("currentPage").toInt(), page);
    QTRY_VERIFY(visible(page));

    // Browsing the strip independently must not be mistaken for page navigation.
    QVERIFY(QMetaObject::invokeMethod(list, "positionViewAtIndex", Q_ARG(int, 40), Q_ARG(int, 0)));
    QTRY_VERIFY(visible(40) && !visible(page));
    changeLayout("Facing");
    QCOMPARE(pane->property("currentPage").toInt(), page);
    QTRY_VERIFY(visible(40) && !visible(page));
}

void ReaderChecks::thumbnailModifiersPreserveTheReadingPageAndUseTheRetainedAnchor_data() {
        QTest::addColumn<QString>("appearance");QTest::newRow("light")<<QString("light");QTest::newRow("dark")<<QString("dark");
    }

void ReaderChecks::thumbnailModifiersPreserveTheReadingPageAndUseTheRetainedAnchor() {
        QFETCH(QString,appearance);QTest::failOnWarning(QRegularExpression(".*(TypeError:|ReferenceError:|Binding loop).*"));
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("modifier-pages.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",path));
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);window->resize(1200,1200);readerSurfaceForTest(window)->setProperty("appearance",appearance);window->requestActivate();QTRY_COMPARE(QGuiApplication::focusWindow(),window);
        view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==3 && !reader->loading() && !reader->pendingCommands());QVERIFY(settleReaderViewport(window));
        const auto selected=[&]{return readerSurfaceForTest(window)->property("selectedPages").toList();};
        const auto click=[&](int page,Qt::KeyboardModifiers modifiers){auto *item=visualItem(window->contentItem(),"thumbnailSelection"+QString::number(page));if(!item)return false;const auto point=item->mapToScene(item->boundingRect().center()).toPoint();if(!QRect(QPoint(),window->size()).contains(point))return false;QTest::mouseClick(window,Qt::LeftButton,modifiers,point);return true;};
        auto *initialThumbnail=visualItem(window->contentItem(),"thumbnailSelection0");QVERIFY(initialThumbnail);QTest::mouseMove(window,QPoint(5,5));QTest::mouseMove(window,initialThumbnail->mapToScene(initialThumbnail->boundingRect().center()).toPoint());QTRY_COMPARE(window->cursor().shape(),Qt::PointingHandCursor);
        QVERIFY(click(2,Qt::ShiftModifier|Qt::ControlModifier));QTRY_COMPARE(selected(),QVariantList{2});QCOMPARE(readerSurfaceForTest(window)->property("pageSelectionAnchor").toInt(),2);QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),0);
        QVERIFY(click(0,Qt::NoModifier));QTRY_COMPARE(selected(),QVariantList{0});QCOMPARE(readerSurfaceForTest(window)->property("pageSelectionAnchor").toInt(),0);QVERIFY(settleReaderViewport(window));
        auto *list=visualItem(window->contentItem(),"pageList");QVERIFY(list);const auto y=list->property("contentY").toDouble();
        QVERIFY(click(2,Qt::ControlModifier));QTRY_COMPARE(selected(),QVariantList({0,2}));QCOMPARE(readerSurfaceForTest(window)->property("pageSelectionAnchor").toInt(),2);QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),0);QCOMPARE(list->property("contentY").toDouble(),y);
        QVERIFY(click(1,Qt::ShiftModifier));QTRY_COMPARE(selected(),QVariantList({0,1,2}));QCOMPARE(readerSurfaceForTest(window)->property("pageSelectionAnchor").toInt(),2);QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),0);QCOMPARE(list->property("contentY").toDouble(),y);
        QVERIFY(click(2,Qt::ControlModifier));QTRY_COMPARE(selected(),QVariantList({0,1}));QCOMPARE(readerSurfaceForTest(window)->property("pageSelectionAnchor").toInt(),2);
        QVERIFY(click(1,Qt::ShiftModifier|Qt::ControlModifier));QTRY_COMPARE(selected(),QVariantList({0,1,2}));QCOMPARE(readerSurfaceForTest(window)->property("pageSelectionAnchor").toInt(),2);QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),0);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"showHome",Q_ARG(QVariant,false)));QCOMPARE(view.workspace.activeIndex(),-1);view.workspace.selectTab(0);QVERIFY(settleReaderViewport(window));QCOMPARE(selected(),QVariantList({0,1,2}));QCOMPARE(readerSurfaceForTest(window)->property("pageSelectionAnchor").toInt(),2);
        QVERIFY(click(1,Qt::NoModifier));QTRY_COMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),1);QCOMPARE(selected(),QVariantList{1});QCOMPARE(readerSurfaceForTest(window)->property("pageSelectionAnchor").toInt(),1);QVERIFY(settleReaderViewport(window));
        QVERIFY(click(1,Qt::ControlModifier));QTRY_VERIFY(selected().isEmpty());QCOMPARE(readerSurfaceForTest(window)->property("pageSelectionAnchor").toInt(),1);QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),1);
        QVERIFY(click(2,Qt::ShiftModifier));QTRY_COMPARE(selected(),QVariantList({1,2}));QCOMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),1);
        QVariant accepted;QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"selectPage",Q_RETURN_ARG(QVariant,accepted),Q_ARG(QVariant,std::numeric_limits<double>::quiet_NaN()),Q_ARG(QVariant,Qt::NoModifier)));QVERIFY(!accepted.toBool());QCOMPARE(selected(),QVariantList({1,2}));QCOMPARE(readerSurfaceForTest(window)->property("pageSelectionAnchor").toInt(),1);QVERIFY(!readerSurfaceForTest(window)->property("operationStatus").toString().isEmpty());
        auto *button=visualItem(window->contentItem(),"thumbnailSelection0")->parentItem();button->forceActiveFocus(Qt::TabFocusReason);QTest::keyClick(window,Qt::Key_Space);QTRY_COMPARE(readerSurfaceForTest(window)->property("currentPage").toInt(),0);QCOMPARE(selected(),QVariantList{0});QCOMPARE(readerSurfaceForTest(window)->property("pageSelectionAnchor").toInt(),0);
        QVERIFY(!reader->hasUnsavedChanges());QCOMPARE(reader->pendingCommands(),0);
    }

void ReaderChecks::pageSelectionTargetsAndAnchorFollowPageRevisionUndo() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("target-revision.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",path));
        NativeCorpus::Viewer view;auto *window=view.window;QVERIFY(window);view.workspace.openFile(QUrl::fromLocalFile(path));auto *reader=view.workspace.activeReader();QTRY_VERIFY(reader->pageCount()==3 && !reader->pendingCommands());QVERIFY(settleReaderViewport(window));
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"selectPage",Q_ARG(QVariant,0),Q_ARG(QVariant,Qt::NoModifier)));QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"selectPage",Q_ARG(QVariant,2),Q_ARG(QVariant,Qt::ControlModifier)));QCOMPARE(readerSurfaceForTest(window)->property("selectedPages").toList(),QVariantList({0,2}));QCOMPARE(readerSurfaceForTest(window)->property("pageSelectionAnchor").toInt(),2);
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window), "showSidebar", Q_ARG(QVariant, "thumbnails")));
        auto *strip = window->findChild<QQuickItem *>("pagesSidebar");
        QVERIFY(strip);
        const auto aspect = [&] {
            auto *paper = visualItem(strip, "thumbnailPaper2");
            return paper && paper->height() > 0 ? paper->width() / paper->height() : 0.0;
        };
        QTRY_VERIFY(aspect() > 0 && aspect() < 1);
        const auto original = aspect();
        const QVariantMap operation{{"Rotate",QVariantMap{{"pages",QVariantList{2}},{"quarter_turns",1}}}};
        QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(window),"pageOperation",Q_ARG(QVariant,operation)));QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));QVERIFY(settleReaderViewport(window));QCOMPARE(readerSurfaceForTest(window)->property("selectedPages").toList(),QVariantList({0,2}));QCOMPARE(readerSurfaceForTest(window)->property("pageSelectionAnchor").toInt(),0);
        QTRY_VERIFY(qAbs(aspect() * original - 1) < 0.001);
        reader->submit("page_undo",{{"current_page",0},{"selected_pages",QVariantList{0,2}}});QTRY_COMPARE_WITH_TIMEOUT(reader->pendingCommands(),0,15000);QVERIFY2(reader->error().isEmpty(),qPrintable(reader->error()));QVERIFY(settleReaderViewport(window));QCOMPARE(readerSurfaceForTest(window)->property("selectedPages").toList(),QVariantList({0,2}));QCOMPARE(readerSurfaceForTest(window)->property("pageSelectionAnchor").toInt(),0);QVERIFY(!reader->hasUnsavedChanges());
        QTRY_VERIFY(qAbs(aspect() - original) < 0.001);
    }

void ReaderChecks::pageSelectionControlRejectsMalformedInputsAndTransientAnchorsNeverPersist() {
        QTemporaryDir scratch;QVERIFY(scratch.isValid());const auto path=scratch.filePath("control-pages.pdf");QVERIFY(QFile::copy(root+"/tests/fixtures/multipage.pdf",path));
        WorkspaceController workspace;workspace.openFile(QUrl::fromLocalFile(path));auto *reader=workspace.activeReader();QTRY_VERIFY(reader->pageCount()==3 && !reader->loading() && !reader->pendingCommands());
        const auto good=reader->updatePageSelection({0},0,2,1);QVERIFY(!good.contains("error"));QCOMPARE(good.value("pages").toList(),QVariantList({0,2}));QCOMPARE(good.value("anchor").toInt(),2);
        // Only values the C ABI cannot represent are refused. A page past the current revision,
        // a stale anchor and an out-of-document click are sanitized by the shared policy.
        for(const auto &bad:QList<QVariant>{-1,1.5,QString("1"),true})QVERIFY(reader->updatePageSelection({bad},0,1,2).contains("error"));
        const auto stale=reader->updatePageSelection({0,9},QVariant(),1,0);QVERIFY(!stale.contains("error"));QCOMPARE(stale.value("pages").toList(),QVariantList{1});QCOMPARE(stale.value("anchor").toInt(),1);
        const auto outside=reader->updatePageSelection({0},QVariant(),9,0);QVERIFY(!outside.contains("error"));QCOMPARE(outside.value("pages").toList(),QVariantList{0});QVERIFY(outside.value("anchor").isNull());
        const auto staleAnchor=reader->updatePageSelection({2},9,1,2);QVERIFY(!staleAnchor.contains("error"));QCOMPARE(staleAnchor.value("pages").toList(),QVariantList{1});QCOMPARE(staleAnchor.value("anchor").toInt(),1);
        QVERIFY(reader->updatePageSelection({0},QVariantMap{},1,2).contains("error"));QVERIFY(reader->updatePageSelection({0},0,1,99).contains("error"));
        workspace.saveViewState(reader,{{"page",1},{"pageSelection",QVariantList{0,2}},{"pageSelectionAnchor",2},{"pageSelectionDocument",reader->fileUrl().toString()},{"opaquePositionField","retained"}});
        QCOMPARE(workspace.viewState(reader).value("pageSelectionAnchor").toInt(),2);
        WorkspaceController fresh;fresh.openFile(QUrl::fromLocalFile(path));auto *newReader=fresh.activeReader();QTRY_VERIFY(newReader->pageCount()==3 && !newReader->loading() && !newReader->pendingCommands());const auto state=fresh.viewState(newReader);
        QVERIFY(!state.contains("pageSelection") && !state.contains("pageSelectionAnchor") && !state.contains("pageSelectionDocument"));QCOMPARE(state.value("page").toInt(),1);QCOMPARE(state.value("opaquePositionField").toString(),QString("retained"));
    }

void ReaderChecks::pageSelectionAdapterMatchesTheSharedTransitionMatrix() {
        WorkspaceController workspace;
        workspace.openFile(QUrl::fromLocalFile(QCoreApplication::applicationDirPath()+"/fixtures/qt-nine-pages.pdf"));
        auto *reader=workspace.activeReader();
        QTRY_VERIFY(reader->pageCount()==9 && !reader->loading() && !reader->pendingCommands());
        const auto check=[&](const QVariantList &selected,const QVariant &anchor,double page,int intent,
                             const QVariantList &pages,int nextAnchor){
            const auto result=reader->updatePageSelection(selected,anchor,page,intent);
            QVERIFY2(!result.contains("error"),qPrintable(result.value("error").toString()));
            QCOMPARE(result.value("pages").toList(),pages);
            if(nextAnchor<0)QVERIFY(result.value("anchor").isNull());
            else QCOMPARE(result.value("anchor").toInt(),nextAnchor);
        };
        check({1,2,3},1,4,0,{4},4);            // plain click replaces
        check({2},2,6,1,{2,6},6);              // command adds and moves the anchor
        check({2,6},6,2,1,{6},2);              // command removes but keeps the removed anchor
        check({1,2},2,6,2,{1,2,3,4,5,6},2);    // shift unions and keeps the anchor
        check({5},5,0,2,{0,1,2,3,4,5},5);      // shift extends backwards
        check({1,2},QVariant(),3,2,{3},3);     // shift without an anchor replaces
        check({4,2,4},4,5,2,{2,4,5},4);        // duplicates and unsorted input canonicalize
        check({0,2,99},QVariant(),1,0,{1},1);  // stale pages are dropped, not refused
        check({0,2},99,1,2,{1},1);             // a stale anchor no longer extends
        check({0,2},QVariant(),9,0,{0,2},-1);  // a click past the document changes nothing
        QCOMPARE(reader->pageSelectionEditAnchor({4,0,2}),qint64(0));
        QCOMPARE(reader->pageSelectionEditAnchor({3,1,1}),qint64(1));
        QCOMPARE(reader->pageSelectionEditAnchor({}),qint64(-1));
    }

void ReaderChecks::concurrentWindowsKeepFrozenIndexesAndRasterConsumersIndependent() {
    const auto requestedDuration=qEnvironmentVariable("LYRA_READER_CONCURRENCY_DURATION_MS");
    bool validDuration=true;const int minimumOverlapMs=requestedDuration.isEmpty()?2000:requestedDuration.toInt(&validDuration);
    QVERIFY2(validDuration && minimumOverlapMs>=2000 && minimumOverlapMs<=120000,"Concurrency duration must be 2000..120000 ms");
    QTest::failOnWarning(QRegularExpression(QStringLiteral(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign).*")));
    // These tickets hold index admission, without inventing an extra worker on
    // the GUI thread when released during real raster activity.
    struct QueuedInteractiveAdmission {
        RasterJobs::Handle ticket=RasterJobs::enqueue();
        QFuture<void> draining;
        void release() {
            if(!ticket)return;
            RasterJobs::cancel(ticket);
            draining=QtConcurrent::run(RasterJobs::pool(),[owned=std::move(ticket)]{RasterJobs::Run finished(owned);});
        }
        ~QueuedInteractiveAdmission(){release();draining.waitForFinished();}
    };
    QTemporaryDir scratch;QVERIFY(scratch.isValid());
    const auto firstPath=scratch.filePath("first-long.pdf"),secondPath=scratch.filePath("second-long.pdf"),replacementPath=scratch.filePath("replacement-long.pdf"),shortPath=scratch.filePath("short.pdf");
    QMap<QString,QByteArray> originals;
    for(const auto &path:{firstPath,secondPath,replacementPath,shortPath}) {
        QVERIFY(QFile::copy(root+"/tests/fixtures/"+(path==shortPath?"multipage.pdf":"index-past-120.pdf"),path));
        QFile file(path);QVERIFY(file.open(QIODevice::ReadOnly));originals.insert(path,QCryptographicHash::hash(file.readAll(),QCryptographicHash::Sha256));
    }
    ReaderWindowFactory factory;
    QPointer<QQuickWindow> first=factory.createWindow(QUrl::fromLocalFile(firstPath));
    QPointer<QQuickWindow> second=factory.createWindow(QUrl::fromLocalFile(secondPath));QVERIFY(first && second);
    for(auto *window:{first.data(),second.data()})window->resize(900,680);
    QPointer<WorkspaceController> workspace=readerSurfaceForTest(first)->property("session").value<WorkspaceController *>();
    QPointer<WorkspaceController> other=readerSurfaceForTest(second)->property("session").value<WorkspaceController *>();QVERIFY(workspace && other);
    QPointer<ReaderController> primary=workspace->activeReader(),independent=other->activeReader();
    QTRY_VERIFY_WITH_TIMEOUT(primary->pageCount()==130 && independent->pageCount()==130 && !primary->pendingCommands() && !independent->pendingCommands(),15000);
    QVERIFY(settleReaderViewport(first));QVERIFY(settleReaderViewport(second));
    auto source=primary->renderSource();QVERIFY(source && source!=independent->renderSource());
    primary->submit("citations",{{"page",0}});QTRY_COMPARE_WITH_TIMEOUT(primary->pendingCommands(),0,10000);
    const auto citations=primary->data().value("citations").toList();QVERIFY(!citations.isEmpty());const auto hit=citations.first().toMap();
    auto *preview=workspace->preview();QList<QPointer<QQuickWindow>> auxiliaries;
    for(int i=0;i<2;++i) {
        preview->openAt(primary,0,hit.value("x_pt").toDouble()+hit.value("width_pt").toDouble()/2,
            hit.value("y_pt").toDouble()+hit.value("height_pt").toDouble()/2,320,200,1);
        QTRY_VERIFY_WITH_TIMEOUT(preview->visible() && !preview->loading(),10000);preview->openWindow();
        QQuickWindow *created=nullptr;
        for(auto *candidate:first->findChildren<QQuickWindow *>("pdfPreviewWindow"))if(!auxiliaries.contains(candidate))created=candidate;
        QVERIFY(created);auxiliaries.append(created);QTRY_VERIFY(created->isVisible());
    }
    QPointer<QQuickWindow> cancelledWindow=auxiliaries[0],survivor=auxiliaries[1];
    QPointer<ReaderController> cancelledReader=qobject_cast<ReaderController *>(cancelledWindow->property("previewReader").value<QObject *>());
    QPointer<ReaderController> frozen=qobject_cast<ReaderController *>(survivor->property("previewReader").value<QObject *>());QVERIFY(cancelledReader && frozen);
    QTRY_VERIFY_WITH_TIMEOUT(cancelledReader->pageCount()==130 && frozen->pageCount()==130 && !cancelledReader->pendingCommands() && !frozen->pendingCommands(),10000);
    QCOMPARE(frozen->renderSource(),source);QCOMPARE(cancelledReader->renderSource(),source);QVERIFY(frozen->snapshotReadOnly());
    QCOMPARE(source->indexStatistics().value("figureSteps").toULongLong(),qulonglong(0));
    const auto cancelledBefore=source->indexStatistics().value("cancelledQueries").toULongLong();
    QueuedInteractiveAdmission admission;QVERIFY(admission.ticket);
    primary->submit("figures");cancelledReader->submit("figures");frozen->submit("figures");independent->submit("figures");
    QTRY_VERIFY(source->indexStatistics().value("rasterDeferrals").toULongLong()>0);
    // Cancel two clients of one frozen source. The other snapshot and the other
    // main window must retain their own cancellation tokens and complete indexes.
    QVERIFY(cancelledWindow->close());workspace->newTab();
    QTRY_VERIFY_WITH_TIMEOUT(cancelledWindow.isNull() && cancelledReader.isNull(),10000);
    QTRY_COMPARE_WITH_TIMEOUT(primary->pendingCommands(),0,10000);
    QVERIFY(!primary->data().contains("figures"));QVERIFY(primary->error().isEmpty());
    QTRY_VERIFY_WITH_TIMEOUT(source->indexStatistics().value("cancelledQueries").toULongLong()>=cancelledBefore+2,10000);
    admission.release();workspace->selectTab(0);QVERIFY(settleReaderViewport(first));
    readerSurfaceForTest(first)->setProperty("fitting",false);readerSurfaceForTest(second)->setProperty("fitting",false);readerSurfaceForTest(survivor)->setProperty("fitting",false);
    const auto primaryRasters=primary->completedRasters(),otherRasters=independent->completedRasters(),snapshotRasters=frozen->completedRasters();
    int ticks=0;bool invoked=true,primaryClosing=false;QTimer traffic;traffic.setInterval(40);
    const auto cleanup=qScopeGuard([&]{traffic.stop();if(first)first->close();if(second)second->close();});
    QObject::connect(&traffic,&QTimer::timeout,&factory,[&] {
        const int turn=++ticks%3;
        if(turn==0 && !primaryClosing && first && primary) {
            invoked &= QMetaObject::invokeMethod(readerSurfaceForTest(first),"navigate",Q_ARG(QVariant,(ticks*3)%primary->pageCount()),Q_ARG(QVariant,double(ticks%4)*25));
            if(ticks%9==0)invoked &= QMetaObject::invokeMethod(readerSurfaceForTest(first),"changeZoom",Q_ARG(QVariant,ticks%18?3.1:3.65),Q_ARG(QVariant,200),Q_ARG(QVariant,180));
        }else if(turn==1 && second && independent && independent->pageCount()) {
            invoked &= QMetaObject::invokeMethod(readerSurfaceForTest(second),"navigate",Q_ARG(QVariant,(ticks*7)%independent->pageCount()),Q_ARG(QVariant,double(ticks%5)*20));
            if(ticks%9==1)invoked &= QMetaObject::invokeMethod(readerSurfaceForTest(second),"changeZoom",Q_ARG(QVariant,ticks%18==1?3.2:3.7),Q_ARG(QVariant,200),Q_ARG(QVariant,180));
        }else if(!primaryClosing && survivor && frozen) {
            invoked &= QMetaObject::invokeMethod(readerSurfaceForTest(survivor),"navigate",Q_ARG(QVariant,(ticks*5)%130),Q_ARG(QVariant,double(ticks%3)*30));
            if(ticks%9==2)invoked &= QMetaObject::invokeMethod(readerSurfaceForTest(survivor),"changeZoom",Q_ARG(QVariant,ticks%18==2?3.15:3.6),Q_ARG(QVariant,200),Q_ARG(QVariant,180));
        }
    });
    QElapsedTimer overlap;overlap.start();traffic.start();
    QTRY_VERIFY_WITH_TIMEOUT(frozen->data().contains("figures") && independent->data().contains("figures"),20000);
    for(auto *reader:{frozen.data(),independent.data()}) {
        const auto figures=reader->data().value("figures").toList();QCOMPARE(figures.size(),2);
        QSet<int> pages;for(const auto &value:figures)pages.insert(value.toMap().value("page").toInt());
        QCOMPARE(pages,QSet<int>({120,124}));QVERIFY(reader->error().isEmpty());
    }
    QTRY_VERIFY_WITH_TIMEOUT(ticks>=30 && overlap.elapsed()>=minimumOverlapMs && primary->completedRasters()>primaryRasters
        && independent->completedRasters()>otherRasters && frozen->completedRasters()>snapshotRasters,minimumOverlapMs+15000);
    const auto scanSteps=source->indexStatistics().value("figureSteps").toULongLong();QVERIFY(scanSteps>1);
    QVERIFY(!primary->data().contains("figures"));primary->submit("figures");
    QTRY_VERIFY_WITH_TIMEOUT(primary->data().contains("figures"),10000);
    QCOMPARE(source->indexStatistics().value("figureSteps").toULongLong(),scanSteps);

    // Replace a different reader during a fresh index. Its discarded result
    // must not become data for the replacement or alter either frozen preview.
    independent->openFile(QUrl::fromLocalFile(replacementPath));QTRY_VERIFY_WITH_TIMEOUT(independent->pageCount()==130 && !independent->pendingCommands(),10000);
    auto replaced=independent->renderSource();QueuedInteractiveAdmission replacementAdmission;QVERIFY(replacementAdmission.ticket);
    independent->submit("figures");QTRY_VERIFY(replaced->indexStatistics().value("rasterDeferrals").toULongLong()>0);
    independent->openFile(QUrl::fromLocalFile(shortPath));
    QTRY_VERIFY_WITH_TIMEOUT(independent->pageCount()==3 && !independent->pendingCommands(),15000);
    QVERIFY(!independent->data().contains("figures"));QVERIFY(independent->error().isEmpty());
    QTRY_VERIFY_WITH_TIMEOUT(replaced->indexStatistics().value("cancelledQueries").toULongLong()>0,10000);replacementAdmission.release();
    QCOMPARE(frozen->renderSource(),source);QCOMPARE(frozen->pageCount(),130);
    const auto primaryProgress=primary->completedRasters()-primaryRasters,snapshotProgress=frozen->completedRasters()-snapshotRasters;
    const auto replacementCancellations=replaced->indexStatistics().value("cancelledQueries").toULongLong();
    const auto sharedCancelled=source->indexStatistics().value("cancelledQueries").toULongLong()-cancelledBefore;
    const auto finalIndependentRasters=independent->completedRasters();std::weak_ptr<NativeRasterSource> frozenLifetime=source;
    frozen->requestPage(4,1.2345);QVERIFY(frozen->pendingRasters()>0);
    // A pending read can reject the first close event while Main.qml schedules
    // its existing automatic retry. Acceptance means eventual close and release.
    primaryClosing=true; // Stop sending new commands to the closing owner; the other window keeps reading.
    const bool firstCloseAccepted=first->close();
    QTRY_VERIFY_WITH_TIMEOUT(first.isNull() && survivor.isNull() && primary.isNull() && frozen.isNull(),10000);
    source.reset();QTRY_VERIFY_WITH_TIMEOUT(frozenLifetime.expired(),10000);
    QTRY_VERIFY_WITH_TIMEOUT(independent->completedRasters()>finalIndependentRasters,10000);QVERIFY(second && second->isVisible());
    traffic.stop();QVERIFY(invoked);
    QVERIFY(QMetaObject::invokeMethod(readerSurfaceForTest(second),"navigate",Q_ARG(QVariant,2),Q_ARG(QVariant,0)));
    QVERIFY(settleReaderViewport(second));QVERIFY(settleRasterWork(independent));
    auto *lastPage=visualItem(second->contentItem(),"pdfPage2");QVERIFY(lastPage);
    QTRY_VERIFY_WITH_TIMEOUT(lastPage->property("refined").toBool() && lastPage->property("texturesReady").toBool(),15000);
    QVERIFY(!second->grabWindow().isNull());QVERIFY(independent->error().isEmpty());
    const auto statistics=RasterJobs::statistics();
    QVERIFY(statistics.value("peakRunning").toInt()<=RasterJobs::maximumRunning);
    QVERIFY(statistics.value("peakQueued").toInt()<=RasterJobs::maximumQueued);
    const auto evidence=qEnvironmentVariable("LYRA_READER_CONCURRENCY_OUTPUT");
    if(!evidence.isEmpty()) {
        QSaveFile file(evidence);QVERIFY(file.open(QIODevice::WriteOnly));
        const auto data=QJsonDocument::fromVariant(QVariantMap{{"ticks",ticks},{"minimumOverlapMs",minimumOverlapMs},{"overlapMs",overlap.elapsed()},
            {"primaryRasters",primaryProgress},{"snapshotRasters",snapshotProgress},{"replacementCancellations",replacementCancellations},{"firstCloseAccepted",firstCloseAccepted},
            {"figureSteps",scanSteps},{"cancelledSharedQueries",sharedCancelled},{"injectedAdmissions",2},
            {"independentRasters",independent->completedRasters()-otherRasters},{"rasterJobs",statistics}}).toJson();
        QCOMPARE(file.write(data),qint64(data.size()));QVERIFY(file.commit());
    }
    second->close();QTRY_VERIFY_WITH_TIMEOUT(second.isNull(),10000);
    QTRY_VERIFY_WITH_TIMEOUT(RasterJobs::liveCounts().running==0 && RasterJobs::liveCounts().queued==0,10000);
    for(auto it=originals.cbegin();it!=originals.cend();++it){QFile file(it.key());QVERIFY(file.open(QIODevice::ReadOnly));QCOMPARE(QCryptographicHash::hash(file.readAll(),QCryptographicHash::Sha256),it.value());}
}
