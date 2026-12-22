#include "WorkspaceController.h"
#include "PdfPrintJob.h"
#include "LocalFileIdentity.h"
#include "RecentCoverCache.h"
#include "DateFormatting.h"
#include "RenderBudget.h"
#include "RasterCache.h"
#include <QPrinter>
#include <QPrintDialog>
#include <QPointer>
#include <QFileInfo>
#include <QDir>
#include <QUuid>
#include <QSettings>
#include <QLockFile>
#include <QStandardPaths>
#include <QJsonArray>
#include <QJSValue>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlEngine>
#include <QScopeGuard>
#include <QByteArray>
#include <QClipboard>
#include <QMimeData>
#include <QGuiApplication>
#include <QWindow>
#include <QHash>
#include <QScreen>
#include <algorithm>
#include <QQuickItem>
#include <QQuickWindow>
#include <QDesktopServices>
#ifdef LYRA_READER_FILE_MANAGER_DBUS
#include <QDBusConnection>
#include <QDBusError>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#endif
#include <QCryptographicHash>
#include <QSaveFile>
#include <QTimer>
#include <QDateTime>
#include <QFutureWatcher>
#include <QThreadPool>
#include <QThread>
#include <QtConcurrentRun>
#include <atomic>
#include <cmath>
#include <optional>
#include <functional>

namespace {
QList<WorkspaceController *> &workspaces() {static QList<WorkspaceController *> all;return all;}
QVariantMap &readingPresetState() {static QVariantMap state;return state;}
qulonglong &readingPresetRevision() {static qulonglong revision=0;return revision;}
qulonglong &cacheBudgetRevision() {static qulonglong revision=0;return revision;}
qulonglong &focusBorderRevision() {static qulonglong revision=0;return revision;}
qulonglong &regionStyleRevision() {static qulonglong revision=0;return revision;}
// UI-owned retry state: a failed settings flush must not turn a later same-value
// Save into a no-op before the native readers have received the durable value.
QSet<QString> &readingWorkflowPublicationPending() {static QSet<QString> pending;return pending;}
QVariantList normalizedRecents(const QVariantList &entries) {
    QVariantList result;QSet<QString> seen;
    for(const auto &value:entries) {
        auto entry=value.toMap();const QUrl url(entry.value(QStringLiteral("url")).toString());
        if(!url.isLocalFile())continue;
        const QFileInfo file(url.toLocalFile());const auto normalized=QUrl::fromLocalFile(file.absoluteFilePath()).toString();
        if(seen.contains(normalized))continue;
        seen.insert(normalized);
        const auto title=entry.value(QStringLiteral("title")).toString();
        entry.insert(QStringLiteral("url"),normalized);
        entry.insert(QStringLiteral("title"),title.isEmpty()?file.fileName():title);
        entry.insert(QStringLiteral("displayTitle"),file.completeBaseName());
        const auto opened=QDateTime::fromString(entry.value(QStringLiteral("openedAt")).toString(),Qt::ISODateWithMs);
        entry.insert(QStringLiteral("openedDate"),opened.isValid()
            ? DateFormatting::format(QStringLiteral("medium"),opened.toLocalTime().date().toString(Qt::ISODate)).value(QStringLiteral("text")).toString() : QString{});
        result.append(entry);
        if(result.size()==100)break;
    }
    return result;
}
QThreadPool *coverPool() {static QThreadPool pool;static const bool ready=[] {pool.setMaxThreadCount(1);pool.setThreadPriority(QThread::LowPriority);return true;}();Q_UNUSED(ready);return &pool;}
std::atomic_int &coverJobs(){static std::atomic_int jobs{0};return jobs;}
// ── Saved reading positions ──────────────────────────────────────────────────────────────────
// The identity rule (DocumentId primary, content-SHA alias, canonical-path fallback, one-time
// migration, verified carry, pruning) lives in Rust: lyra-reader-session::reading_position, the
// port of the macOS ReadingPositionStore. This file only translates the Qt shell's inputs (the
// open document's engine identity and its historical QSettings keys) and applies the returned
// key retirements. No identity decision is made here.
// The store lives next to the shell's own settings file, so a redirected or portable
// configuration follows it (including the check suite's scratch directory). The identity keys
// inside are the shared v2 shape, not QSettings keys.
QString positionStorePath() {
    // Re-resolved on every call: the check suite redirects QSettings to a scratch directory, and
    // a cached first path would leak positions between test cases. The adapter creates the
    // directory when it first writes.
    const QFileInfo settings(QSettings().fileName());
    if (settings.fileName().isEmpty()) return {};
    return settings.dir().absoluteFilePath(settings.completeBaseName() + QStringLiteral("-reading-positions.json"));
}
bool &positionsPruned() {static bool pruned=false;return pruned;}
QString legacyPositionHash(const QByteArray &encoded) {
    return QString::fromLatin1(QCryptographicHash::hash(encoded, QCryptographicHash::Sha256).toHex());
}
// The engine identity of the open document. Rust computed the canonical path and the digest, so
// the shell never has to guess how a symlink or a replacement is spelled.
QJsonObject positionIdentity(const ReaderController *reader) {
    QJsonObject identity;
    const auto data = reader ? reader->data().value(QStringLiteral("document_identity")).toMap() : QVariantMap{};
    const auto insert = [&](const char *field, const QString &value) {
        if (!value.isEmpty()) identity.insert(QString::fromLatin1(field), value);
    };
    insert("canonical_path", data.value(QStringLiteral("canonical_path")).toString());
    insert("document_id", data.value(QStringLiteral("document_id")).toString());
    insert("content_sha256", data.value(QStringLiteral("sha256")).toString());
    return identity;
}
// The Qt 29 historical index: reader/positions/<sha256(QUrl::toEncoded())>. Only the open
// document's spellings are offered, in the order the rule should try them; the rule decides
// whether an entry is adopted and which keys may be retired.
QJsonArray legacyPositionEntries(const ReaderController *reader) {
    QJsonArray result;
    if (!reader || !reader->fileUrl().isLocalFile()) return result;
    const auto path = reader->fileUrl().toLocalFile();
    if (path.isEmpty()) return result;
    QList<QByteArray> spellings{QUrl::fromLocalFile(path).toEncoded(), QUrl::fromLocalFile(QDir::cleanPath(path)).toEncoded()};
    const auto canonical = QFileInfo(path).canonicalFilePath();
    if (!canonical.isEmpty()) spellings.append(QUrl::fromLocalFile(canonical).toEncoded());
    QSettings settings;
    QSet<QString> seen;
    for (const auto &spelling : spellings) {
        const auto key = QStringLiteral("reader/positions/") + legacyPositionHash(spelling);
        if (seen.contains(key)) continue;
        seen.insert(key);
        if (!settings.contains(key)) continue;
        const auto entry = QJsonValue::fromVariant(settings.value(key));
        // A corrupt legacy value is left in QSettings; it is never offered as a position.
        if (!entry.isObject()) continue;
        result.append(QJsonObject{{QStringLiteral("key"), key}, {QStringLiteral("entry"), entry}});
    }
    return result;
}
bool callPositionRule(QJsonObject request, QJsonObject *reply, QString *error) {
    const auto store = positionStorePath();
    if (store.isEmpty()) {
        *error = WorkspaceController::tr("The application configuration directory is unavailable.");
        return false;
    }
    request.insert(QStringLiteral("store"), store);
    const auto bytes = QJsonDocument(request).toJson(QJsonDocument::Compact);
    LyraReaderBuffer output{}, failure{};
    const auto cleanup = qScopeGuard([&] {lyra_reader_desktop_buffer_free(output);lyra_reader_desktop_buffer_free(failure);});
    if (!lyra_reader_desktop_reading_position(reinterpret_cast<const std::uint8_t *>(bytes.constData()),
            std::size_t(bytes.size()), &output, &failure)) {
        *error = failure.data ? QString::fromUtf8(reinterpret_cast<const char *>(failure.data), qsizetype(failure.len))
                              : WorkspaceController::tr("The saved reading position could not be read.");
        return false;
    }
    QJsonParseError parse;
    const auto document = QJsonDocument::fromJson(
        QByteArray::fromRawData(reinterpret_cast<const char *>(output.data), qsizetype(output.len)), &parse);
    if (parse.error != QJsonParseError::NoError || !document.isObject()) {
        *error = WorkspaceController::tr("The reading-position service returned an invalid response.");
        return false;
    }
    *reply = document.object();
    return true;
}
void applyLegacyPositionRemovals(const QJsonObject &reply) {
    const auto removals = reply.value(QStringLiteral("legacy_removals")).toArray();
    if (removals.isEmpty()) return;
    QSettings settings;
    for (const auto &removal : removals) {
        const auto key = removal.toString();
        // Only the historical position namespace is ever retired, and only after Rust verified
        // the migrated primary.
        if (key.startsWith(QStringLiteral("reader/positions/"))) settings.remove(key);
    }
    settings.sync();
}
void logPositionRuleNotes(const QJsonObject &reply) {
    const auto warnings = reply.value(QStringLiteral("warnings")).toArray();
    for (const auto &warning : warnings) qWarning().noquote() << "lyra-reader-position:" << warning.toString();
}
// A document the engine could not hash still has the canonical-path fallback identity; pass the
// opened path so Rust can resolve it, exactly like the macOS store's canonical-path key.
void mergePositionIdentity(QJsonObject &request, const ReaderController *reader, const QJsonObject &identity) {
    if (!identity.isEmpty()) {
        for (auto it = identity.begin(); it != identity.end(); ++it) request.insert(it.key(), it.value());
        return;
    }
    if (reader && reader->fileUrl().isLocalFile()) request.insert(QStringLiteral("opened_path"), reader->fileUrl().toLocalFile());
}
bool hasPositionIdentity(const ReaderController *reader) {
    return reader && (reader->fileUrl().isLocalFile() || !positionIdentity(reader).isEmpty());
}
QVariantMap storedPositionState(QVariantMap position) {
    // Page-operation targets belong to the live tab snapshot, as before: a fresh reader restores
    // its reading position without inheriting another tab's targets. Only this session-state
    // filter changed shape; the identity decision stays in Rust.
    position.remove(QStringLiteral("pageSelection"));
    position.remove(QStringLiteral("pageSelectionAnchor"));
    position.remove(QStringLiteral("pageSelectionDocument"));
    return position;
}

struct TabDrop {
    QPointer<WorkspaceController> window;
    QPointer<ReaderController> before;
    QPointer<ReaderController> active;
    qulonglong activeGeneration;
    bool insertBefore;
    bool newWindow;

