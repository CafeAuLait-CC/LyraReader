#include "RasterCache.h"
#include "ReaderChecks.h"
#include "ReaderChecksSupport.h"
#include "ReadingPerformance.h"

void ReaderChecks::performancePanelMeasuresOnlyAttachedWindows() {
    FrameIntervals intervals;
    QVERIFY(!intervals.snapshot().contains("lastMs"));
    qint64 at = 0;
    intervals.record(at);
    QVERIFY(!intervals.snapshot().contains("p95Ms"));
    for (int i = 1; i <= 20; ++i) intervals.record(at += i * 1000);
    QCOMPARE(intervals.snapshot().value("p50Ms").toDouble(), 10.);
    QCOMPARE(intervals.snapshot().value("p95Ms").toDouble(), 19.);
    for (int i = 21; i <= 140; ++i) intervals.record(at += i * 1000);
    const auto full = intervals.snapshot();
    QCOMPARE(full.value("count").toInt(), 120);
    QCOMPARE(full.value("lastMs").toDouble(), 140.);
    QCOMPARE(full.value("p50Ms").toDouble(), 80.);
    QCOMPARE(full.value("p95Ms").toDouble(), 134.);

    ReadingPerformance monitor;
    QQuickWindow first;
    QVERIFY(monitor.snapshot().isEmpty());
    monitor.setWindow(&first);
    QVERIFY(!monitor.snapshot().contains("lastMs"));
    QVERIFY(QMetaObject::invokeMethod(&first, "frameSwapped"));
    QTRY_COMPARE(monitor.snapshot().value("frames").toInt(), 1);
    QVERIFY(!monitor.snapshot().contains("lastMs"));
    QVERIFY(QMetaObject::invokeMethod(&first, "frameSwapped"));
    QTRY_COMPARE(monitor.snapshot().value("count").toInt(), 1);
    QVERIFY(monitor.snapshot().contains("p95Ms"));
    {
        QQuickWindow second;
        monitor.setWindow(&second);
        QVERIFY(QMetaObject::invokeMethod(&first, "frameSwapped"));
        QVERIFY(QMetaObject::invokeMethod(&second, "frameSwapped"));
        QTRY_COMPARE(monitor.snapshot().value("frames").toInt(), 1);
        QVERIFY(!monitor.snapshot().contains("lastMs"));
    }
    QVERIFY(monitor.snapshot().isEmpty());
    monitor.setWindow(&first);
    monitor.setWindow(nullptr);
    QSignalSpy changed(&monitor, &ReadingPerformance::snapshotChanged);
    QVERIFY(QMetaObject::invokeMethod(&first, "frameSwapped"));
    QTest::qWait(320);
    QCOMPARE(changed.size(), 0);
    QVERIFY(monitor.snapshot().isEmpty());
}

