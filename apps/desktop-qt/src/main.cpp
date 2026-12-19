#include "ReadingPerformance.h"
#include "SelectionGrabber.h"
#include "ApplicationIcon.h"
#include "DisplayCalibration.h"
#include "WindowGeometryActivity.h"
#include "ReadingTextGeometry.h"
#include "AnnotationPassageText.h"
#include "ReadingMarkdown.h"
#include "ReadingScrollMemory.h"
#include "ReadingSourceHighlight.h"
#include "WheelPolicy.h"
#include "AuditController.h"
#include "NavigationController.h"
#include "FileDialogNavigation.h"
#include "AuxiliaryWindowPolicy.h"
#include "PageItem.h"
#include "CropItem.h"
#include "ContentDragItem.h"
#include "ReaderController.h"
#include "ReadingTargets.h"
#include "WorkspaceController.h"
#include "ReaderWindowFactory.h"
#include "RenderTrace.h"
#include "QuitCoordinator.h"
#include "AnnotationOverlay.h"
#include "NativeRaster.h"
#include <QCommandLineParser>
#include <QFileInfo>
#include <QApplication>
#include <QFontDatabase>
#include <QQmlApplicationEngine>
#include <QQmlEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QStandardPaths>
#include <QTimer>

static const char *graphicsName(QSGRendererInterface::GraphicsApi api) {
    switch (api) {
    case QSGRendererInterface::OpenGL: return "OpenGL";
    case QSGRendererInterface::Vulkan: return "Vulkan";
    case QSGRendererInterface::Direct3D11: return "Direct3D11";
    case QSGRendererInterface::Direct3D12: return "Direct3D12";
    case QSGRendererInterface::Metal: return "Metal";
    case QSGRendererInterface::Software: return "Software";
    default: return "Other";
    }
}

int main(int argc, char **argv) {
    QApplication application(argc, argv);
    installApplicationIcon();
    if(lyra_reader_desktop_abi_version()!=LYRA_READER_DESKTOP_ABI_VERSION){qCritical("The Rust document service version does not match this application.");return 2;}
    QFontDatabase::addApplicationFont(QStringLiteral(":/fonts/LyraReaderSansSC-Regular.ttf"));
    QCoreApplication::setApplicationName(QStringLiteral("LyraReader"));
    QCoreApplication::setOrganizationName(QStringLiteral("Alex"));
    QCoreApplication::setOrganizationDomain(QStringLiteral("alex.com"));
    application.installEventFilter(QuitCoordinator::instance());
    QObject::connect(QuitCoordinator::instance(),&QuitCoordinator::accepted,&application,&QCoreApplication::quit,Qt::QueuedConnection);
    // Installed builds have a desktop entry the portal can resolve. An uninstalled
    // development binary should not register a nonexistent desktop identity.
    if (!QStandardPaths::locate(QStandardPaths::GenericDataLocation,
            QStringLiteral("applications/com.alex.lyrareader.desktop")).isEmpty())
        QGuiApplication::setDesktopFileName(QStringLiteral("com.alex.lyrareader"));
    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("LyraReader native Qt PDF reader"));
    parser.addHelpOption();
    parser.addPositionalArgument(QStringLiteral("file"), QStringLiteral("Local PDFs to open in tabs"),
                                 QStringLiteral("[file ...]"));
    parser.addOption({QStringLiteral("quit-after"), QStringLiteral("Exit after N milliseconds (development check)"), QStringLiteral("ms")});
    parser.addOption({QStringLiteral("snapshot"), QStringLiteral("Save a window snapshot before quitting (development check)"), QStringLiteral("path")});
    parser.addOption({QStringLiteral("render-trace"),QStringLiteral("Record bounded Qt scene diagnostics to a new JSONL file; no presentation timestamps"),QStringLiteral("new-path")});
    parser.addOption({QStringLiteral("graphics"), QStringLiteral("Graphics backend: auto, vulkan, opengl, software"), QStringLiteral("backend"), QStringLiteral("auto")});
    parser.process(application);
    const auto graphics = parser.value(QStringLiteral("graphics"));
    if (graphics == QStringLiteral("vulkan")) QQuickWindow::setGraphicsApi(QSGRendererInterface::Vulkan);
    else if (graphics == QStringLiteral("opengl")) QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);
    else if (graphics == QStringLiteral("software")) QQuickWindow::setSceneGraphBackend(QStringLiteral("software"));
    else if (graphics != QStringLiteral("auto")) { qCritical() << "Unknown graphics backend:" << graphics; return 2; }
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE")) {
#ifdef Q_OS_WIN
        QQuickStyle::setStyle(QStringLiteral("FluentWinUI3"));