    bool stillAvailable() const {
        return window && active && window->activeReader()==active &&
            active->documentGeneration()==activeGeneration &&
            (!insertBefore || (before && before->parent()==window));
    }
};

struct NativeTabDrag {
    QString token;
    QPointer<WorkspaceController> source;
    QPointer<ReaderController> reader;
    QPointer<ReaderController> active;
    qulonglong generation;
    qulonglong revision;
    std::optional<TabDrop> drop;

    bool stillAvailable() const {
        return source && reader && active && source->activeReader()==active &&
            reader->parent()==source && reader->documentGeneration()==generation &&
            reader->editRevision()==revision;
    }
};

std::optional<NativeTabDrag> &nativeTabDrag() {
    static std::optional<NativeTabDrag> drag;
    return drag;
}
}

WorkspaceController::WorkspaceController(QObject *parent,CredentialStore *credentials) : QObject(parent),m_windowTransferId(QUuid::createUuid().toString(QUuid::WithoutBraces)),m_credentials(credentials ? credentials : new CredentialStore(this)) {
    m_credentials->setParent(this);
    m_connectionTest=new ConnectionTestController(m_credentials,this);
    connect(m_preview,&PreviewController::externalRequested,this,&WorkspaceController::openExternal);
    QSettings settings;
    m_recent = normalizedRecents(settings.value(QStringLiteral("reader/recentDocuments")).toList());
    const auto budget=pageCacheBudgetMiB();
    const bool supported=pageCacheBudgetSupported();
    if(!supported)qWarning("lyra-reader-preferences: unknown page-cache budget retained; using the default");
    if(!RasterCache::setBudgetMiB(supported ? budget.toInt() : RasterCache::maximumKiB/1024))
        qWarning("lyra-reader-preferences: the validated page-cache budget could not be applied");
    workspaces().append(this);
    appendTab();
}
WorkspaceController::~WorkspaceController() {
    if (auto &drag=nativeTabDrag(); drag && drag->source==this) drag.reset();
    workspaces().removeAll(this);
}
QList<WorkspaceController *> WorkspaceController::allWorkspaces(){return workspaces();}
QWindow *WorkspaceController::readerWindow()const {
    if(m_readerSurface && m_readerWindow)return m_readerWindow;
    for(auto *window:QGuiApplication::topLevelWindows())
        if(window->objectName()==QStringLiteral("readerWindow") && window->property("session").value<WorkspaceController *>()==this)return window;
    return nullptr;
}
QObject *WorkspaceController::readerSurface()const {
    return m_readerSurface && m_readerWindow ? m_readerSurface.data() : readerWindow();
}
bool WorkspaceController::attachReaderSurface(QObject *surface,QWindow *window) {
    if(!surface || !window || surface->property("session").value<WorkspaceController *>()!=this)return false;
    if(m_readerSurface && (m_readerSurface!=surface || m_readerWindow!=window))return false;
    auto *item=qobject_cast<QQuickItem *>(surface);
    if(surface!=window && (!item || item->window()!=window))return false;
    m_readerSurface=surface;m_readerWindow=window;return true;
}
WorkspaceController *WorkspaceController::createPaneWorkspace() {
    if(!readerWindow() || quitCoordinator()->busy())return nullptr;
    auto *pane=new WorkspaceController(this);
    QQmlEngine::setObjectOwnership(pane,QQmlEngine::CppOwnership);
    const QPointer<WorkspaceController> alive(pane);
    emit paneWorkspaceCreated(pane);
    return alive;
}
bool WorkspaceController::releasePaneWorkspace(WorkspaceController *workspace) {
    if(!workspace || workspace->parent()!=this || workspace->quitCoordinator()->busy() || workspace->tabTransferInProgress())return false;
    for(const auto &value:workspace->tabs()) {
        const auto *reader=value.toMap().value(QStringLiteral("reader")).value<ReaderController *>();
        if(!reader || reader->pendingCommands() || reader->hasUnsavedChanges() || reader->hasUnsavedReadingNotes()
            || reader->regionPersistencePending() || reader->chatDraftPending() || reader->chatDraftSaving())return false;
    }
    // The host retires the visual pane synchronously, before this deferred teardown.
    // Reader destruction cancels its owned requests through the shared Rust handles.
    workspace->m_readerSurface.clear();workspace->m_readerWindow.clear();
    workspace->deleteLater();return true;
}
QString WorkspaceController::moveTabToNewPane(WorkspaceController *pane, ReaderController *reader,
                                              qulonglong generation, qulonglong revision) {
    if(!pane || pane->parent()!=this || !readerWindow() || pane->readerWindow()!=readerWindow()
       || m_tabs.size()<2 || !reader || !m_tabs.contains(reader) || reader->documentGeneration()!=generation
       || reader->editRevision()!=revision || pane->m_tabs.size()!=1 || !pane->activeReader()
       || pane->activeReader()->pageCount() || !pane->activeReader()->fileUrl().isEmpty()
       || pane->activeReader()->hasAiUserState() || nativeTabDragInProgress())
        return tr("The tab or destination changed. Nothing was moved.");
    return transferTabTo(pane,reader,nullptr);
}
// A split is one window. Keep the live readers, including their dirty working
// revisions and drafts. Cross-window transfer has a different, clean-only contract.
QString WorkspaceController::reunitePane(WorkspaceController *other, const QVariantList &visibleOrder,
                                         ReaderController *focused) {
    const auto changed=tr("The split changed. Both panes are still open. Try again.");
    if(!other || other->parent()!=this || !readerWindow() || other->readerWindow()!=readerWindow()
        || m_tabTransfer || other->m_tabTransfer || !focused
        || (focused!=activeReader() && focused!=other->activeReader()))return changed;
    const QPointer<WorkspaceController> destination(this),source(other);
    const auto left=m_tabs,right=other->m_tabs;
    const auto first=activeReader(),second=other->activeReader();
    QList<ReaderController *> order;
    QSet<ReaderController *> remaining(left.cbegin(),left.cend());
    remaining.unite(QSet<ReaderController *>(right.cbegin(),right.cend()));
    for(const auto &entry:visibleOrder) {
        auto *reader=entry.value<ReaderController *>();
        if(!reader || !remaining.remove(reader))return changed;
        order.append(reader);
    }
    const bool home=focused==m_homeReader && m_activeIndex<0 && other->m_activeIndex<0;
    if(!remaining.isEmpty() || order.size()!=left.size()+right.size() || (!home && !order.contains(focused)))return changed;
    const auto ready=[&] {
        if(!destination || !source || m_tabs!=left || other->m_tabs!=right ||
           first!=activeReader() || second!=other->activeReader() || quitCoordinator()->busy()
           || nativeTabDragInProgress() || m_printJobs || other->m_printJobs
           || m_credentials->busy() || other->m_credentials->busy())return false;
        for(auto *reader:order) {
            if(reader->loading() || reader->pendingCommands() || reader->regionPersistencePending()
               || reader->chatDraftSaving())return false;
        }
        return true;
    };
    const auto pending=tr("Finish the current operation before unsplitting. Both panes are still open.");
    if(!ready())return pending;
    m_tabTransfer=other->m_tabTransfer=true;
    const auto unlock=qScopeGuard([source,destination] {
        if(source)source->m_tabTransfer=false;
        if(destination)destination->m_tabTransfer=false;
        if(destination)emit destination->tabTransferStateChanged();
        if(source)emit source->tabTransferStateChanged();
    });
    emit tabTransferStateChanged();
    if(!ready())return pending;
    emit other->tabTransferStateChanged();
    if(!ready())return pending;
    emit other->activeReaderAboutToChange();
    if(!ready())return pending;
    if(first!=focused) {
        emit activeReaderAboutToChange();
        if(!ready())return pending;
        m_preview->close();
        if(!ready())return pending;
    }
    other->m_preview->close();
    if(!ready())return pending;

    // No model signals until all readers have a single new owner. The second
    // surface retires synchronously in the host, before deferred deletion.
    for(auto *reader:right) {
        for(const auto &connection:other->m_readerConnections.take(reader))QObject::disconnect(connection);
        m_views.insert(reader,other->m_views.take(reader));
        reader->setParent(this);
        connectReader(reader);
    }
    other->m_tabs.clear();
    other->m_activeIndex=-1;
    other->m_readerSurface.clear();
    other->m_readerWindow.clear();
    other->deleteLater();
    m_tabs=order;
    m_activeIndex=int(order.indexOf(focused));
    emit tabsChanged();
    if(destination)emit activeReaderChanged();
    return {};
}