void ReaderChecks::performancePanelUsesTheReaderDrawerAndKeyboard() {
    ReadingPreferenceGuard preferences;
    NativeCorpus::Viewer view;
    auto *window = view.window;
    QVERIFY(window);
    QTest::failOnWarning(QRegularExpression(".*(TypeError:|Binding loop|ReferenceError:|Unable to assign|is not a function).*"));
    auto *surface = readerSurfaceForTest(window);
    surface->setProperty("reduceMotion", true);
    window->resize(1250, 860);
    auto *action = window->findChild<QObject *>("performanceAction");
    QVERIFY(action && !action->property("enabled").toBool());
    view.workspace.openFile(QUrl::fromLocalFile(root + "/tests/fixtures/multipage.pdf"));
    auto *reader = view.workspace.activeReader();
    QTRY_VERIFY(reader->pageCount() == 3 && !reader->pendingCommands());
    QVERIFY(settleReaderViewport(window));
    window->requestActivate();
    QTRY_COMPARE(QGuiApplication::focusWindow(), window);
    QVERIFY(QMetaObject::invokeMethod(surface, "focusReadingView"));
    QTRY_VERIFY(action->property("enabled").toBool());
    auto panel = [&] { return visualItem(window->contentItem(), "performancePanel"); };
    auto shortcut = [&] { QTest::keyClick(window, Qt::Key_P, Qt::ControlModifier | Qt::AltModifier); };
    QVERIFY(!panel());
    surface->setProperty("overviewVisible", true);
    shortcut();
    QTRY_VERIFY(panel() && panel()->isVisible());
    QVERIFY(!surface->property("overviewVisible").toBool());
    QVERIFY(!surface->property("aiPanelVisible").toBool());
    QPointer<ReadingPerformance> monitor = panel()->findChild<ReadingPerformance *>();
    QVERIFY(monitor && monitor->window() == window);
    QCOMPARE(monitor->snapshot().value("budgetMiB").toInt(), RasterCache::budgetMiB());
    QTRY_VERIFY(monitor->snapshot().value("frames").toInt() > 0);
    const auto directory = qEnvironmentVariable("LYRA_READER_CHECK_SNAPSHOTS");
    if (!directory.isEmpty()) QVERIFY(window->grabWindow().save(directory + "/performance-light.png"));
    QTest::keyClick(window, Qt::Key_Escape);
    QTRY_VERIFY(monitor.isNull());
    QVERIFY(!surface->property("performancePanelVisible").toBool());

    QVERIFY(QMetaObject::invokeMethod(surface, "showAiPanel", Q_ARG(QVariant, true)));
    QTRY_VERIFY(surface->property("aiPanelVisible").toBool());
    shortcut();
    QTRY_VERIFY(panel() && panel()->isVisible());
    QVERIFY(!surface->property("aiPanelVisible").toBool());
    surface->setProperty("appearance", "dark");
    window->resize(720, 600);
    QVERIFY(QMetaObject::invokeMethod(surface, "resizeAiPanel", Q_ARG(QVariant, 280), Q_ARG(QVariant, false)));
    QTRY_COMPARE(qRound(panel()->width()), 280);
    auto *scroll = visualItem(panel(), "performanceScroll");
    QVERIFY(scroll);
    QTRY_VERIFY(scroll->height() > 0 && scroll->property("contentHeight").toDouble() > scroll->height());
    scroll->forceActiveFocus(Qt::TabFocusReason);
    QTRY_VERIFY(scroll->hasActiveFocus());
    QTest::keyClick(window, Qt::Key_End);
    QTRY_VERIFY(scroll->property("contentY").toDouble() > 0);
    if (!directory.isEmpty()) QVERIFY(window->grabWindow().save(directory + "/performance-dark.png"));
    QVERIFY(QMetaObject::invokeMethod(surface, "setFocusReadingMode", Q_ARG(QVariant, true)));
    QTRY_VERIFY(!panel());
    QVERIFY(surface->property("performancePanelVisible").toBool());
    QVERIFY(QMetaObject::invokeMethod(surface, "setFocusReadingMode", Q_ARG(QVariant, false)));
    QTRY_VERIFY(panel() && panel()->isVisible());
    QVERIFY(QMetaObject::invokeMethod(surface, "showAiPanel", Q_ARG(QVariant, true)));
    QTRY_VERIFY(!panel());
    QVERIFY(surface->property("aiPanelVisible").toBool());
    shortcut();
    QTRY_VERIFY(panel());
    QVERIFY(QMetaObject::invokeMethod(surface, "setSecondaryRow", Q_ARG(QVariant, "edit"), Q_ARG(QVariant, false)));
    QTRY_VERIFY(!panel());
    shortcut();
    QTRY_VERIFY(panel());
    QCOMPARE(surface->property("secondaryRow").toString(), QString{});
    view.workspace.showHome();
    QTRY_VERIFY(!panel());
    QVERIFY(!action->property("enabled").toBool());
    QVERIFY(!surface->property("performancePanelVisible").toBool());
}