#else
        QQuickStyle::setStyle(QStringLiteral("Fusion"));
#endif
    }
    qmlRegisterUncreatableType<ReaderController>("LyraReader", 1, 0, "ReaderController", QStringLiteral("Created by the application"));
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
    qmlRegisterType<PageItem>("LyraReader", 1, 0, "PdfPage");
    qmlRegisterType<CropItem>("LyraReader",1,0,"PdfCrop");
    qmlRegisterType<SelectionGrabber>("LyraReader",1,0,"SelectionGrabber");
    qmlRegisterType<ContentDragItem>("LyraReader",1,0,"ContentDragPreview");
    qmlRegisterType<AnnotationOverlay>("LyraReader",1,0,"PdfAnnotations");
    std::shared_ptr<RenderTrace::Sink> renderTrace;
    if(parser.isSet(QStringLiteral("render-trace"))) {
        renderTrace=RenderTrace::Sink::file(parser.value(QStringLiteral("render-trace")));
        if(!renderTrace){qCritical()<<"Invalid render trace output options.";return 2;}
    }
    int result=0;
    {
        ReaderWindowFactory windows;windows.setRenderTraceSink(renderTrace);
        QObject::connect(&windows,&ReaderWindowFactory::windowCreated,&application,[](QQuickWindow *created) {
            QObject::connect(created,&QQuickWindow::sceneGraphInitialized,created,[created] {
                qInfo()<<"lyra-reader-qt-backend:"<<QGuiApplication::platformName()
                       <<"graphicsApi="<<graphicsName(created->rendererInterface()->graphicsApi());
            },Qt::DirectConnection);
        });
        auto *window=windows.createWindow();
        if (!window) return 1;
        const auto files = parser.positionalArguments();
        if (!files.isEmpty()) {
            auto *workspace=window->property("session").value<WorkspaceController *>();
            if (workspace) for (const auto &file:files) workspace->openFile(QUrl::fromLocalFile(QFileInfo(file).absoluteFilePath()));
        }
        if (parser.isSet(QStringLiteral("quit-after"))) {
            bool ok = false;
            const int duration = parser.value(QStringLiteral("quit-after")).toInt(&ok);
            if (!ok || duration < 1) return 2;
            const auto snapshot = parser.value(QStringLiteral("snapshot"));
            QTimer::singleShot(duration, &application, [&application, window=QPointer<QQuickWindow>(window), snapshot] {
                if(!window){application.quit();return;}
                if (!snapshot.isEmpty()) {
                    if (auto *sidebar = window->findChild<QObject *>(QStringLiteral("pagesSidebar")))
                        qInfo() << "lyra-reader-qt-sidebar:" << "height=" << sidebar->property("height")
                            << "contentHeight=" << sidebar->property("contentHeight")
                            << "contentY=" << sidebar->property("contentY")
                            << "originY=" << sidebar->property("originY")
                            << "current=" << sidebar->property("currentIndex");
                }
                if (!snapshot.isEmpty() && !window->grabWindow().save(snapshot)) {
                    qCritical() << "Could not save window snapshot" << snapshot;
                    application.exit(3);
                    return;
                }
                application.quit();
            });
        }
        result=application.exec();
    }
    // All QML engines and scene observers are gone before the diagnostic writer stops.
    if(renderTrace) {
        renderTrace->finish();
        if(!renderTrace->error().isEmpty()){qCritical().noquote()<<renderTrace->error();if(!result)result=3;}
    }
    return result;
}