QVariantMap WorkspaceController::splitWindowPlan(const QString &mode)const {
    auto *window=readerWindow();
    if(!window || !window->screen() || (mode!=QStringLiteral("document") && mode!=QStringLiteral("lyra")))
        return {{QStringLiteral("ok"),false}};
    const double original=window->width(),available=window->screen()->availableGeometry().width();
    const bool document=mode==QStringLiteral("document");
    const double minimumPrimary=document?360:720,minimumSecondary=360,divider=1;
    const double minimumWindow=std::max(900.,minimumPrimary+divider+minimumSecondary);
    const double preferred=document?original:std::clamp(original*.5,480.,640.);
    const double ideal=std::max(minimumWindow,original+divider+preferred);
    const bool valid=std::isfinite(original) && original>=1 && std::isfinite(available) && available>=minimumWindow;
    const double total=valid?std::min(ideal,available):minimumWindow,usable=total-divider;
    const double desired=document?usable*.5:(available<ideal?usable*.65:original);
    const double first=std::clamp(std::round(desired),minimumPrimary,usable-minimumSecondary);
    const bool ok=valid && window->visibility()!=QWindow::FullScreen;
    return {{QStringLiteral("ok"),ok},{QStringLiteral("primaryWidth"),first},{QStringLiteral("secondaryWidth"),usable-first},
        {QStringLiteral("totalWidth"),total},{QStringLiteral("availableWidth"),available},
        {QStringLiteral("wasClamped"),valid && available<ideal}};
}
QVariantList WorkspaceController::tabTransferTargets()const {
    QVariantList result;QHash<QWindow *,int> windowNumbers;
    for(auto *candidate:workspaces()) {
        auto *window=candidate->readerWindow();
        if(!window || !window->isVisible())continue;
        if(!windowNumbers.contains(window))windowNumbers.insert(window,windowNumbers.size()+1);
        const auto number=windowNumbers.value(window);
        if(window==readerWindow())continue;
        // A window destination is its currently active document pane. Other panes
        // remain available through the native tab drag, not fictitious window rows.
        auto *active=window->property("activeSession").value<WorkspaceController *>();
        if(active && active!=candidate)continue;
        if(candidate==this)continue;
        const auto *reader=candidate->activeReader();const QFileInfo file(reader ? reader->fileUrl().toLocalFile() : QString{});
        const auto title=reader && reader->pageCount() ? reader->title() : tr("Empty reader");
        const auto folder=reader && !reader->fileUrl().isEmpty() ? file.dir().dirName() : QString{};
        const auto label=folder.isEmpty() ? tr("Window %2 · %1").arg(title).arg(number) : tr("Window %3 · %1 — %2").arg(title,folder).arg(number);
        result.append(QVariantMap{{QStringLiteral("windowId"),candidate->windowTransferId()},{QStringLiteral("title"),label},{QStringLiteral("detail"),(candidate->m_tabs.size()==1 ? tr("1 tab") : tr("%1 tabs").arg(candidate->m_tabs.size()))}});
    }
    return result;
}
void WorkspaceController::moveActiveTabToWindow(const QString &targetId,ReaderController *expectedReader,qulonglong expectedGeneration) {
    if(m_tabTransfer)return;
    if(!expectedReader || expectedReader!=activeReader() || expectedReader->documentGeneration()!=expectedGeneration) {
        emit tabTransferFailed(tr("The active tab changed while the window menu was open. Nothing was moved."));return;
    }
    for(auto *candidate:workspaces())if(candidate->windowTransferId()==targetId && candidate!=this) {
        emit moveTabToWindowRequested(candidate,expectedReader,expectedGeneration,nullptr);return;
    }
    emit tabTransferFailed(tr("The selected reader window is no longer available. Nothing was moved."));
}
QuitCoordinator *WorkspaceController::quitCoordinator()const{return QuitCoordinator::instance();}
void WorkspaceController::publishRecents(const QVariantList &entries) {
    // Signals can close another window; never keep an unguarded raw pointer across one.
    QList<QPointer<WorkspaceController>> recipients;
    for(auto *workspace:workspaces())recipients.append(workspace);
    for(const auto &workspace:recipients)if(workspace && workspace->m_recent!=entries) {
        workspace->m_recent=entries;emit workspace->recentDocumentsChanged();
    }
}
void WorkspaceController::connectReader(ReaderController *reader) {
    m_readerConnections.insert(reader,{
        connect(reader,&ReaderController::documentChanged,this,&WorkspaceController::tabsChanged),
        connect(reader,&ReaderController::loadingChanged,this,&WorkspaceController::tabsChanged),
        connect(reader,&ReaderController::openFinished,this,[this,reader](bool success){if(success){remember(reader);rememberCover(reader,1,true);}}),
        connect(reader,&ReaderController::passwordOpenCancelled,this,[this,reader]{
            // A cancelled secure prompt never publishes an empty failed document tab.
            const auto index=m_tabs.indexOf(reader);
            if(index>=0 && !reader->pageCount() && !reader->hasUnsavedChanges())closeTab(int(index));
        }),
        connect(reader,&ReaderController::documentIdentityReplaced,this,[this,reader](const QVariantMap &previous){carryReadingPosition(reader,previous);}),
        connect(reader,&ReaderController::pageReady,this,[this,reader](int page,double scale){if(page==0)rememberCover(reader,scale);}),
        connect(reader,&QObject::destroyed,this,[this,reader]{m_coverAttempts.remove(reader);})
    });
}
ReaderController *WorkspaceController::createReader() {
    auto *reader = new ReaderController(this);
    QQmlEngine::setObjectOwnership(reader,QQmlEngine::CppOwnership);
    const auto language=aiOutputLanguage();
    if(language.metaType()==QMetaType::fromType<QString>())reader->setDefaultAiOutputLanguage(language.toString());
    connectReader(reader);
    return reader;
}
ReaderController *WorkspaceController::appendTab(bool notify) {
    auto *reader=createReader();
    m_tabs.append(reader);
    if(notify)emit tabsChanged();
    return reader;
}
QVariantList WorkspaceController::tabs() const {
    QVariantList result;
    for (auto *reader : m_tabs) result.append(QVariantMap{
        {QStringLiteral("title"),reader->title()}, {QStringLiteral("loading"),reader->loading()},
        {QStringLiteral("reader"),QVariant::fromValue(reader)}, {QStringLiteral("url"),reader->fileUrl()}
    });
    return result;
}
ReaderController *WorkspaceController::activeReader() const { return m_activeIndex<0 ? m_homeReader : m_tabs.value(m_activeIndex); }
void WorkspaceController::selectTab(int index) {
    if (m_tabTransfer || index < 0 || index >= m_tabs.size() || index == m_activeIndex) return;
    m_preview->close();
    emit activeReaderAboutToChange();
    m_activeIndex = index;
    emit activeReaderChanged();
}
bool WorkspaceController::moveTab(ReaderController *reader,ReaderController *before) {
    if(m_tabTransfer)return false;
    auto destination=[&]() {
        const auto source=m_tabs.indexOf(reader),gap=before ? m_tabs.indexOf(before) : m_tabs.size();
        if(source<0 || gap<0)return qsizetype(-1);
        const auto result=gap>source ? gap-1 : gap;
        return result==source ? qsizetype(-1) : result;
    };
    if(destination()<0)return false;
    const bool changing=reader!=activeReader();
    QPointer<WorkspaceController> guard(this);
    if(changing){emit activeReaderAboutToChange();if(!guard)return false;}
    const auto target=destination();
    if(target<0)return false;
    if(changing)m_preview->close();
    m_tabs.move(m_tabs.indexOf(reader),target);
    m_activeIndex=int(target);
    emit tabsChanged();
    if(guard)emit activeReaderChanged();
    return true;
}
QString WorkspaceController::tabTransferBlockReason(ReaderController *reader) const {
    if(quitCoordinator()->busy())return tr("Finish or cancel quitting before moving a tab.");
    if(m_credentials->busy())return tr("Wait for the credential operation to finish before moving a tab.");
    if(m_printJobs)return tr("Wait for printing to finish before moving a tab.");
    if(!reader || !m_tabs.contains(reader))return tr("The selected tab is no longer available.");
    if(const auto error=readerTransferBlockReason(reader,false);!error.isEmpty())return error;
    for(const auto *other:m_tabs)if(other!=reader && sameLocalFile(other->fileUrl(),reader->fileUrl()))
        return tr("The same PDF is open in another tab here. Close that copy before moving this tab.");
    return {};
}
QString WorkspaceController::readerTransferBlockReason(const ReaderController *reader,bool allowEmpty) {
    if(!reader || ((!reader->pageCount() || reader->fileUrl().isEmpty()) && !(allowEmpty && !reader->pageCount() && reader->fileUrl().isEmpty() && !reader->loading())))
        return tr("Open a PDF before moving this tab.");
    if(reader->loading() || reader->pendingCommands() || reader->regionPersistencePending())return tr("Wait for the document operation to finish before moving this tab.");
    if(reader->hasUnsavedChanges() || reader->hasUnsavedReadingNotes())return tr("Save or review the unsaved changes before moving this tab. Nothing was moved.");
    const auto readingPhase=reader->documentReading().value(QStringLiteral("phase")).toString();
    if(reader->aiState().value(QStringLiteral("running")).toBool() || QStringList{QStringLiteral("preparing"),QStringLiteral("starting"),QStringLiteral("reading"),QStringLiteral("stopping")}.contains(readingPhase))
        return tr("Stop the active AI request before moving this tab.");
    return {};
}
void WorkspaceController::detachActiveTab() {
    if(m_tabTransfer)return;
    if (auto *reader=activeReader()) emit detachTabRequested(reader,reader->documentGeneration());
}
QString WorkspaceController::prepareNativeTabDrag(ReaderController *reader) {
    auto &drag=nativeTabDrag();
    if (drag || m_tabTransfer) return {};
    if (const auto reason=tabTransferBlockReason(reader); !reason.isEmpty()) {
        emit tabTransferFailed(reason);
        return {};
    }
    const auto token=QUuid::createUuid().toString(QUuid::WithoutBraces);
    drag=NativeTabDrag{token,this,reader,activeReader(),reader->documentGeneration(),reader->editRevision(),{}};
    return token;
}
bool WorkspaceController::nativeTabDragInProgress() const {
    return nativeTabDrag().has_value();
}
bool WorkspaceController::acceptsNativeTabDrag(const QString &token, bool newWindow) const {
    const auto &drag=nativeTabDrag();
    return drag && !drag->drop && token==drag->token && drag->stillAvailable() &&
        !m_tabTransfer && activeReader() && (!newWindow || drag->source==this);
}
bool WorkspaceController::queueNativeTabDrop(const QString &token, ReaderController *before, bool newWindow) {
    if (!acceptsNativeTabDrag(token,newWindow) || (before && (newWindow || !m_tabs.contains(before)))) return false;
    auto *active=activeReader();
    nativeTabDrag()->drop=TabDrop{this,before,active,active->documentGeneration(),before!=nullptr,newWindow};
    return true;
}
void WorkspaceController::finishNativeTabDrag(const QString &token, bool moved) {
    auto &current=nativeTabDrag();
    if (!current || current->source!=this || current->token!=token) return;
    auto drag=std::move(*current);
    current.reset();
    if (!moved || !drag.drop) return;

    // Qt still owns the drag gesture while dragFinished handlers unwind. Transfer
    // afterwards so closing an emptied source cannot delete any event receiver.
    QTimer::singleShot(0,this,[drag=std::move(drag)] {
        auto &source=drag.source;
        const auto &drop=*drag.drop;
        if (!source) return;
        auto *sourceWindow=source->readerWindow();
        auto *destinationWindow=drop.window ? drop.window->readerWindow() : nullptr;
        if (!drag.stillAvailable() || !drop.stillAvailable() || !sourceWindow ||
            !sourceWindow->isVisible() || !destinationWindow || !destinationWindow->isVisible()) {
            emit source->tabTransferFailed(tr("The tab or window changed during the drag. Nothing was moved."));
            return;
        }
        if (drop.newWindow) {
            emit source->detachTabRequested(drag.reader,drag.generation);
        } else if (drop.window!=source) {
            emit source->moveTabToWindowRequested(drop.window,drag.reader,drag.generation,drop.before);
        } else {
            QMetaObject::invokeMethod(source->readerSurface(),"reorderReaderTab",Q_ARG(QVariant,QVariant::fromValue(drag.reader.data())),
                                      Q_ARG(QVariant,QVariant::fromValue(drop.before.data())),Q_ARG(QVariant,false));
        }
    });
}
QString WorkspaceController::transferActiveTabTo(WorkspaceController *target,QPointer<ReaderController> *emptySource) {
    return transferTabTo(target,activeReader(),nullptr,emptySource);
}
QString WorkspaceController::transferTabTo(WorkspaceController *target, ReaderController *requested, ReaderController *before,
                                           QPointer<ReaderController> *emptySource) {
    if(emptySource)*emptySource=nullptr;
    const auto unavailable=tr("The reader windows changed while preparing the move. The tab was not moved.");
    if(!target || target==this || m_tabTransfer || target->m_tabTransfer)return unavailable;
    QPointer<WorkspaceController> source(this),destination(target);
    QPointer<ReaderController> reader(requested),sourceActive(activeReader()),targetActive(target->activeReader()),anchor(before);
    const auto sourceTabs=m_tabs,targetTabs=target->m_tabs;
    const auto sourceIndex=sourceTabs.indexOf(reader);
    const auto destinationIndex=before ? targetTabs.indexOf(before) : targetTabs.size();
    if(sourceIndex<0 || destinationIndex<0)return unavailable;
    const bool movingActive=reader==sourceActive;
    const auto document=reader ? reader->documentHandle() : nullptr;
    const auto generation=reader ? reader->documentGeneration() : 0;
    const auto revision=reader ? reader->editRevision() : 0;
    const auto targetDocument=targetActive ? targetActive->documentHandle() : nullptr;
    const auto targetGeneration=targetActive ? targetActive->documentGeneration() : 0;
    const auto targetRevision=targetActive ? targetActive->editRevision() : 0;
    const bool replaceEmpty=targetTabs.size()==1 && targetTabs.first()==targetActive && targetActive && !targetActive->pageCount() && targetActive->fileUrl().isEmpty() && !targetActive->hasAiUserState();
    const auto unchanged=[&] {
        return source && destination && reader && sourceActive && targetActive && (!before || anchor) &&
            source->m_tabs==sourceTabs && destination->m_tabs==targetTabs && source->activeReader()==sourceActive && destination->activeReader()==targetActive &&
            reader->documentHandle()==document && reader->documentGeneration()==generation && reader->editRevision()==revision &&
            targetActive->documentHandle()==targetDocument && targetActive->documentGeneration()==targetGeneration && targetActive->editRevision()==targetRevision && (!replaceEmpty || !targetActive->hasAiUserState());
    };
    QVariantMap sourceAiSettings,targetAiSettings;
    auto windowReason=[&](WorkspaceController *workspace) {
        if(auto *window=workspace->readerWindow()) {
            if(!window->isVisible() && (workspace==source || !replaceEmpty))return unavailable;
            for(auto *child:QGuiApplication::topLevelWindows())if(child!=window && child->isVisible() && (child->flags() & Qt::WindowType_Mask)==Qt::Dialog) {
                QSet<QWindow *> seen;
                for(auto *parent=child->transientParent();parent && !seen.contains(parent);parent=parent->transientParent()) {
                    if(parent==window)return tr("Close the child window before moving this tab. Its input stays here.");
                    seen.insert(parent);
                }
            }
            QVariant reason;
            if(!QMetaObject::invokeMethod(workspace->readerSurface(),"tabTransferUiBlockReason",Q_RETURN_ARG(QVariant,reason)))return tr("This reader window cannot prepare a tab move.");
            const auto value=workspace->readerSurface()->property("aiSettings");
            const auto settings=(value.metaType()==QMetaType::fromType<QJSValue>() ? value.value<QJSValue>().toVariant() : value).toMap();
            if(workspace==source)sourceAiSettings=settings;else targetAiSettings=settings;
            return reason.toString();
        }
        return tr("A reader window is no longer available.");
    };
    const auto validate=[&]() -> QString {
        if(!unchanged())return unavailable;
        if(destination->m_credentials->busy())return tr("Wait for the other window's credential operation to finish before moving this tab.");
        if(destination->m_printJobs)return tr("Wait for printing in the other window to finish before moving this tab.");
        auto error=source->tabTransferBlockReason(reader);
        if(!error.isEmpty())return error;
        error=readerTransferBlockReason(targetActive,true);
        if(!error.isEmpty())return tr("The other window is not ready: %1").arg(error);
        for(auto *other:targetTabs)if(sameLocalFile(other->fileUrl(),reader->fileUrl()))
            return tr("The other window already has this PDF open. Nothing was moved.");
        error=windowReason(source);
        if(!unchanged())return unavailable;
        if(!error.isEmpty())return error;
        error=windowReason(destination);
        if(!unchanged())return unavailable;
        if(!error.isEmpty())return error;
        const auto ai=reader->aiState();
        const bool prepared=(!ai.value(QStringLiteral("plan")).toMap().isEmpty() && !ai.value(QStringLiteral("planSent")).toBool()) || reader->documentReading().value(QStringLiteral("phase")).toString()==QStringLiteral("preview");
        if(prepared && sourceAiSettings!=targetAiSettings)
            return tr("The windows use different AI settings. Update Settings before moving a prepared request. Nothing was moved.");
        return {};
    };
    if(const auto error=validate();!error.isEmpty())return error;
    m_tabTransfer=target->m_tabTransfer=true;
    const auto release=qScopeGuard([source,destination]{
        if(source)source->m_tabTransfer=false;
        if(destination)destination->m_tabTransfer=false;
        if(source)emit source->tabTransferStateChanged();
        if(destination)emit destination->tabTransferStateChanged();
    });
    emit tabTransferStateChanged();
    if(!unchanged())return unavailable;
    emit target->tabTransferStateChanged();
    if(const auto error=validate();!error.isEmpty())return error;
    if(movingActive)emit activeReaderAboutToChange();
    if(const auto error=validate();!error.isEmpty())return error;
    emit target->activeReaderAboutToChange();
    if(const auto error=validate();!error.isEmpty())return error;
    if(movingActive)m_preview->close();
    if(!unchanged())return unavailable;
    target->m_preview->close();
    if(const auto error=validate();!error.isEmpty())return error;

    // Commit ownership and both lists before emitting any model notification. The
    // Reader (Rust document, immutable sources, workers, history and AI state) stays
    // alive; no open/reset/generation bump or second PDF writer is introduced.
    const auto oldIndex=m_activeIndex;
    for(const auto &connection:m_readerConnections.take(reader))QObject::disconnect(connection);
    if(replaceEmpty)for(const auto &connection:target->m_readerConnections.take(targetActive))QObject::disconnect(connection);
    const auto view=m_views.take(reader);
    m_tabs.removeAt(sourceIndex);
    if(m_tabs.isEmpty() && oldIndex>=0){auto *blank=appendTab(false);if(emptySource)*emptySource=blank;}
    m_activeIndex=movingActive ? qBound(0,oldIndex,int(m_tabs.size())-1) : int(m_tabs.indexOf(sourceActive));
    if(replaceEmpty){target->m_views.remove(targetActive);target->m_tabs.clear();}
    const auto insertedAt=replaceEmpty ? 0 : destinationIndex;
    target->m_tabs.insert(insertedAt,reader);
    target->m_activeIndex=int(insertedAt);
    target->m_views.insert(reader,view);
    reader->setParent(target);
    target->connectReader(reader);
    if(replaceEmpty)targetActive->deleteLater();
    const bool sourceChanged=movingActive || m_activeIndex!=oldIndex;
    emit tabsChanged();
    if(source && sourceChanged)emit source->activeReaderChanged();
    if(destination)emit destination->tabsChanged();
    if(destination)emit destination->activeReaderChanged();
    return {};
}
void WorkspaceController::openFiles(const QList<QUrl> &urls) { for (const auto &url : urls) openFile(url); }
void WorkspaceController::openFile(const QUrl &url) {
    if (m_tabTransfer || !url.isLocalFile()) return;
    const auto path = QFileInfo(url.toLocalFile()).absoluteFilePath();
    for (int i = 0; i < m_tabs.size(); ++i) {
        if (m_tabs.at(i)->fileUrl().toLocalFile() == path) { selectTab(i); return; }
    }
    auto *reader = activeReader();
    if(m_activeIndex<0) {
        const auto empty=m_tabs.size()==1 ? m_tabs.first() : nullptr;
        reader=empty && !empty->loading() && !empty->pageCount() && empty->fileUrl().isEmpty() && !empty->hasAiUserState() && !empty->hasUnsavedChanges()
            ? empty : appendTab();
        selectTab(int(m_tabs.indexOf(reader)));
    }
    if (!reader || reader->loading() || reader->pageCount() || !reader->fileUrl().isEmpty()) {
        reader = appendTab();
        selectTab(int(m_tabs.size()) - 1);
    }
    reader->openFile(QUrl::fromLocalFile(path));
}
void WorkspaceController::requestQuit() {
    quitCoordinator()->request(this);
}

