#include "ReaderChecks.h"
#include "ReaderChecksSupport.h"

#ifdef LYRA_READER_FILE_MANAGER_DBUS
#include <QDBusConnection>
#include <QDBusContext>
#include <QDBusError>
#include <QStandardPaths>

class FileManagerProbe final : public QObject, protected QDBusContext {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.FileManager1")
public:
    QList<QStringList> selections;
    QList<QUrl> folders;
    QDBusError::ErrorType error = QDBusError::NoError;
public slots:
    Q_SCRIPTABLE void ShowItems(const QStringList &urls, const QString &) {
        selections.append(urls);
        if (error != QDBusError::NoError) sendErrorReply(error, "Test reply");
    }
    void openFolder(const QUrl &url) { folders.append(url); }
};
#endif

void ReaderChecks::fileManagerSelectsTheClickedDocumentAndHandlesMissingSupport() {
#ifndef LYRA_READER_FILE_MANAGER_DBUS
    QSKIP("FileManager1 requires the optional Linux Qt D-Bus module");
#else
    // Never register a file manager on the user's bus or open a real folder.
    const auto parent = qgetenv("LYRA_READER_TEST_PARENT_BUS");
    if (parent.isNull()) {
        const auto runner = QStandardPaths::findExecutable("dbus-run-session");
        if (runner.isEmpty()) QSKIP("No private D-Bus runner");
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert("LYRA_READER_TEST_PARENT_BUS", "parent:" + env.value("DBUS_SESSION_BUS_ADDRESS"));
        env.insert("QT_QPA_PLATFORM", "offscreen");
        env.insert("QT_QUICK_BACKEND", "software");
        env.remove("LYRA_READER_REQUIRE_NATIVE_QT");
        env.remove("LYRA_READER_CHECK_SETTINGS_ROOT");
        QProcess child;
        child.setProcessEnvironment(env);
        child.setProcessChannelMode(QProcess::MergedChannels);
        child.start(runner, {"--", QCoreApplication::applicationFilePath(), root, QTest::currentTestFunction()});
        QVERIFY(child.waitForFinished(30000));
        QCOMPARE(child.exitStatus(), QProcess::NormalExit);
        QVERIFY2(child.exitCode() == 0, child.readAll().constData());
        return;
    }
    const auto address = qgetenv("DBUS_SESSION_BUS_ADDRESS");
    QVERIFY(!address.isEmpty() && parent != "parent:" + address);
    FileManagerProbe probe;
    auto server = QDBusConnection::connectToBus(QDBusConnection::SessionBus, "test-file-manager");
    QVERIFY(server.registerObject("/org/freedesktop/FileManager1", &probe, QDBusConnection::ExportScriptableSlots));
    QVERIFY(server.registerService("org.freedesktop.FileManager1"));
    QDesktopServices::setUrlHandler("file", &probe, "openFolder");
    const auto cleanup = qScopeGuard([] {
        QDesktopServices::unsetUrlHandler("file");
        QDBusConnection::disconnectFromBus("test-file-manager");
    });

    QTemporaryDir scratch;
    QVERIFY(scratch.isValid());
    NativeCorpus::Viewer view;
    auto *window = view.window;
    QVERIFY(window);
    const auto first = QUrl::fromLocalFile(scratch.filePath("one #50% & γ.pdf"));
    for (const auto &url : {first, QUrl::fromLocalFile(scratch.filePath("two.pdf"))}) {
        QVERIFY(QFile::copy(root + "/tests/fixtures/text-page.pdf", url.toLocalFile()));
        view.workspace.openFile(url);
        QTRY_COMPARE(view.workspace.activeReader()->pageCount(), 1);
    }
    QVERIFY(settleReaderViewport(window));
    auto *active = view.workspace.activeReader();
    auto *tab = visualItem(window->contentItem(), "tabSurface0");
    auto *action = window->findChild<QQuickItem *>("tabFileLocation");
    QVERIFY(tab && action);
    QSignalSpy failures(&view.workspace, &WorkspaceController::fileManagerFailed);
    QTest::mouseClick(window, Qt::RightButton, Qt::NoModifier, tab->mapToScene({20, 15}).toPoint());
    QTRY_VERIFY(action->isVisible() && action->isEnabled());
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, action->mapToScene(action->boundingRect().center()).toPoint());
    QTRY_COMPARE(probe.selections.size(), 1);
    QCOMPARE(probe.selections.first(), QStringList{first.toString(QUrl::FullyEncoded)});
    QCOMPARE(view.workspace.activeReader(), active);
    QCOMPARE(probe.folders.size(), 0);

    probe.error = QDBusError::UnknownMethod;
    view.workspace.showInFileManager(first);
    QTRY_COMPARE(probe.folders.size(), 1);
    QCOMPARE(probe.folders.first(), QUrl::fromLocalFile(scratch.path()));
    QCOMPARE(failures.size(), 0);
    probe.error = QDBusError::AccessDenied;
    view.workspace.showInFileManager(first);
    QTRY_COMPARE(failures.size(), 1);
    QCOMPARE(probe.folders.size(), 1);

    view.workspace.showInFileManager(QUrl::fromLocalFile(scratch.filePath("missing.pdf")));
    QCOMPARE(probe.folders.size(), 2);
    view.workspace.showInFileManager(QUrl("https://example.invalid/paper.pdf"));
    view.workspace.showInFileManager(QUrl("file://example.invalid/paper.pdf"));
    view.workspace.showInFileManager(QUrl::fromLocalFile(scratch.filePath("missing/file.pdf")));
    QCOMPARE(failures.size(), 4);
    QCOMPARE(probe.folders.size(), 2);
    QCOMPARE(probe.selections.size(), 3);

    view.workspace.showHome();
    QTRY_VERIFY(visualItem(window->contentItem(), "recentDocument0"));
    auto *card = visualItem(window->contentItem(), "recentDocument0");
    const QUrl recent(card->property("fileUrl").toString());
    QCOMPARE(recent.fileName(), QString("two.pdf"));
    auto *locate = window->findChild<QQuickItem *>("recentFileLocation");
    QVERIFY(locate);
    card->forceActiveFocus(Qt::TabFocusReason);
    QTRY_VERIFY(card->hasActiveFocus());
    QTest::keyClick(window, Qt::Key_Menu);
    QTRY_VERIFY(locate->isVisible() && locate->isEnabled());
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, locate->mapToScene(locate->boundingRect().center()).toPoint());
    QTRY_COMPARE(failures.size(), 5);
    QCOMPARE(probe.selections.last(), QStringList{recent.toString(QUrl::FullyEncoded)});
    QCOMPARE(probe.folders.size(), 2);
    QCOMPARE(view.workspace.activeIndex(), -1);
    auto *notice = visualItem(window->contentItem(), "recentFileNotice");
    QVERIFY(notice && notice->isVisible());
    QCOMPARE(notice->property("message").toString(), failures.last().first().toString());
    QVERIFY(QMetaObject::invokeMethod(notice, "dismissed"));
    QTRY_VERIFY(!visualItem(window->contentItem(), "recentFileNotice"));
#endif
}

#include "ReaderChecksFileManager.moc"
