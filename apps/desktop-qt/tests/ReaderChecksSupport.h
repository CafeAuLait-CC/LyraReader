#pragma once
#include "ReaderSurfaceTestSupport.h"
#include <QEventLoop>
#include <limits>
#include <QEasingCurve>
#include "DisplayCalibration.h"
#include "WindowGeometryActivity.h"
#include "ReadingTextGeometry.h"
#include "ReadingTargets.h"
#include "AnnotationPassageText.h"
#include "ReadingMarkdown.h"
#include "ReadingScrollMemory.h"
#include "ReadingSourceHighlight.h"
#include "WheelPolicy.h"
#include "ReadingTermController.h"
#include <QFutureWatcher>
#include "AuditController.h"
#include "NavigationController.h"
#include "FileDialogNavigation.h"
#include "AuxiliaryWindowPolicy.h"
#include "ReaderController.h"
#include "PageItem.h"
#include "CropItem.h"
#include "ContentDragItem.h"
#include "PaperAppearance.h"
#include "PdfPrintJob.h"
#include "NativeRaster.h"
#include "RecentCoverCache.h"
#include "PreviewController.h"
#include "MockChatServer.h"
#include "PerformanceRecorder.h"
#include "RenderTraceTestSupport.h"
#include "NativeCorpusChecks.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QFileInfo>
#include <QCryptographicHash>
#include <QSaveFile>
#include <QSysInfo>
#include <QUuid>
#include <QPrinter>
#include <QPrintDialog>
#include <QPainter>
#include <QPdfWriter>
#include <QScopeGuard>
#include <QSemaphore>
#include <QThreadPool>
#include <QtConcurrentRun>
#include "RasterCache.h"
#include "AnnotationOverlay.h"
#include "WorkspaceController.h"
#include "ReaderWindowFactory.h"
#include <QApplication>
#include <QMetaMethod>
#include <QClipboard>
#include <QBuffer>
#include <QAccessible>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QDir>
#include <QDirIterator>
#include <QDesktopServices>
#include <QSignalBlocker>
#include <QSignalSpy>
#include <QAbstractItemModelTester>
#include <QQmlApplicationEngine>
#include <QQmlError>
#include <QQmlContext>
#include <QJSValue>
#include <QUrlQuery>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QDragEnterEvent>
#include <QMimeData>
#include <QQmlExpression>
#include <QProcess>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QStyleHints>
#include <QQuickItemGrabResult>
#include <QQuickTextDocument>
#include <QTextCursor>
#include <QTextBoundaryFinder>
#include <QTextDocument>
#include <QTextBlock>
#include <QTextLayout>
#include <QAbstractTextDocumentLayout>
#include <QTextTable>
#include <QRegularExpression>
#include <QQmlProperty>
#include <QMetaProperty>
#include <QSGRendererInterface>
#include <QSettings>
#include <QTemporaryDir>
#include <QtTest>
#include <functional>
#include <thread>
#include <vector>
#include <atomic>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include "ReaderChecksFixtures.h"


QRectF nativeMathGlyphInk(const QTextDocument *document,const QString &glyph,int from=0);

void registerReaderTypes();

// A real process boundary: no QObject destructors or cleanup can retire the crash fixture.
int quitRecoveryChild(int argc,char **argv);

// This headless worker exits while HTTP is still in flight, without destructors,
// cancellation or an explicit Save. Only the already completed timer write survives.
int regionAutosaveCrashChild(int argc,char **argv);

QQuickItem *visualItem(QQuickItem *root,const QString &name);
// Read-only UI inspection must preserve its model and use real native key events.
void verifyReadOnlyKeyboard(QQuickWindow *window,QQuickItem *field,bool allowEmpty=false);
QQuickItem *visibleReadOnlyText(QQuickItem *item,const QString &text);
bool clickDialogButton(QQuickWindow *window,QObject *dialog,const QString &text);

QStringList qmlBindingLoops(const QSignalSpy &warnings);

// A native compositor can acknowledge a different initial size after engine data
// is ready. Drain that configuration and the viewport's queued fit before input.
bool settleReaderViewport(QQuickWindow *window,QObject *surface=nullptr);

// Wait for the native layout and its clipping bounds before injecting a pointer.
// A fully enabled control can still lie outside an unfolding or newly resized card.
bool settleRegionControl(QQuickWindow *window,QQuickItem *card,QQuickItem *control,ReaderController *reader);

bool settleRasterWork(ReaderController *reader);
