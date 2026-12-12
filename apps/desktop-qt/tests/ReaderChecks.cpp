#include "ReaderChecks.h"
#include "ReaderChecksSupport.h"

void ReaderChecks::init() {
        // Content-identical fixtures intentionally share a reading-position alias within a
        // case. Across cases, remove only our process-owned scratch position data; never
        // clear an explicitly supplied settings root or unrelated preferences.
        if(ownedSettingsRoot.isEmpty())return;
        QSettings settings;
        const QFileInfo file(settings.fileName());
        const auto relative=QDir(ownedSettingsRoot).relativeFilePath(file.absoluteFilePath());
        QVERIFY(!relative.startsWith("../") && !QDir::isAbsolutePath(relative));
        const auto positions=file.dir().absoluteFilePath(file.completeBaseName()+"-reading-positions.json");
        QVERIFY(!QFileInfo(positions).isSymLink());
        if(QFile::exists(positions))QVERIFY(QFile::remove(positions));
        settings.remove("reader/positions");settings.sync();QCOMPARE(settings.status(),QSettings::NoError);
    }

void ReaderChecks::initTestCase() {
        QCOMPARE(lyra_reader_desktop_abi_version(),LYRA_READER_DESKTOP_ABI_VERSION);
        int slotCount=0;
        for(int i=metaObject()->methodOffset();i<metaObject()->methodCount();++i)
            if(metaObject()->method(i).methodType()==QMetaMethod::Slot)++slotCount;
        qInfo()<<"Qt registered slots:"<<slotCount;
        if(QGuiApplication::platformName()=="wayland" || QGuiApplication::platformName()=="xcb")
            qputenv("QSG_INFO","1");
        qInfo() << "Qt test platform:" << QGuiApplication::platformName() << "requested graphics:" << graphicsBackend;
        if (qEnvironmentVariableIsSet("LYRA_READER_REQUIRE_NATIVE_QT")) {
            QVERIFY(QGuiApplication::platformName() == "wayland" || QGuiApplication::platformName() == "xcb");
        }
        registerReaderTypes();
        // Existing UI fixtures isolate their original task flow. Prereading
        // cases below explicitly remove/replace this seed to exercise Ask's default.
        QSettings saved;saved.setValue("reader/preferences/aiPrereadingPolicy","never");saved.sync();
    }

int main(int argc, char **argv) {
    if(argc>1 && QByteArray(argv[1])=="--quit-recovery-child")return quitRecoveryChild(argc,argv);
    if(argc>1 && QByteArray(argv[1])=="--region-autosave-crash-child")return regionAutosaveCrashChild(argc,argv);
    QTemporaryDir documentCacheDirectory;
    if(!documentCacheDirectory.isValid())return 2;
    qputenv("LYRA_READER_DOCUMENT_CACHE_DIR",documentCacheDirectory.path().toUtf8());
    qputenv("XDG_CACHE_HOME",(documentCacheDirectory.path()+"/native-cache").toUtf8());
    qputenv("LYRA_READER_INDEX_CACHE","disabled");
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication application(argc, argv);
    application.setQuitOnLastWindowClosed(false);
    QFontDatabase::addApplicationFont(QStringLiteral(":/fonts/LyraReaderSansSC-Regular.ttf"));
    QCoreApplication::setOrganizationName("LyraReaderChecks");
    QCoreApplication::setApplicationName("LyraReaderChecks");
    QGuiApplication::setDesktopFileName("com.alex.LyraReaderChecks");
    QTemporaryDir settingsDirectory;
    if(!settingsDirectory.isValid())return 2;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,qEnvironmentVariable("LYRA_READER_CHECK_SETTINGS_ROOT",settingsDirectory.path()));
    QQuickStyle::setStyle("Fusion");
    if (argc < 2) return 2;
    ReaderChecks checks;
    checks.root = QDir(QString::fromLocal8Bit(argv[1])).absolutePath();
    if(!qEnvironmentVariableIsSet("LYRA_READER_CHECK_SETTINGS_ROOT"))checks.ownedSettingsRoot=settingsDirectory.path();
    // Remove the fixture root; preserve QTest's optional function/filter arguments.
    QList<char *> testArguments{argv[0]};
    for(int i=2;i<argc;++i) {
        if(QByteArray(argv[i])=="--interactive-handoff") {
            checks.interactiveHandoff=true;qputenv("QTEST_FUNCTION_TIMEOUT","600000");continue;
        }
        if(QByteArray(argv[i])!="--graphics"){testArguments.append(argv[i]);continue;}
        if(!checks.graphicsBackend.isEmpty() || i+1>=argc){qCritical("Specify --graphics once, followed by auto, vulkan, opengl or software.");return 2;}
        checks.graphicsBackend=QString::fromLocal8Bit(argv[++i]);
        if(checks.graphicsBackend=="vulkan")QQuickWindow::setGraphicsApi(QSGRendererInterface::Vulkan);
        else if(checks.graphicsBackend=="opengl")QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);
        else if(checks.graphicsBackend=="software")QQuickWindow::setSceneGraphBackend(QStringLiteral("software"));
        else if(checks.graphicsBackend!="auto"){qCritical("Unknown graphics backend. Use auto, vulkan, opengl or software.");return 2;}
    }
    // Native launch presets may omit QTest options. Keep failed checks from
    // automatically attaching a debugger or inspecting process memory.
    char noCrashHandler[]="-nocrashhandler";
    const bool hasNoCrashHandler=std::any_of(testArguments.cbegin(),testArguments.cend(),
        [](const char *argument){return qstrcmp(argument,"-nocrashhandler")==0;});
    if(!hasNoCrashHandler)testArguments.append(noCrashHandler);
    return QTest::qExec(&checks,int(testArguments.size()),testArguments.data());
}