void WorkspaceController::newTab() {
    if(m_tabTransfer)return;
    appendTab();
    selectTab(int(m_tabs.size()) - 1);
}
void WorkspaceController::showHome() {
    if(m_tabTransfer || m_showingHome || m_activeIndex<0 || !activeReader() || !activeReader()->pageCount())return;
    if(!m_homeReader)m_homeReader=createReader();
    QPointer<WorkspaceController> alive(this);
    QPointer<ReaderController> previous(activeReader());
    const auto generation=previous->documentGeneration();
    m_showingHome=true;
    const auto finish=qScopeGuard([alive]{if(alive)alive->m_showingHome=false;});
    m_preview->close();
    if(!alive || !previous || activeReader()!=previous || previous->documentGeneration()!=generation)return;
    emit activeReaderAboutToChange();
    if(!alive || !previous || activeReader()!=previous || previous->documentGeneration()!=generation)return;
    m_activeIndex=-1;
    emit activeReaderChanged();
}
void WorkspaceController::closeTab(int index, bool discardPending) {
    if (m_tabTransfer || index < 0 || index >= m_tabs.size()) return;
    auto *candidate=m_tabs.at(index);
    candidate->flushAiRegionNote();
    candidate->flushAiChatDraft(true);
    const auto marks=candidate->data().value(QStringLiteral("marks")).toMap();
    if(candidate->pendingCommands()>0 || candidate->regionPersistencePending() || candidate->hasUnsavedReadingNotes() || candidate->chatDraftPending() || candidate->hasUnsavedChanges() ||
        (discardPending && marks.value(QStringLiteral("page_session_active")).toBool())) {
        emit closeTabRequested(index);
        return;
    }
    const bool onHome=m_activeIndex<0;
    if(candidate==activeReader())m_preview->close();
    emit activeReaderAboutToChange();
    auto *reader = m_tabs.takeAt(index);
    m_readerConnections.remove(reader);
    m_views.remove(reader);
    reader->deleteLater(); // Outstanding workers own their Rust handles independently.
    if (m_tabs.isEmpty() && !onHome) appendTab();
    if (index < m_activeIndex) --m_activeIndex;
    m_activeIndex = onHome ? -1 : qBound(0, m_activeIndex, int(m_tabs.size()) - 1);
    emit tabsChanged();
    emit activeReaderChanged();
}
void WorkspaceController::openInNewWindow(const QUrl &url,int page,double y) {emit newWindowRequested(url,page,std::isfinite(y)?qMax(0.0,y):0.0);}
QVariantMap WorkspaceController::viewState(ReaderController *reader) const {
    if (m_views.contains(reader)) return m_views.value(reader);
    if (!hasPositionIdentity(reader)) return {};
    const auto identity = positionIdentity(reader);
    if (!positionsPruned()) {
        positionsPruned() = true;
        pruneReadingPositions();
    }
    QJsonObject request{{QStringLiteral("op"), QStringLiteral("load")},
                        {QStringLiteral("legacy"), legacyPositionEntries(reader)}};
    mergePositionIdentity(request, reader, identity);
    QJsonObject reply;
    QString error;
    if (!callPositionRule(request, &reply, &error)) {
        qWarning().noquote() << "lyra-reader-position:" << error;
        return {};
    }
    applyLegacyPositionRemovals(reply);
    logPositionRuleNotes(reply);
    const auto value = reply.value(QStringLiteral("value"));
    return value.isObject() ? storedPositionState(value.toObject().toVariantMap()) : QVariantMap{};
}
void WorkspaceController::saveViewState(ReaderController *reader, const QVariantMap &state) {
    if (!reader) return;
    m_views.insert(reader,state);
    if (!hasPositionIdentity(reader)) return;
    const auto identity = positionIdentity(reader);
    QJsonObject request{{QStringLiteral("op"), QStringLiteral("save")},
                        {QStringLiteral("legacy"), legacyPositionEntries(reader)},
                        {QStringLiteral("entry"), QJsonValue::fromVariant(storedPositionState(state))}};
    mergePositionIdentity(request, reader, identity);
    QJsonObject reply;
    QString error;
    if (!callPositionRule(request, &reply, &error)) {
        // The live session keeps its in-memory snapshot; the persistent store is not overwritten.
        qWarning().noquote() << "lyra-reader-position:" << error;
        return;
    }
    applyLegacyPositionRemovals(reply);
    logPositionRuleNotes(reply);
}
void WorkspaceController::carryReadingPosition(ReaderController *reader, const QVariantMap &previous) {
    if (!reader || !m_views.contains(reader)) return;
    const auto identity = positionIdentity(reader);
    const auto currentId = identity.value(QStringLiteral("document_id")).toString();
    const auto previousId = previous.value(QStringLiteral("document_id")).toString();
    // A carry needs a previous identity; without one there is nothing to move.
    if (previousId.isEmpty() || currentId == previousId) return;
    QJsonObject from{{QStringLiteral("document_id"), previousId}};
    const auto previousCanonical = previous.value(QStringLiteral("canonical_path")).toString();
    if (!previousCanonical.isEmpty()) from.insert(QStringLiteral("canonical_path"), previousCanonical);
    const auto previousSha = previous.value(QStringLiteral("sha256")).toString();
    if (!previousSha.isEmpty()) from.insert(QStringLiteral("content_sha256"), previousSha);
    QJsonObject request{{QStringLiteral("op"), QStringLiteral("carry")},
                        {QStringLiteral("from"), from},
                        {QStringLiteral("legacy"), legacyPositionEntries(reader)},
                        {QStringLiteral("entry"), QJsonValue::fromVariant(m_views.value(reader))}};
    mergePositionIdentity(request, reader, identity);
    QJsonObject reply;
    QString error;
    if (!callPositionRule(request, &reply, &error)) {
        qWarning().noquote() << "lyra-reader-position:" << error;
        return;
    }
    applyLegacyPositionRemovals(reply);
    logPositionRuleNotes(reply);
    if (!reply.value(QStringLiteral("carried")).toBool())
        qWarning().noquote() << "lyra-reader-position: the position was not carried to the saved PDF; the previous entry was kept.";
}
void WorkspaceController::pruneReadingPositions() const {
    QJsonArray live;
    for (auto *reader : m_tabs) {
        const auto identity = positionIdentity(reader);
        if (!identity.value(QStringLiteral("document_id")).toString().isEmpty()) live.append(identity);
    }
    QJsonObject request{{QStringLiteral("op"), QStringLiteral("prune_if_needed")},
                        {QStringLiteral("live"), live}};
    QJsonObject reply;
    QString error;
    if (!callPositionRule(request, &reply, &error)) {
        qWarning().noquote() << "lyra-reader-position:" << error;
        return;
    }
    logPositionRuleNotes(reply);
}
void WorkspaceController::remember(ReaderController *reader) {
    QSettings settings;
    auto entries=normalizedRecents(settings.value(QStringLiteral("reader/recentDocuments")).toList());
    const auto url = reader->fileUrl().toString();
    const auto id=reader->data().value(QStringLiteral("document_id")).toString();
    QVariantMap entry;
    for (auto it=entries.begin();it!=entries.end();) {
        if (it->toMap().value(QStringLiteral("url")).toString()==url
                || (RecentCoverCache::validDocumentId(id) && it->toMap().value(QStringLiteral("documentId")).toString()==id)) {entry=it->toMap();it=entries.erase(it);}
        else ++it;
    }
    if(entry.value(QStringLiteral("documentId")).toString()!=id)entry.remove(QStringLiteral("coverKey"));
    entry.insert(QStringLiteral("url"),url);entry.insert(QStringLiteral("title"),reader->title());
    entry.insert(QStringLiteral("documentId"),id);entry.insert(QStringLiteral("openedAt"),QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
    entries.prepend(entry);entries=normalizedRecents(entries);
    settings.setValue(QStringLiteral("reader/recentDocuments"),entries);
    publishRecents(entries);
}
void WorkspaceController::rememberCover(ReaderController *reader,double scale,bool allowFallback) {
    const auto generation=reader->documentGeneration();const auto id=reader->data().value(QStringLiteral("document_id")).toString();
    const auto source=reader->renderSource();
    if(!RecentCoverCache::validDocumentId(id) || !source || reader->pages().isEmpty())return;
    auto pixels=reader->cachedPage(0,scale,true);int quality=2;
    if(pixels.isNull() || pixels.width()>512 || pixels.height()>1024){pixels=reader->cachedBackdrop(0);quality=1;}
    const bool fallback=pixels.isNull();
    if(fallback && !allowFallback)return;
    const auto page=reader->pages().first().toMap();
    const double width=page.value(QStringLiteral("width")).toDouble(),height=page.value(QStringLiteral("height")).toDouble();
    if(fallback && (!std::isfinite(width) || !std::isfinite(height) || width<=0 || height<=0))return;
    const auto previous=m_coverAttempts.value(reader);
    // Quality zero is one pending bounded-pool retry, not a completed cover.
    if(previous.first==generation && (previous.second==0 || previous.second>=quality))return;
    if(coverJobs().fetch_add(1)>=4) {
        coverJobs().fetch_sub(1);m_coverAttempts.insert(reader,{generation,0});
        QTimer::singleShot(200,this,[this,owner=QPointer<ReaderController>(reader),source,generation,scale,allowFallback] {
            if(!owner || owner->documentGeneration()!=generation || owner->renderSource()!=source)return;
            if(m_coverAttempts.value(owner)!=qMakePair(generation,0))return;
            m_coverAttempts.remove(owner);rememberCover(owner,scale,allowFallback);
        });
        return;
    }
    // Reserve before the fallback's Rust/PDFium allocation. The requested page-0
    // image is at most 280x376; the same 512x1024 envelope bounds cached inputs.
    auto reservation=fallback ? RenderBudget::reserve(RenderBudget::Kind::Resident,512LL*1024*4) : RenderBudget::Lease{};
    auto retained=fallback ? ResidentImage{} : ResidentImage::retain(pixels);
    if((fallback && !reservation) || (!fallback && retained.isNull())){coverJobs().fetch_sub(1);return;}
    m_coverAttempts.insert(reader,{generation,quality});
    const auto url=reader->fileUrl().toString();QPointer<ReaderController> owner(reader);
    const auto cancelled=std::make_shared<std::atomic_bool>(false);
    auto *watcher=new QFutureWatcher<QPair<QString,QString>>(this);
    connect(reader,&ReaderController::documentReset,watcher,[cancelled]{cancelled->store(true);});
    connect(reader,&QObject::destroyed,watcher,[cancelled]{cancelled->store(true);});
    connect(this,&QObject::destroyed,watcher,[cancelled]{cancelled->store(true);});
    connect(watcher,&QFutureWatcher<QPair<QString,QString>>::finished,this,[this,watcher,owner,source,generation,id,url,quality] {
        const auto result=watcher->result();watcher->deleteLater();
        if(!owner || owner->documentGeneration()!=generation || owner->renderSource()!=source)return;
        const auto attempt=m_coverAttempts.value(owner);
        if(attempt.first==generation && attempt.second>quality)return;
        if(!result.second.isEmpty()) {
            qWarning().noquote()<<"lyra-reader-recent-cover:"<<result.second;
            if(attempt.first==generation && attempt.second==quality)m_coverAttempts.remove(owner);
        }
        if(result.first.isEmpty() || owner->fileUrl().toString()!=url
                || owner->data().value(QStringLiteral("document_id")).toString()!=id)return;
        QSettings settings;auto entries=normalizedRecents(settings.value(QStringLiteral("reader/recentDocuments")).toList());
        bool changed=false;
        for(auto &value:entries) {auto entry=value.toMap();
            if(entry.value(QStringLiteral("url")).toString()==url && entry.value(QStringLiteral("documentId")).toString()==id) {
                entry.insert(QStringLiteral("coverKey"),result.first);value=entry;changed=true;
            }
        }
        if(changed){settings.setValue(QStringLiteral("reader/recentDocuments"),entries);publishRecents(entries);}
    });
    watcher->setFuture(QtConcurrent::run(coverPool(),[id,source,width,height,fallback,cancelled,reservation=std::move(reservation),retained=std::move(retained)]() mutable {
        const auto finish=qScopeGuard([]{coverJobs().fetch_sub(1);});QString error;
        if(cancelled->load())return qMakePair(QString{},QString{});
        if(fallback) {
            const double coverScale=std::min(280.0/width,376.0/height);
            auto image=source->crop(0,QRectF(0,0,width,height),coverScale,true,false,&error);
            if(image.isNull())return qMakePair(QString{},error);
            if(image.width()>512 || image.height()>1024)return qMakePair(QString{},QStringLiteral("The recent cover exceeded its raster bounds."));
            retained=ResidentImage::publish(std::move(reservation),std::move(image));
            if(retained.isNull())return qMakePair(QString{},QStringLiteral("The recent cover could not reserve its pixels."));
        }
        if(cancelled->load())return qMakePair(QString{},QString{});
        const auto key=RecentCoverCache::write(id,retained.pixels,&error);return qMakePair(key,error);
    }));
}
void WorkspaceController::showInFileManager(const QUrl &url) {
    if (!url.isValid() || !url.isLocalFile() || !url.authority().isEmpty() ||
        url.hasQuery() || url.hasFragment() || !QDir::isAbsolutePath(url.toLocalFile())) {
        emit fileManagerFailed(tr("Only local files can be shown in the file manager."));
        return;
    }
    const QFileInfo file(url.toLocalFile());
    const auto openParent = [this, folder = file.absolutePath()] {
        if (!QFileInfo(folder).isDir() || !QDesktopServices::openUrl(QUrl::fromLocalFile(folder)))
            emit fileManagerFailed(tr("The folder could not be opened."));
    };
#ifdef LYRA_READER_FILE_MANAGER_DBUS
    const auto bus = QDBusConnection::sessionBus();
    if (file.isFile() && bus.isConnected()) {
        const auto service = QStringLiteral("org.freedesktop.FileManager1");
        auto request = QDBusMessage::createMethodCall(service, QStringLiteral("/org/freedesktop/FileManager1"),
                                                       service, QStringLiteral("ShowItems"));
        request << QStringList{url.toString(QUrl::FullyEncoded)} << QString{};
        auto *reply = new QDBusPendingCallWatcher(bus.asyncCall(request, 5000), this);
        connect(reply, &QDBusPendingCallWatcher::finished, this, [this, openParent](QDBusPendingCallWatcher *result) {
            result->deleteLater();
            if (!result->isError()) return;
            // A timeout may still open a window. Only fall back for a missing
            // file manager interface, never for a denial or a late reply.
            switch (result->error().type()) {
            case QDBusError::ServiceUnknown:
            case QDBusError::UnknownInterface:
            case QDBusError::UnknownMethod:
            case QDBusError::UnknownObject:
                openParent();
                break;
            default:
                emit fileManagerFailed(tr("The file manager could not confirm the selection."));
            }
        });
        return;
    }
#endif
    openParent();
}
bool WorkspaceController::removeRecentDocument(const QUrl &url, const QString &documentId) {
    if (!url.isLocalFile()) return false;
    QSettings settings;
    const auto key=QStringLiteral("reader/recentDocuments");
    settings.sync();
    if (settings.status()!=QSettings::NoError) return false;
    auto entries=normalizedRecents(settings.value(key).toList());
    const auto removed=entries.removeIf([&](const QVariant &item) {
        const auto entry=item.toMap();
        return QUrl(entry.value("url").toString())==url && entry.value("documentId").toString()==documentId;
    });
    if (removed) {
        settings.setValue(key,entries);
        settings.sync();
        if (settings.status()!=QSettings::NoError) return false;
    }
    publishRecents(entries);
    return removed!=0;
}
void WorkspaceController::clearRecentDocuments() {
    QSettings settings;
    settings.remove(QStringLiteral("reader/recentDocuments"));
    publishRecents({});
}
namespace {
constexpr auto annotationMime = "application/x-lyra-reader-annotation-token";
// Keep the snapshot on the local clipboard owner. Losing ownership releases
// its image bytes, and another process cannot supply objects to the reader.
QPointer<QMimeData> annotationOwner;
}

bool WorkspaceController::copyAnnotationObject(const QVariantMap &entry) {
    if (entry.isEmpty()) return false;
    auto *data = new QMimeData;
    data->setData(annotationMime, QUuid::createUuid().toRfc4122());
    data->setProperty("placement", entry);
    const auto kind = entry.value("kind").toString();
    const auto note = entry.value("note").toString();
    if ((kind == "textBox" || kind == "stickyNote") && !note.isEmpty()) data->setText(note);
    annotationOwner = data;
    QGuiApplication::clipboard()->setMimeData(data);
    return annotationOwner && !annotationObject().isEmpty();
}

QVariantMap WorkspaceController::annotationObject() const {
    if (!annotationOwner) return {};
    const auto *data = QGuiApplication::clipboard()->mimeData();
    if (!data || !annotationOwner || data != annotationOwner.data()) return {};
    return data->property("placement").toMap();
}

void WorkspaceController::copyText(const QString &text) { QGuiApplication::clipboard()->setText(text); }
void WorkspaceController::openExternal(const QUrl &url) {
    if (url.scheme()==QStringLiteral("https") || url.scheme()==QStringLiteral("http") || url.scheme()==QStringLiteral("mailto"))
        QDesktopServices::openUrl(url);
}
QVariantList WorkspaceController::readingPresets() const {
    return {
        QVariantMap{{"id","original"},{"title",tr("Original Colours")},{"appearance","light"}},
        QVariantMap{{"id","warm"},{"title",tr("Warm Paper")},{"appearance","light"}},
        QVariantMap{{"id","night"},{"title",tr("Night Reading · Dark Paper")},{"appearance","dark"}},
        QVariantMap{{"id","nightWhite"},{"title",tr("Night Reading · White Paper")},{"appearance","dark"}}
    };
}
QVariantMap WorkspaceController::readingPresetSnapshot() const {return readingPresetState();}
bool WorkspaceController::applyReadingPreset(const QString &id) {
    QVariantMap chosen;
    for(const auto &value:readingPresets())if(value.toMap().value("id").toString()==id){chosen=value.toMap();break;}
    if(chosen.isEmpty())return false;
    const QString paper=chosen.value("id").toString(),appearance=chosen.value("appearance").toString();
    setPreference(QStringLiteral("paper"),paper);
    setPreference(QStringLiteral("appearance"),appearance);
    const auto revision=++readingPresetRevision();
    readingPresetState()={{"paper",paper},{"appearance",appearance},{"revision",QVariant::fromValue(revision)}};
    QList<QPointer<WorkspaceController>> recipients;
    for(auto *workspace:workspaces())recipients.append(workspace);
    // UI-owned workspaces can close or apply a newer preset from a direct notification.
    // Snapshot getters always expose the latest pair, and an older publish stops here.
    for(const auto &workspace:recipients) {
        if(revision!=readingPresetRevision())break;
        if(workspace)emit workspace->readingPresetChanged();
    }
    return true;
}
QVariantList WorkspaceController::regionConversationStyles() const {
    return {QVariantMap{{"id","window"},{"title",tr("Window")}},
            QVariantMap{{"id","parchment"},{"title",tr("Parchment")}}};
}
QString WorkspaceController::regionConversationStyle() const {
    return preference(QStringLiteral("lyra.regionConversationStyle"),QStringLiteral("parchment")).toString();
}
bool WorkspaceController::applyRegionConversationStyle(const QString &id) {
    bool supported=false;
    for(const auto &value:regionConversationStyles())if(value.toMap().value("id").toString()==id){supported=true;break;}
    if(!supported)return false;
    setPreference(QStringLiteral("lyra.regionConversationStyle"),id);
    const auto revision=++regionStyleRevision();
    QList<QPointer<WorkspaceController>> recipients;
    for(auto *workspace:workspaces())recipients.append(workspace);
    // Direct UI observers may close a workspace or choose a newer style.
    for(const auto &workspace:recipients) {
        if(revision!=regionStyleRevision())break;
        if(workspace)emit workspace->regionConversationStyleChanged();
    }
    return true;
}
namespace {
QVariantMap settingsFailure(const QString &message) {return {{"valid",false},{"code","inspection_failed"},{"message",message}};}
QVariantMap inspectNativeSettings(const std::function<bool(LyraReaderBuffer *,LyraReaderBuffer *)> &inspect,const QString &failure,const QString &invalidResponse) {
    LyraReaderBuffer output{},error{};
    const auto cleanup=qScopeGuard([&]{lyra_reader_desktop_buffer_free(output);lyra_reader_desktop_buffer_free(error);});
    if(!inspect(&output,&error))return settingsFailure(error.data ? QString::fromUtf8(reinterpret_cast<const char *>(error.data),qsizetype(error.len)) : failure);
    QJsonParseError parse;
    const auto result=QJsonDocument::fromJson(QByteArray::fromRawData(reinterpret_cast<const char *>(output.data),qsizetype(output.len)),&parse);
    if(parse.error!=QJsonParseError::NoError || !result.isObject() || !result.object().value("valid").isBool())return settingsFailure(invalidResponse);
    return result.object().toVariantMap();
}
}
QVariantMap WorkspaceController::inspectReasoning(const QString &mode,const QString &encoding) const {
    if(mode.size()>64 || encoding.size()>64)return settingsFailure(tr("Invalid reasoning inspection input."));
    const auto modeBytes=mode.toUtf8(),encodingBytes=encoding.toUtf8();
    return inspectNativeSettings([&](LyraReaderBuffer *output,LyraReaderBuffer *error){return lyra_reader_desktop_inspect_reasoning(reinterpret_cast<const std::uint8_t *>(modeBytes.constData()),std::size_t(modeBytes.size()),reinterpret_cast<const std::uint8_t *>(encodingBytes.constData()),std::size_t(encodingBytes.size()),output,error);},tr("The reasoning settings could not be inspected."),tr("The reasoning inspection returned an invalid response."));
}
QVariantMap WorkspaceController::generationDefaults() const {
    return inspectNativeSettings([](LyraReaderBuffer *output,LyraReaderBuffer *error){return lyra_reader_desktop_generation_defaults(output,error);},tr("The generation defaults could not be loaded."),tr("The generation defaults returned an invalid response."));
}
QVariantMap WorkspaceController::prereadingGate(const QVariant &policy,const QString &phase,bool ready,const QString &kind) const {
    const auto plain=policy.metaType()==QMetaType::fromType<QJSValue>() ? policy.value<QJSValue>().toVariant() : policy;
    // An unknown representation stays unknown. Only tasks that consume the
    // preference reject it; the shared gate still pauses every busy lane.
    const auto text=plain.metaType()==QMetaType::fromType<QString>() ? plain.toString() : QString{};
    if(text.size()>64 || phase.size()>64 || kind.size()>64)return settingsFailure(tr("Invalid document prereading input."));
    const auto policyBytes=text.toUtf8(),phaseBytes=phase.toUtf8(),kindBytes=kind.toUtf8();
    return inspectNativeSettings([&](LyraReaderBuffer *output,LyraReaderBuffer *error) {
        return lyra_reader_desktop_prereading_gate(
            reinterpret_cast<const std::uint8_t *>(policyBytes.constData()),std::size_t(policyBytes.size()),
            reinterpret_cast<const std::uint8_t *>(phaseBytes.constData()),std::size_t(phaseBytes.size()),ready,
            reinterpret_cast<const std::uint8_t *>(kindBytes.constData()),std::size_t(kindBytes.size()),output,error);
    },tr("The document prereading policy could not be inspected."),tr("The document prereading policy returned an invalid response."));
}
QVariant WorkspaceController::aiOutputLanguage() const {
    QSettings settings;
    const QString key=QStringLiteral("reader/preferences/aiOutputLanguage");
    // Preserve unknown future representations instead of converting them into
    // a normal empty-language preference. The settings UI diagnoses them.
    return settings.contains(key) ? settings.value(key) : QVariant(QString{});
}
QVariant WorkspaceController::aiReviewBeforeSending() const {
    QSettings settings;
    const QString key=QStringLiteral("reader/preferences/aiReviewBeforeSending");
    // Keep the existing Linux preview-first workflow until the user opts out.
    return settings.contains(key) ? settings.value(key) : QVariant(true);
}
QVariant WorkspaceController::aiPrereadingPolicy() const {
    QSettings settings;
    const QString key=QStringLiteral("reader/preferences/aiPrereadingPolicy");
    return settings.contains(key) ? settings.value(key) : QVariant(QStringLiteral("ask"));
}
bool WorkspaceController::setAiPrereadingPolicy(const QString &policy) {
    return setAiReadingWorkflow({{QStringLiteral("prereadingPolicy"),policy}});
}
bool WorkspaceController::setAiOutputLanguage(const QString &language) {
    return setAiReadingWorkflow({{QStringLiteral("outputLanguage"),language}});
}
bool WorkspaceController::setAiReviewBeforeSending(bool enabled) {
    return setAiReadingWorkflow({{QStringLiteral("reviewBeforeSending"),enabled}});
}
bool WorkspaceController::setAiReadingWorkflow(const QVariantMap &changes) {
    struct Change {QString field,key;QVariant previous,value;bool existed;};
    QList<Change> writes;
    QSettings settings;
    auto &pending=readingWorkflowPublicationPending();
    for(auto it=changes.cbegin();it!=changes.cend();++it) {
        QString name;QVariant fallback;
        if(it.key()==QStringLiteral("outputLanguage")){name=QStringLiteral("aiOutputLanguage");fallback=QString{};}
        else if(it.key()==QStringLiteral("reviewBeforeSending")){name=QStringLiteral("aiReviewBeforeSending");fallback=true;}
        else if(it.key()==QStringLiteral("prereadingPolicy")) {
            name=QStringLiteral("aiPrereadingPolicy");fallback=QStringLiteral("ask");
            if(!prereadingGate(it.value().toString(),QStringLiteral("idle"),false,QStringLiteral("question")).value("valid").toBool())return false;
        }
        else return false;
        if(it.value().metaType()!=fallback.metaType())return false;
        const auto key=QStringLiteral("reader/preferences/")+name;
        const bool existed=settings.contains(key);
        const auto previous=existed ? settings.value(key) : fallback;
        // Undecodable representations cannot be restored through QVariant after
        // a failed flush. Protect them before changing any key in this Save.
        if(!previous.isValid())return false;
        if(previous.metaType()==it.value().metaType() && previous==it.value() && !pending.contains(key))continue;
        writes.append({it.key(),key,previous,it.value(),existed});
    }
    if(writes.isEmpty())return true;
    for(const auto &write:writes)settings.setValue(write.key,write.value);
    settings.sync();
    if(settings.status()!=QSettings::NoError) {
        // Restore the shared QSettings cache as well as leaving the failed atomic
        // disk replacement untouched. A later retry must still flush and publish.
        for(const auto &write:writes) {
            pending.insert(write.key);
            if(write.existed)settings.setValue(write.key,write.previous);
            else settings.remove(write.key);
        }
        return false;
    }
    bool language=false,review=false,prereading=false;
    for(const auto &write:writes) {
        pending.remove(write.key);
        language|=write.field==QStringLiteral("outputLanguage");
        review|=write.field==QStringLiteral("reviewBeforeSending");
        prereading|=write.field==QStringLiteral("prereadingPolicy");
    }
    QList<QPointer<WorkspaceController>> recipients;
    for(auto *workspace:workspaces())recipients.append(workspace);
    for(const auto &workspace:recipients)if(workspace) {
        if(language) {
            QList<QPointer<ReaderController>> readers;
            for(auto *reader:workspace->m_tabs)readers.append(reader);
            for(const auto &reader:readers) {
                if(!workspace)break;
                // A signal listener may have saved a newer value reentrantly.
                const auto current=workspace->aiOutputLanguage();
                if(reader && current.metaType()==QMetaType::fromType<QString>())reader->setDefaultAiOutputLanguage(current.toString());
            }
            if(workspace)emit workspace->aiOutputLanguageChanged();
        }
        if(workspace && review)emit workspace->aiReviewBeforeSendingChanged();
        if(workspace && prereading)emit workspace->aiPrereadingPolicyChanged();
    }
    return true;
}

QVariant WorkspaceController::preference(const QString &key,const QVariant &fallback) const {
    QSettings settings;
    const auto plainFallback=fallback.metaType()==QMetaType::fromType<QJSValue>() ? fallback.value<QJSValue>().toVariant() : fallback;
    const auto storedKey=QStringLiteral("reader/preferences/")+key;
    const auto value=settings.value(storedKey,plainFallback);
    if(!value.isValid() && settings.contains(storedKey)) {
        // Legacy QJSValue preferences cannot be deserialized. Keep the stored bytes for
        // diagnosis and use the caller's explicit default until the user saves settings.
        qWarning("lyra-reader-preferences: an unreadable preference was retained; using its requested default");
        return plainFallback;
    }
    return value;
}
void WorkspaceController::setPreference(const QString &key,const QVariant &value) {
    QSettings settings;
    const auto plain=value.metaType()==QMetaType::fromType<QJSValue>() ? value.value<QJSValue>().toVariant() : value;
    settings.setValue(QStringLiteral("reader/preferences/")+key,plain);
}
QVariantMap WorkspaceController::pageCacheBudgetRules() const {
    return {{QStringLiteral("minimum"),RasterCache::minimumBudgetMiB},{QStringLiteral("maximum"),RasterCache::maximumBudgetMiB},
        {QStringLiteral("step"),RasterCache::budgetStepMiB},{QStringLiteral("defaultValue"),RasterCache::maximumKiB/1024}};
}
QVariant WorkspaceController::pageCacheBudgetMiB() const {
    const auto value=preference(QStringLiteral("pageCacheBudgetMiB"),RasterCache::maximumKiB/1024);
    if(value.metaType()==QMetaType::fromType<int>() || value.metaType()==QMetaType::fromType<uint>()
            || value.metaType()==QMetaType::fromType<qlonglong>() || value.metaType()==QMetaType::fromType<qulonglong>()) {
        bool ok=false;const auto parsed=value.toLongLong(&ok);
        if(ok && parsed>=RasterCache::minimumBudgetMiB && parsed<=RasterCache::maximumBudgetMiB
                && RasterCache::validBudgetMiB(int(parsed)))return int(parsed);
    }
    if(value.metaType()==QMetaType::fromType<QString>()) {
        bool ok=false;const int parsed=value.toString().toInt(&ok);
        if(ok && QString::number(parsed)==value.toString() && RasterCache::validBudgetMiB(parsed))return parsed;
    }
    return value;
}
bool WorkspaceController::pageCacheBudgetSupported() const {
    const auto value=pageCacheBudgetMiB();return value.metaType()==QMetaType::fromType<int>() && RasterCache::validBudgetMiB(value.toInt());
}
QString WorkspaceController::renderingVersion() const {return tr("Qt Quick %1 · PDFium").arg(QString::fromLatin1(qVersion()));}
QString WorkspaceController::applyPageCacheBudget(int value,const QVariant &expected) {
    if(!RasterCache::validBudgetMiB(value))return tr("Choose a supported page-cache budget.");
    const auto folder=QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    if(folder.isEmpty() || !QDir().mkpath(folder))return tr("The page-cache preference directory is unavailable.");
    QLockFile lease(QDir(folder).filePath(QStringLiteral("page-cache-preference.lock")));lease.setStaleLockTime(0);
    if(!lease.tryLock(0))return tr("Another window is saving the page-cache budget. Try again.");
    QSettings settings;settings.sync();
    if(settings.status()!=QSettings::NoError)return tr("The saved cache preference could not be read. Its value was kept.");
    const auto plain=expected.metaType()==QMetaType::fromType<QJSValue>() ? expected.value<QJSValue>().toVariant() : expected;
    if(pageCacheBudgetMiB()!=plain)return tr("The page-cache budget changed in another window. Reopen Settings before saving.");
    settings.setValue(QStringLiteral("reader/preferences/pageCacheBudgetMiB"),value);settings.sync();
    if(settings.status()!=QSettings::NoError)return tr("The page-cache budget could not be saved. Try again when saving is available.");
    // The LRU is native GUI-thread state. Visible scene items retain their own pixels.
    if(!RasterCache::setBudgetMiB(value))return tr("The page-cache budget could not be applied.");
    lease.unlock(); // Notifications may synchronously apply a newer preference.
    const auto revision=++cacheBudgetRevision();QList<QPointer<WorkspaceController>> recipients;
    for(auto *workspace:workspaces())recipients.append(workspace);
    for(const auto &workspace:recipients){if(revision!=cacheBudgetRevision())break;if(workspace)emit workspace->pageCacheBudgetChanged();}
    return {};
}
static bool togglePreference(const WorkspaceController &owner, const QString &key, bool fallback) {
    const auto value = owner.preference(key, fallback);
    if(value.metaType()==QMetaType::fromType<bool>())return value.toBool();
    // Native QSettings INI round trips booleans as canonical strings in a fresh process.
    if(value.metaType()==QMetaType::fromType<QString>() && (value.toString()==QStringLiteral("true") || value.toString()==QStringLiteral("false")))
        return value.toString()==QStringLiteral("true");
    qWarning() << "lyra-reader-preferences: invalid toggle retained, using default for" << key;
    return fallback;
}
bool WorkspaceController::focusModeBorder() const {
    return togglePreference(*this, QStringLiteral("showFocusModeBorder"), true);
}
bool WorkspaceController::reduceMotion() const {
    return togglePreference(*this, QStringLiteral("reduceMotion"), false);
}
bool WorkspaceController::applyReduceMotion(bool enabled) {
    const auto key = QStringLiteral("reader/preferences/reduceMotion");
    QSettings settings;
    settings.sync();
    const bool existed = settings.contains(key);
    const auto previous = settings.value(key);
    if (settings.status() != QSettings::NoError || (existed && !previous.isValid())) return false;
    settings.setValue(key, enabled);
    settings.sync();
    if (settings.status() != QSettings::NoError) {
        // A failed atomic write can still change the shared in-process settings cache.
        if (existed) settings.setValue(key, previous);
        else settings.remove(key);
        return false;
    }
    QList<QPointer<WorkspaceController>> recipients;
    for (auto *workspace : workspaces()) recipients.append(workspace);
    // A receiver may close a peer. Each binding reads the latest committed value.
    for (const auto &workspace : recipients)
        if (workspace) emit workspace->reduceMotionChanged();
    return true;
}
bool WorkspaceController::applyFocusModeBorder(bool enabled) {
    QSettings settings;
    settings.setValue(QStringLiteral("reader/preferences/showFocusModeBorder"),enabled);
    settings.sync();
    if(settings.status()!=QSettings::NoError)return false;
    const auto revision=++focusBorderRevision();
    QList<QPointer<WorkspaceController>> recipients;
    for(auto *workspace:workspaces())recipients.append(workspace);
    for(const auto &workspace:recipients) {
        if(revision!=focusBorderRevision())break;
        if(workspace)emit workspace->focusModeBorderChanged();
    }
    return true;
}
QString WorkspaceController::writeTextFile(const QUrl &url,const QString &text) {
    if (!url.isLocalFile()) return tr("Choose a local destination.");
    QSaveFile file(url.toLocalFile());
    if (!file.open(QIODevice::WriteOnly)) return file.errorString();
    const auto bytes=text.toUtf8();
    if (file.write(bytes)!=bytes.size() || !file.commit()) return file.errorString();
    return {};
}

void WorkspaceController::printDocument(ReaderController *reader,int currentPage) {
    if(!reader || !reader->pageCount())return;
    if(m_tabTransfer){emit printFinished(tr("Wait for the tab move to finish before printing."));return;}
    if(reader->pendingCommands()>0){emit printFinished(tr("Wait for the document operation to finish before printing."));return;}
    const auto document=reader->documentHandle();
    const auto pages=reader->pages();
    const auto revision=reader->editRevision();
    const QPointer<WorkspaceController> owner(this);
    const QPointer<ReaderController> readerGuard(reader);
    auto printer=std::make_shared<QPrinter>(QPrinter::HighResolution);
    printer->setDocName(reader->title());
    QPrintDialog dialog(printer.get());
    dialog.setMinMax(1,int(pages.size()));
    dialog.setOption(QAbstractPrintDialog::PrintPageRange,true);
    dialog.setOption(QAbstractPrintDialog::PrintCurrentPage,true);
    ++m_printJobs;
    const auto result=dialog.exec();
    if(!owner)return;
    --owner->m_printJobs;
    if(result!=QDialog::Accepted)return;
    if(!readerGuard || readerGuard->documentHandle()!=document || readerGuard->editRevision()!=revision) {
        emit owner->printFinished(tr("The document changed while the print dialog was open. Open Print again."));return;
    }
    owner->printDocumentToDevice(readerGuard,printer,currentPage);
}
void WorkspaceController::printDocumentToDevice(ReaderController *reader,const std::shared_ptr<QPrinter> &printer,int currentPage,bool showProgress) {
    if(!reader || !printer || !m_tabs.contains(reader) || !reader->pageCount())return;
    if(m_tabTransfer){emit printFinished(tr("Wait for the tab move to finish before printing."));return;}
    if(reader->pendingCommands()>0){emit printFinished(tr("Wait for the document operation to finish before printing."));return;}
    if(!printer->outputFileName().isEmpty()) {
        const auto destination=QUrl::fromLocalFile(printer->outputFileName());
        if(sameLocalFile(destination,reader->fileUrl()) || sameLocalFile(destination,QUrl::fromLocalFile(reader->data().value(QStringLiteral("document_revision")).toString()))) {
            emit printFinished(tr("Printing cannot overwrite the original PDF. Choose another destination."));return;
        }
    }
    const auto owner=QPointer<WorkspaceController>(this);
    ++m_printJobs;
    PdfPrintJob::start(reader->documentHandle(),reader->pages(),printer,currentPage,[owner](const QString &error){
        if(owner){--owner->m_printJobs;emit owner->printFinished(error);}
    },showProgress);
}
