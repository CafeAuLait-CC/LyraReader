#include "ReaderController.h"
#include "ReadingTermController.h"
#include "AiRequestOptions.h"
#include "DateFormatting.h"
#include "NativeRaster.h"
#include "RasterCache.h"
#include "RenderBudget.h"
#include <QUuid>
#include <algorithm>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QFile>
#include <QBuffer>
#include <QFutureWatcher>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QScopeGuard>
#include <QLoggingCategory>
#include <QtConcurrentRun>
#include <QPromise>
#include <QCoreApplication>
#include <QJSValue>
#include <QUrlQuery>
#include "SignatureArtwork.h"
#include "PaperAppearance.h"
#include <cmath>
#include <limits>
#include <deque>
#include <functional>
#include <mutex>

// FIFO mutations outlive their QObject host. Closing a tab cannot cancel a pending note flush.
class CommandQueue:public std::enable_shared_from_this<CommandQueue> {
public:
    void append(std::function<void()> task){
        std::lock_guard<std::mutex> lock(m_mutex);m_tasks.push_back(std::move(task));
        if(m_running)return;m_running=true;
        const auto self=shared_from_this();
        (void)QtConcurrent::run([self]{
            for(;;){std::function<void()> next;
                {std::lock_guard<std::mutex> lock(self->m_mutex);if(self->m_tasks.empty()){self->m_running=false;return;}next=std::move(self->m_tasks.front());self->m_tasks.pop_front();}
                next();
            }
        });
    }
private:
    std::mutex m_mutex;std::deque<std::function<void()>>m_tasks;bool m_running=false;
};

namespace {
// UI-thread weak observers let an old reader's asynchronous history save
// refresh a newly opened reader without retaining either QObject in its worker.
QList<QPointer<ReaderController>> &summaryHistoryObservers() {
    static QList<QPointer<ReaderController>> readers;
    return readers;
}
QString takeError(LyraReaderBuffer &buffer) {
    const auto message = QString::fromUtf8(reinterpret_cast<const char *>(buffer.data), qsizetype(buffer.len));
    lyra_reader_desktop_buffer_free(buffer);
    buffer = {};
    return message;
}
// A save/revision publishes a temporary Continuous layout before the shell restores
// its retained layout. Only intrinsic page sizes invalidate fitted presentation here.
bool samePageSizes(const QVariantList &before,const QVariantList &after) {
    if(before.size()!=after.size())return false;
    for(qsizetype i=0;i<before.size();++i) {
        const auto a=before[i].toMap(),b=after[i].toMap();
        for(const auto &key:{QStringLiteral("width"),QStringLiteral("height")}) {
            bool aOk=false,bOk=false;const double x=a.value(key).toDouble(&aOk),y=b.value(key).toDouble(&bOk);
            if(!aOk || !bOk || !std::isfinite(x) || x<=0 || x!=y)return false;
        }
    }
    return true;
}
struct OpenResult {
    std::shared_ptr<LyraReaderDesktopDocument> document;
    std::shared_ptr<NativeRasterSource> source;
    QVariantList pages,rows;
    QVariantMap layoutConfiguration;
    double width = 0;
    double height = 0;
    QVariantMap signature;
    QVariantMap recovery;
    QVariantMap xfa;
    QVariantMap rules;
    QVariant historyLimit;
    QVariantMap identity;
    QString revision;
    QString rasterRevision;
    QString documentId;
    QString error;
    LyraReaderOpenOutcome outcome=LyraReaderOpenOutcome::Unreadable;
};
struct RasterResult { ResidentImage image,backdrop; QString error; double actualScale = 0; qint64 elapsedMs = 0;bool cancelled=false,pressure=false; };
struct CommandResult { QVariant result; QString error; std::shared_ptr<NativeRasterSource> source; };
}

ReaderController::ReaderController(QObject *parent) : QObject(parent),m_cachePrefix(QUuid::createUuid().toString()+QLatin1Char('/')),m_mutations(std::make_shared<CommandQueue>()) {
    summaryHistoryObservers().append(this);
    connect(this,&ReaderController::dataChanged,this,[this]{m_outlineModel.setEntries(m_data.value(QStringLiteral("outline")).toList());});
    connect(this,&ReaderController::documentReset,this,[this]{m_outlineModel.setEntries({});});
    initAi();initPassages();initDocumentSelection();
    connect(this,&ReaderController::dataChanged,this,&ReaderController::unsavedChangesChanged);
    connect(this,&ReaderController::noteDraftsChanged,this,&ReaderController::unsavedChangesChanged);
    connect(this,&ReaderController::editDraftsChanged,this,&ReaderController::unsavedChangesChanged);
}
bool ReaderController::hasUnsavedChanges()const {
    const auto marks=m_data.value(QStringLiteral("marks")).toMap();
    const bool localOnly=m_data.value(QStringLiteral("xfa_status")).toMap().value(QStringLiteral("is_xfa")).toBool();
    return marks.value(QStringLiteral("page_pending")).toBool() ||
        (!localOnly && marks.value(QStringLiteral("pdf_dirty")).toBool()) || !m_noteDrafts.isEmpty() || hasEditDrafts();
}
ReaderController::~ReaderController(){if(m_selectionCancellation)m_selectionCancellation->store(true);abandonDocumentSummary();summaryHistoryObservers().removeIf([this](const auto &reader){return !reader || reader==this;});abandonTranslations();abandonSummaryBatch();m_indexCancellation->store(true);if(m_aiRegionPaperCancel)m_aiRegionPaperCancel->store(true);RasterJobs::cancel(m_aiRegionJob);clearRasterCache();NativeImageProvider::unregisterSource(m_contentSourceKey);}
void ReaderController::abandonDocumentSummary() {
    const auto document=m_document;const auto owner=m_aiSummaryOwner;
    m_aiSummaryOwner.clear();m_aiSummaryCancelId=0;
    if(!document || owner.isEmpty())return;
    const auto bytes=QJsonDocument(QJsonObject{{QStringLiteral("op"),QStringLiteral("ai_summary_retire")},{QStringLiteral("owner"),owner}}).toJson(QJsonDocument::Compact);
    struct Saved {bool changed=false,failed=false;};
    auto *watcher=new QFutureWatcher<Saved>(QCoreApplication::instance());
    connect(watcher,&QFutureWatcher<Saved>::finished,QCoreApplication::instance(),[watcher] {
        const auto result=watcher->result();watcher->deleteLater();
        if(result.failed)qWarning()<<"lyra-reader-summary: interrupted task history could not be saved";
        if(result.changed) {
            const auto observers=summaryHistoryObservers();
            for(const auto &reader:observers)if(reader)emit reader->summaryHistoryChanged();
        }
    });
    watcher->setFuture(QtConcurrent::run([document,bytes] {
        LyraReaderBuffer output{},error{};
        const auto cleanup=qScopeGuard([&]{lyra_reader_desktop_buffer_free(output);lyra_reader_desktop_buffer_free(error);});
        if(!lyra_reader_desktop_command(document.get(),reinterpret_cast<const std::uint8_t *>(bytes.constData()),std::size_t(bytes.size()),&output,&error))return Saved{false,true};
        // The native control buffers stay alive through parsing under cleanup.
        QJsonParseError failure{};
        const auto json=QJsonDocument::fromJson(QByteArray::fromRawData(reinterpret_cast<const char *>(output.data),qsizetype(output.len)),&failure);
        if(failure.error!=QJsonParseError::NoError || !json.isObject())return Saved{false,true};
        const auto result=json.object().value(QStringLiteral("result")).toObject();
        return Saved{result.contains(QStringLiteral("summary_partial_source")),!result.value(QStringLiteral("summary_history_warning")).toString().isEmpty()};
    }));
}
void ReaderController::abandonSummaryBatch(){
    const auto document=m_document;
    if(!document || m_summaryBatchState.isEmpty())return;
    // Stop admission immediately without UI-thread locks or I/O. Cleanup retains only the
    // native handle, never this QObject, and closes already in-flight transport handles.
    lyra_reader_desktop_cancel_summary_batch(document.get());
    const auto token=m_summaryBatchActive?m_summaryBatchActiveToken:m_summaryBatchPreparedToken;
    if(token.isEmpty())return;
    const auto bytes=QJsonDocument(QJsonObject{{QStringLiteral("op"),QStringLiteral("ai_summary_batch_cancel")},{QStringLiteral("token"),token}}).toJson(QJsonDocument::Compact);
    (void)QtConcurrent::run([document,bytes]{
        LyraReaderBuffer output{},error{};const auto cleanup=qScopeGuard([&]{lyra_reader_desktop_buffer_free(output);lyra_reader_desktop_buffer_free(error);});
        if(!lyra_reader_desktop_command(document.get(),reinterpret_cast<const std::uint8_t *>(bytes.constData()),std::size_t(bytes.size()),&output,&error))
            qWarning()<<"lyra-reader-summary: cleanup cancellation failed:"<<QString::fromUtf8(reinterpret_cast<const char *>(error.data),qsizetype(error.len));
    });
}
QString ReaderController::thumbnailPreviewKey(int page) const {
    return m_cachePrefix+QStringLiteral("thumbnail-preview:")+QString::number(page);
}
void ReaderController::clearRasterCache(const QVariantMap &transfer,const QVariantMap &next) {
    for(const auto &active:m_activeRasters)RasterJobs::cancel(active.ticket);
    m_tileDemand.clear();m_pageDemand.clear();m_manualDemand.clear();
    const auto previous=m_rasterRevision;
    m_rasterRevision=next.value(QStringLiteral("raster_sha256")).toString();
    const bool matches=!previous.isEmpty() && !m_rasterRevision.isEmpty() && !m_snapshotMode
        && previous==transfer.value(QStringLiteral("from")).toString()
        && m_rasterRevision==transfer.value(QStringLiteral("to")).toString();
    const auto entries=RasterCache::clearPrefix(m_cachePrefix,matches);
    if(entries.isEmpty())return;

    const auto pages=next.value(QStringLiteral("pages")).toList();
    const auto destinations=transfer.value(QStringLiteral("destinations")).toList();
    const auto rotations=transfer.value(QStringLiteral("preview_only"));
    if(destinations.size()!=m_pages.size() || rotations.metaType().id()!=QMetaType::QVariantList)return;
    QSet<int> previews;
    for(const auto &value:rotations.toList()) {
        const int old=QJsonValue::fromVariant(value).toInt(-1);
        if(old<0 || old>=destinations.size())return;
        previews.insert(old);
    }
    // Rust validates the permutation and excludes edits, including materialized
    // marks. Keep the original density and never promote a preview on another edit.
    for(const auto &entry:entries) {
        const int old=entry.thumbnailPage;
        if(old<0 || old>=destinations.size())continue;
        const int page=QJsonValue::fromVariant(destinations.at(old)).toInt(-1);
        if(page<0 || page>=pages.size())continue;
        if(previews.contains(old) || entry.scale==0) {
            const auto key=thumbnailPreviewKey(page);
            if(RasterCache::get(key).sizeInBytes()<entry.image.sizeInBytes())
                RasterCache::put(key,entry.image,page);
        } else if(samePageSizes({m_pages.at(old)},{pages.at(page)})) {
            RasterCache::put(m_cachePrefix+rasterKey(page,entry.scale,true),entry.image,page,entry.scale);
        }
    }
}
int ReaderController::cpuCacheKiB(){return RasterCache::costKiB();}

void ReaderController::setEditDraft(const QString &key,const QVariant &value) {
    if(key!=QStringLiteral("forms") && key!=QStringLiteral("redactions") && key!=QStringLiteral("content"))return;
    const auto next=value.metaType()==QMetaType::fromType<QJSValue>() ? value.value<QJSValue>().toVariant() : value;
    const bool empty=next.isNull() || (key==QStringLiteral("redactions") ? next.toList().isEmpty() : next.toMap().isEmpty());
    if(empty){if(m_editDrafts.remove(key))emit editDraftsChanged();return;}
    if(m_editDrafts.value(key)==next)return;
    m_editDrafts.insert(key,next);emit editDraftsChanged();
}

void ReaderController::setError(const QString &error) {
    if (m_error == error) return;
    m_error = error;
    emit errorChanged();
}

void ReaderController::dismissError() { setError({}); }

void ReaderController::setExternalChangePending(bool pending) {
    if (m_externalChangePending == pending) return;
    m_externalChangePending = pending;
    emit externalChangePendingChanged();
}

bool ReaderController::checkExternalDocument(bool force) {
    if(m_externalChecking || m_snapshotMode || !m_document || m_loading || m_pendingCommands)return false;
    const auto document=m_document;const auto generation=m_generation,mutation=m_mutationSequence;
    m_externalChecking=true;
    auto *watcher=new QFutureWatcher<CommandResult>(this);
    connect(watcher,&QFutureWatcher<CommandResult>::finished,this,[this,watcher,document,generation,mutation,force]{
        const auto result=watcher->result();watcher->deleteLater();m_externalChecking=false;
        if(document!=m_document || generation!=m_generation)return;
        if(mutation!=m_mutationSequence) {
            // Complete the observation ticket without acknowledging a stale version.
            // The next timer tick may check again once the edit has settled.
            emit externalDocumentChecked({},QString(),false);return;
        }
        const auto observation = result.result.toMap();
        const auto identity = observation.value(QStringLiteral("identity")).toString();
        // Acknowledgement suppresses repeated prompts, even when the update was
        // cancelled. Keep the review command until the two versions agree.
        if (!identity.isEmpty()) {
            QPointer<ReaderController> alive(this);
            setExternalChangePending(identity != m_data.value(QStringLiteral("document_id")).toString());
            if (!alive || document != m_document || generation != m_generation) return;
        }
        emit externalDocumentChecked(observation,result.error,force);
    });
    watcher->setFuture(QtConcurrent::run([document,force]{
        CommandResult result;LyraReaderBuffer output{},error{};
        const auto cleanup=qScopeGuard([&]{lyra_reader_desktop_buffer_free(output);lyra_reader_desktop_buffer_free(error);});
        const auto bytes=QJsonDocument(QJsonObject{{"op","external_document_check"},{"force",force}}).toJson(QJsonDocument::Compact);
        if(!lyra_reader_desktop_command(document.get(),reinterpret_cast<const std::uint8_t *>(bytes.constData()),std::size_t(bytes.size()),&output,&error)) {
            result.error=QString::fromUtf8(reinterpret_cast<const char *>(error.data),qsizetype(error.len));return result;
        }
        QJsonParseError failure{};const auto json=QJsonDocument::fromJson(QByteArray::fromRawData(reinterpret_cast<const char *>(output.data),qsizetype(output.len)),&failure);
        if(failure.error!=QJsonParseError::NoError || !json.isObject())result.error=QStringLiteral("The external PDF check returned invalid data.");
        else result.result=json.object().value("result").toObject().toVariantMap();
        return result;
    }));
    // Observation is not a user command: do not toggle controls or request scene
    // updates twice per second while an unchanged reader is idle.
    return true;
}

void ReaderController::openFile(const QUrl &url, const QString &password) {
    if(hasUnsavedReadingNotes()){setError(tr("Save or discard the reading-note draft before replacing this document."));return;}
    if(m_snapshotMode){setError(tr("This preview is read-only."));return;}
    if (!url.isLocalFile()) {
        setError(tr("Choose a local PDF file. This version cannot open remote URLs."));
        return;
    }
    if(chatDraftPending()) {
        QPointer<ReaderController> alive(this);
        flushAiChatDraft(true);
        if(!alive)return;
        if(chatDraftPending()) {setError(tr("Wait for the chat draft to save before replacing this document."));return;}
    }
    if (url != m_lastUrl && !m_latestBackupUrl.isEmpty()) {
        m_latestBackupUrl = QUrl();
        emit latestBackupChanged();
    }
    m_lastUrl = url;
    const auto generation = ++m_generation;
    resetAi();m_document.reset();setRasterSource({});
    clearFitPageSpacing();
    m_pages.clear();m_layoutRows.clear();m_layoutConfiguration.clear();
    clearRasterCache();
    m_pending.clear();
    m_failed.clear();
    m_requests.clear();
    m_documentWidth = 0;
    m_documentHeight = 0;
    m_data.clear();
    QPointer<ReaderController> metadataOwner(this);
    setExternalChangePending(false);
    if (!metadataOwner || m_generation != generation) return;
    setMetadataDraft({});
    if(!metadataOwner || m_generation!=generation)return;
    setDocumentPropertiesDraft({});
    if(!metadataOwner || m_generation!=generation)return;
    m_textPages.clear(); m_textPending.clear();m_noteDrafts.clear();emit noteDraftsChanged();m_editDrafts.clear();emit editDraftsChanged();
    emit dataChanged(); emit textPagesChanged();
    m_title = QFileInfo(url.toLocalFile()).fileName();
    m_loading = true;
    m_passwordRequired = false;
    m_wrongPassword = false;
    setError({});
    emit documentReset();
    emit documentChanged();
    emit loadingChanged();
    emit passwordRequiredChanged();
    auto *watcher = new QFutureWatcher<OpenResult>(this);
    connect(watcher, &QFutureWatcher<OpenResult>::finished, this, [this, watcher, generation] {
        auto result = watcher->result();
        watcher->deleteLater();
        if (generation != m_generation) return;
        m_loading = false;
        if (!result.error.isEmpty()) {
            m_passwordRequired = result.outcome==LyraReaderOpenOutcome::PasswordRequired || result.outcome==LyraReaderOpenOutcome::WrongPassword;
            m_wrongPassword = result.outcome==LyraReaderOpenOutcome::WrongPassword;
            setError(result.error);
            emit passwordRequiredChanged();
            emit loadingChanged();
            emit openFinished(false);
            return;
        }
        m_rasterRevision = result.rasterRevision;
        m_document = std::move(result.document);setRasterSource(std::move(result.source));
        m_pages = std::move(result.pages);m_layoutRows=std::move(result.rows);m_layoutConfiguration=std::move(result.layoutConfiguration);
        m_data.insert(QStringLiteral("signature_status"),result.signature);emit dataChanged();
        m_data.insert(QStringLiteral("recovery"),result.recovery);
        m_data.insert(QStringLiteral("xfa_status"),result.xfa);
        m_data.insert(QStringLiteral("document_revision"),result.revision);
        m_data.insert(QStringLiteral("document_id"),result.documentId);
        m_data.insert(QStringLiteral("document_identity"),result.identity);
        m_data.insert(QStringLiteral("annotation_rules"),result.rules);
        m_data.insert(QStringLiteral("ai_history_limit"),result.historyLimit);
        if(!result.recovery.value(QStringLiteral("error")).toString().isEmpty())setError(result.recovery.value(QStringLiteral("error")).toString());
        m_documentWidth = result.width;
        m_documentHeight = result.height;
        emit documentChanged();
        emit loadingChanged();
        emit openFinished(true);
        submit(QStringLiteral("outline"));
        submit(QStringLiteral("metadata"));
        submit(QStringLiteral("annotations"));
        submit(QStringLiteral("marks"));
    });
    const auto path = url.toLocalFile().toUtf8();
    const auto secret = password.toUtf8();
    watcher->setFuture(QtConcurrent::run([path, secret] {
        OpenResult result;
        LyraReaderBuffer error{}, info{};
        auto *raw = lyra_reader_desktop_open_checked(reinterpret_cast<const std::uint8_t *>(path.constData()), path.size(),
            secret.isEmpty() ? nullptr : reinterpret_cast<const std::uint8_t *>(secret.constData()), secret.size(), &result.outcome, &error);
        if (!raw) { result.error = takeError(error); return result; }
        result.document = std::shared_ptr<LyraReaderDesktopDocument>(raw, lyra_reader_desktop_close);
        if (!lyra_reader_desktop_info(raw, &info, &error)) { result.error = takeError(error); return result; }
        QJsonParseError parseError{};
        const auto json = QJsonDocument::fromJson(QByteArray::fromRawData(
            reinterpret_cast<const char *>(info.data), qsizetype(info.len)), &parseError);
        lyra_reader_desktop_buffer_free(info);
        if (parseError.error != QJsonParseError::NoError || !json.isObject()) {
            result.error = QStringLiteral("The document service returned invalid page information.");
            return result;
        }
        const auto object = json.object();
        result.pages = object.value(QStringLiteral("pages")).toArray().toVariantList();
        result.rows = object.value(QStringLiteral("rows")).toArray().toVariantList();
        result.layoutConfiguration={{QStringLiteral("mode"),object.value(QStringLiteral("mode")).toVariant()},{QStringLiteral("gap"),object.value(QStringLiteral("gap")).toVariant()}};
        result.width = object.value(QStringLiteral("width")).toDouble();
        result.height = object.value(QStringLiteral("height")).toDouble();
        result.signature = object.value(QStringLiteral("signature_status")).toObject().toVariantMap();
        result.recovery = object.value(QStringLiteral("recovery")).toObject().toVariantMap();
        result.xfa = object.value(QStringLiteral("xfa_status")).toObject().toVariantMap();
        result.rules = object.value(QStringLiteral("annotation_rules")).toObject().toVariantMap();
        result.historyLimit = object.value(QStringLiteral("ai_history_limit")).toVariant();
        result.revision = object.value(QStringLiteral("revision")).toString();
        result.rasterRevision = object.value(QStringLiteral("raster_sha256")).toString();
        result.documentId = object.value(QStringLiteral("document_id")).toString();
        result.identity = object.value(QStringLiteral("document_identity")).toObject().toVariantMap();
        result.source=NativeRasterSource::prepare(result.document,false,&result.error);
        return result;
    }));
}

bool ReaderController::openSnapshot(const std::shared_ptr<NativeRasterSource> &source,const QUrl &identity,const QString &title) {
    if(!source || m_document || m_source || m_snapshotMode)return false;
    m_snapshotMode=true;setRasterSource(source);m_lastUrl=identity;m_title=title;++m_generation;
    m_loading=true;emit documentChanged();emit loadingChanged();
    submit(QStringLiteral("layout"),{{QStringLiteral("mode"),QStringLiteral("Continuous")},{QStringLiteral("gap"),12}});
    return true;
}
void ReaderController::closeSnapshot() {
    if(!m_snapshotMode)return;
    ++m_generation;clearRasterCache();m_requests.clear();m_pending.clear();m_failed.clear();
    setRasterSource({});m_pages.clear();m_layoutRows.clear();m_layoutConfiguration.clear();m_textPages.clear();m_textPending.clear();m_data.clear();
    m_documentWidth=0;m_documentHeight=0;m_loading=false;
    emit documentReset();emit documentChanged();emit textPagesChanged();emit dataChanged();emit loadingChanged();
}
quint64 ReaderController::submitSnapshot(quint64 id,const QString &operation,const QVariantMap &arguments) {
    static const QSet<QString> readable{QStringLiteral("layout"),QStringLiteral("text"),QStringLiteral("outline"),QStringLiteral("references"),QStringLiteral("figures"),QStringLiteral("citations"),QStringLiteral("page_targets"),QStringLiteral("resolve_citations")};
    const auto source=m_source;const auto generation=m_generation;
    const auto cancelled=NativeRasterSource::isIndexQuery(operation)?m_indexCancellation:NativeRasterSource::Cancellation{};
    if(!source || !readable.contains(operation)) {
        const auto error=source ? tr("This preview is read-only.") : tr("This preview is closed.");
        QMetaObject::invokeMethod(this,[this,id,operation,error]{setError(error);emit commandFinished(id,operation,{},error);},Qt::QueuedConnection);return id;
    }
    const bool latest=operation==QStringLiteral("layout");if(latest)m_latestRead.insert(operation,id);
    ++m_pendingCommands;emit commandsChanged();
    auto *watcher=new QFutureWatcher<CommandResult>(this);
    connect(watcher,&QFutureWatcher<CommandResult>::finished,this,[this,watcher,id,operation,arguments,source,generation,latest,cancelled]{
        const auto result=watcher->result();watcher->deleteLater();--m_pendingCommands;emit commandsChanged();
        if(source!=m_source || generation!=m_generation || (cancelled && cancelled->load()) || (latest && m_latestRead.value(operation)!=id))return;
        const bool opening=m_loading && operation==QStringLiteral("layout");
        if(!result.error.isEmpty())setError(result.error);
        else if(operation==QStringLiteral("layout")) {
            const auto layout=result.result.toMap();m_pages=layout.value(QStringLiteral("pages")).toList();m_layoutRows=layout.value(QStringLiteral("rows")).toList();m_layoutConfiguration={{QStringLiteral("mode"),layout.value(QStringLiteral("mode"))},{QStringLiteral("gap"),layout.value(QStringLiteral("gap"))}};
            m_documentWidth=layout.value(QStringLiteral("width")).toDouble();m_documentHeight=layout.value(QStringLiteral("height")).toDouble();emit documentChanged();
        }else if(operation==QStringLiteral("text")) {
            const auto page=arguments.value(QStringLiteral("page")).toInt();m_textPages.insert(QString::number(page),result.result);emit textPagesChanged();
        }else {m_data.insert(operation,result.result);emit dataChanged();}
        if(operation==QStringLiteral("text"))m_textPending.remove(arguments.value(QStringLiteral("page")).toInt());
        if(opening){m_loading=false;emit loadingChanged();emit openFinished(result.error.isEmpty());}
        emit commandFinished(id,operation,result.result,result.error);
    });
    watcher->setFuture(QtConcurrent::run([source,operation,arguments,cancelled]{CommandResult result;auto request=arguments;request.insert(QStringLiteral("op"),operation);result.result=source->query(request,&result.error,cancelled);return result;}));
    return id;
}

void ReaderController::setRasterSource(std::shared_ptr<NativeRasterSource> source) {
    cancelIndexQueries();
    NativeImageProvider::unregisterSource(m_contentSourceKey);m_contentSourceKey.clear();m_source=std::move(source);
}
void ReaderController::cancelIndexQueries(){m_indexCancellation->store(true);m_indexCancellation=std::make_shared<std::atomic_bool>(false);}
QUrl ReaderController::contentPreviewUrl(int page,const QString &target,const QString &revision,double width,double height,double deviceScale) {
    if(!m_source || page<0 || page>=pageCount() || !std::isfinite(width) || !std::isfinite(height) || !std::isfinite(deviceScale) || width<=0 || height<=0 || width>8192 || height>8192 || deviceScale<=0)return {};
    const auto snapshot=m_data.value(QStringLiteral("content_objects")).toMap();
    if(snapshot.value(QStringLiteral("revision")).toString()!=revision || snapshot.value(QStringLiteral("page")).toInt()!=page)return {};
    QVariantMap item;for(const auto &value:snapshot.value(QStringLiteral("items")).toList())if(value.toMap().value(QStringLiteral("id")).toString()==target){item=value.toMap();break;}
    const auto kind=item.value(QStringLiteral("kind")).toString();if(kind!=QStringLiteral("image") && kind!=QStringLiteral("graphic"))return {};
    if(m_contentSourceKey.isEmpty())m_contentSourceKey=NativeImageProvider::registerSource(m_source);
    QUrl url(QStringLiteral("image://lyrapreview/")+m_contentSourceKey+QLatin1Char('/')+QString::number(page));QUrlQuery query;
    const auto add=[&](const QString &key,double number){query.addQueryItem(key,QString::number(number,'g',15));};
    const double pixelWidth=qBound(1.0,std::ceil(width*qBound(1.0,deviceScale,4.0)/32)*32,2048.0),pixelHeight=qBound(1.0,std::ceil(height*qBound(1.0,deviceScale,4.0)/32)*32,2048.0);
    if(kind==QStringLiteral("image")){
        query.addQueryItem(QStringLiteral("kind"),QStringLiteral("bitmap"));query.addQueryItem(QStringLiteral("target"),target);query.addQueryItem(QStringLiteral("revision"),revision);
        add(QStringLiteral("width"),pixelWidth);add(QStringLiteral("height"),pixelHeight);
    }else{
        const auto box=item.value(QStringLiteral("bounds")).toMap();const double x=box.value(QStringLiteral("x")).toDouble(),y=box.value(QStringLiteral("y")).toDouble(),w=box.value(QStringLiteral("width")).toDouble(),h=box.value(QStringLiteral("height")).toDouble();
        if(!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(w) || !std::isfinite(h) || w<=0 || h<=0)return {};
        add(QStringLiteral("x"),x);add(QStringLiteral("y"),y);add(QStringLiteral("w"),w);add(QStringLiteral("h"),h);add(QStringLiteral("scale"),qBound(.01,qMin(pixelWidth/w,pixelHeight/h),16.0));query.addQueryItem(QStringLiteral("annotations"),QStringLiteral("0"));
    }
    url.setQuery(query);return url;
}

bool ReaderController::retryPassword(const QString &password,qulonglong generation) {
    if(generation!=m_generation || !m_passwordRequired || m_loading || password.isEmpty())return false;
    openFile(m_lastUrl,password);return true;
}
bool ReaderController::cancelPasswordOpen(qulonglong generation) {
    if(generation!=m_generation || m_document || (!m_passwordRequired && !m_loading))return false;
    ++m_generation;m_loading=false;m_passwordRequired=false;m_wrongPassword=false;setError({});
    emit passwordRequiredChanged();emit loadingChanged();emit documentChanged();
    emit passwordOpenCancelled();return true;
}

quint64 ReaderController::submit(const QString &operation, const QVariantMap &arguments) {
    return submitWithId(++m_commandSequence,operation,arguments);
}

quint64 ReaderController::submitWithId(quint64 id,const QString &operation,const QVariantMap &arguments) {
    const auto document = m_document;
    if(m_snapshotMode)return submitSnapshot(id,operation,arguments);
    if (!document) {
        QMetaObject::invokeMethod(this, [this,id,operation] {
            emit commandFinished(id, operation, {}, tr("No document is open."));
        }, Qt::QueuedConnection);
        return id;
    }
    if(NativeRasterSource::isIndexQuery(operation))return submitSnapshot(id,operation,arguments);
    const bool changesRevision=operation==QStringLiteral("content_stage") || operation.startsWith(QStringLiteral("page_")) || operation.startsWith(QStringLiteral("replace_")) || operation==QStringLiteral("document_save") || operation==QStringLiteral("document_discard");
    if(hasUnsavedReadingNotes() && changesRevision) {
        const auto error=tr("Save or discard the reading-note draft before changing this document.");
        QMetaObject::invokeMethod(this,[this,id,operation,error]{setError(error);emit commandFinished(id,operation,{},error);},Qt::QueuedConnection);return id;
    }
    if(changesRevision && operation!=QStringLiteral("document_discard") && m_aiState.value(QStringLiteral("running")).toBool()) {
        const auto error=tr("Cancel the active AI request before changing the open document.");
        QMetaObject::invokeMethod(this,[this,id,operation,error]{setError(error);emit commandFinished(id,operation,{},error);},Qt::QueuedConnection);return id;
    }
    if(changesRevision && chatDraftPending()) {
        if(m_chatDeferredCommand) {
            const auto error=tr("A document operation is already waiting for the chat draft.");
            QMetaObject::invokeMethod(this,[this,id,operation,error]{setError(error);emit commandFinished(id,operation,{},error);},Qt::QueuedConnection);
            return id;
        }
        m_chatDeferredCommand=ChatDeferredCommand{id,m_generation,m_mutationSequence,operation,arguments};
        ++m_pendingCommands;
        QPointer<ReaderController> alive(this);
        emit commandsChanged();
        if(!alive)return 0;
        flushAiChatDraft();
        return id;
    }
    const bool blockedDrafts=operation==QStringLiteral("content_stage") ?
        (m_editDrafts.contains(QStringLiteral("forms")) || m_editDrafts.contains(QStringLiteral("redactions"))) : hasEditDrafts();
    if((operation==QStringLiteral("content_stage") || operation==QStringLiteral("page_stage") || operation==QStringLiteral("page_undo") || operation==QStringLiteral("page_redo") || operation==QStringLiteral("page_apply") || operation==QStringLiteral("page_discard") || operation==QStringLiteral("save_merge") || operation==QStringLiteral("save_split")) && blockedDrafts) {
        const auto error=tr("Save or clear pending form edits and redaction marks before changing pages.");
        QMetaObject::invokeMethod(this,[this,id,operation,error]{setError(error);emit commandFinished(id,operation,{},error);},Qt::QueuedConnection);
        return id;
    }
    if(operation==QStringLiteral("content_stage") && !m_noteDrafts.isEmpty()) {
        const auto error=tr("Save or discard the pending annotation note before editing PDF content.");
        QMetaObject::invokeMethod(this,[this,id,operation,error]{setError(error);emit commandFinished(id,operation,{},error);},Qt::QueuedConnection);return id;
    }
    // Save As keeps the current original and its drafts open; only in-place Save clears them.
    const bool unifiedSave=operation==QStringLiteral("document_save");
    const QString draftKey=operation==QStringLiteral("content_stage") ? QStringLiteral("content") : (unifiedSave || operation==QStringLiteral("save_forms") || operation==QStringLiteral("replace_forms")) ? QStringLiteral("forms") :
        ((operation==QStringLiteral("save_redactions") || operation==QStringLiteral("replace_redactions")) ? QStringLiteral("redactions") : QString{});
    const auto savedDraft=m_editDrafts.value(draftKey);
    const auto discardedNotes=m_noteDrafts,discardedEdits=m_editDrafts;
    QVariantList draftValues;
    if(draftKey==QStringLiteral("forms")) {const auto fields=savedDraft.toMap();for(const auto &field:fields)draftValues.append(field);}
    const bool draftMatchesRequest=!draftKey.isEmpty() && !savedDraft.isNull() &&
        (draftKey==QStringLiteral("content") ?
            savedDraft.toMap().value(QStringLiteral("command")).toMap()==arguments.value(QStringLiteral("command")).toMap() && savedDraft.toMap().value(QStringLiteral("page")).toInt()==arguments.value(QStringLiteral("page")).toInt() :
            draftKey==QStringLiteral("forms") ? draftValues==arguments.value(unifiedSave ? QStringLiteral("forms") : QStringLiteral("values")).toList() : savedDraft.toList()==arguments.value(QStringLiteral("areas")).toList());
    // Region snapshots and complete document-reading previews can be large. Their
    // controller-built maps contain plain values; serialize the immutable copy on the worker.
    const bool regionPayload=operation==QStringLiteral("region_create") || operation==QStringLiteral("region_snapshot") || operation==QStringLiteral("region_note") || operation==QStringLiteral("region_save_generated_note") || operation==QStringLiteral("knowledge_start") || operation==QStringLiteral("ai_reading_note_update");
    const auto generationError=aiGenerationSerializationError(arguments.value(QStringLiteral("request")).toMap());
    QByteArray bytes;
    if(!regionPayload && generationError.isEmpty()) {
        auto request=QJsonObject::fromVariantMap(arguments);request.insert(QStringLiteral("op"),operation);
        if(operation==QStringLiteral("reduction_preview") || operation==QStringLiteral("reduction_cancel"))
            request.insert(QStringLiteral("ticket"),qint64(id));
        bytes=QJsonDocument(request).toJson(QJsonDocument::Compact);
    }
    const bool eraseControl=operation.startsWith(QStringLiteral("ink_erase_")) && operation!=QStringLiteral("ink_erase_commit");
    const bool mutation=operation==QStringLiteral("content_stage") || operation==QStringLiteral("document_discard") || operation==QStringLiteral("document_save") || operation==QStringLiteral("ink_erase_commit") || operation.startsWith(QStringLiteral("mark_")) || operation.startsWith(QStringLiteral("marks_")) || operation.startsWith(QStringLiteral("bookmark_")) || operation.startsWith(QStringLiteral("file_")) || operation.startsWith(QStringLiteral("page_")) || operation.startsWith(QStringLiteral("save_")) || operation.startsWith(QStringLiteral("replace_")) || operation==QStringLiteral("extract_pages");
    if(mutation)++m_mutationSequence;
    const auto mutationSequence=m_mutationSequence;
    const auto generation = m_generation;
    const bool summaryOrderedPreview=operation==QStringLiteral("ai_preview") && m_aiSummaryCancelId;
    const bool admittingSummary=operation==QStringLiteral("ai_summary_review_prepare");
    const bool admittingAi=operation==QStringLiteral("ai_start") && m_aiState.value(QStringLiteral("running")).toBool();
    const auto previewEpoch=m_aiPreviewEpoch;
    const bool latestOnly=operation==QStringLiteral("translation_prepare") || operation==QStringLiteral("ai_summary_cached") || operation==QStringLiteral("search") || operation==QStringLiteral("bibtex") || operation==QStringLiteral("layout") || operation==QStringLiteral("ai_preview") || operation==QStringLiteral("ai_summary_review_prepare") || operation==QStringLiteral("ai_summary_catalog") || operation==QStringLiteral("ai_summary_inspect") || operation==QStringLiteral("ai_summary_prepare") || operation==QStringLiteral("ai_summary_batch_prepare") || operation==QStringLiteral("split_plan") || operation==QStringLiteral("content_objects");
    if(latestOnly)m_latestRead.insert(operation,id);
    if(changesRevision)++m_revisionCommands;
    ++m_pendingCommands;
    QPointer<ReaderController> alive(this);emit commandsChanged();if(!alive)return 0;
    // A direct UI listener can retire the reviewed connection before work is queued.
    if((admittingAi || admittingSummary) && (document!=m_document || generation!=m_generation || previewEpoch!=m_aiPreviewEpoch
                      || (admittingAi && m_aiState.value(QStringLiteral("cancelRequested")).toBool())
                      || (admittingSummary && (m_aiSummaryOwner.isEmpty() || m_aiSummaryOwner!=arguments.value(QStringLiteral("owner")).toString())))) {
        --m_pendingCommands;
        emit commandsChanged();
        return 0;
    }
    auto *watcher = new QFutureWatcher<CommandResult>(this);
    connect(watcher, &QFutureWatcher<CommandResult>::finished, this, [this,watcher,id,operation,arguments,generation,latestOnly,document,mutation,eraseControl,changesRevision,mutationSequence,draftKey,savedDraft,draftMatchesRequest,discardedNotes,discardedEdits] {
        const auto outcome = watcher->result();
        watcher->deleteLater();
        // Direct notification listeners may close this reader or publish a newer revision.
        QPointer<ReaderController> currentReader(this);
        const auto revisionDone=qScopeGuard([this,currentReader,changesRevision] {
            if(currentReader && changesRevision){--m_revisionCommands;emit commandsChanged();}
        });
        auto deliveryGeneration=m_generation;
        const auto current=[&]{return currentReader && document==m_document && deliveryGeneration==m_generation;};
        --m_pendingCommands;
        emit commandsChanged();if(!current())return;
        // A page revision invalidates raster/read results, but later queued mutations
        // still belong to this same document and must deliver their new state.
        if(document!=m_document || (!mutation && generation!=m_generation))return;
        deliveryGeneration=m_generation;
        if((operation==QStringLiteral("marks") || operation==QStringLiteral("content_objects")) && mutationSequence!=m_mutationSequence)return;
        if(latestOnly && m_latestRead.value(operation)!=id)return;
        if (!outcome.error.isEmpty() && !operation.startsWith(QStringLiteral("reduction_")) && operation!=QStringLiteral("split_plan") && operation!=QStringLiteral("region_thumbnail") && !operation.startsWith(QStringLiteral("ai_")) && !operation.startsWith(QStringLiteral("knowledge_")) && !operation.startsWith(QStringLiteral("translation_"))) {setError(outcome.error);if(!current())return;}
        else if (operation==QStringLiteral("content_stage") || operation==QStringLiteral("page_stage") || operation==QStringLiteral("page_undo") || operation==QStringLiteral("page_redo") || operation==QStringLiteral("page_discard") || operation==QStringLiteral("page_apply") || operation==QStringLiteral("document_save") || operation==QStringLiteral("document_discard")) {
            const auto revision=outcome.result.toMap();
            const auto info=revision.value(QStringLiteral("info")).toMap();
            const auto previousIdentity=m_data.value(QStringLiteral("document_identity")).toMap();
            // This is a shell viewport policy, not a second transaction history.
            // Undo/redo opt in only while the content-editing row owns the viewport.
            const bool contentRevision=operation==QStringLiteral("content_stage") ||
                ((operation==QStringLiteral("page_undo") || operation==QStringLiteral("page_redo")) && arguments.value(QStringLiteral("preserve_viewport")).toBool());
            const bool keepLayout=contentRevision && !m_layoutRows.isEmpty() && samePageSizes(m_pages,info.value(QStringLiteral("pages")).toList());
            emit revisionAboutToChange(keepLayout);if(!current())return;
            setRasterSource(outcome.source);
            const bool reloadForms=m_data.contains(QStringLiteral("forms"));
            rememberTranslationView(operation,revision.value(QStringLiteral("report")).toMap());
            ++m_generation;deliveryGeneration=m_generation;resetAi(true);if(!current())return;
            clearRasterCache(revision.value(QStringLiteral("thumbnail_transfer")).toMap(),info);
            m_pending.clear();m_failed.clear();m_requests.clear();m_textPages.clear();m_textPending.clear();
            if(!samePageSizes(m_pages,info.value(QStringLiteral("pages")).toList()))clearFitPageSpacing();
            if(!keepLayout){m_pages=info.value(QStringLiteral("pages")).toList();m_layoutRows=info.value(QStringLiteral("rows")).toList();m_layoutConfiguration={{QStringLiteral("mode"),info.value(QStringLiteral("mode"))},{QStringLiteral("gap"),info.value(QStringLiteral("gap"))}};m_documentWidth=info.value(QStringLiteral("width")).toDouble();m_documentHeight=info.value(QStringLiteral("height")).toDouble();}
            m_data.clear();m_data.insert(QStringLiteral("marks"),revision.value(QStringLiteral("marks")));m_data.insert(QStringLiteral("signature_status"),info.value(QStringLiteral("signature_status")));
            m_data.insert(QStringLiteral("xfa_status"),info.value(QStringLiteral("xfa_status")));
            m_data.insert(QStringLiteral("document_revision"),info.value(QStringLiteral("revision")));
            m_data.insert(QStringLiteral("document_id"),info.value(QStringLiteral("document_id")));
            m_data.insert(QStringLiteral("document_identity"),info.value(QStringLiteral("document_identity")));
            m_data.insert(QStringLiteral("annotation_rules"),info.value(QStringLiteral("annotation_rules")));
            m_data.insert(QStringLiteral("ai_history_limit"),info.value(QStringLiteral("ai_history_limit")));
            // A verified in-place revision can change the bytes and therefore the DocumentId.
            // Hand the previous identity to the window before the reset so the live position is
            // carried under the new identity (the Rust rule verifies the new primary first).
            const auto currentIdentity=m_data.value(QStringLiteral("document_identity")).toMap();
            if(!previousIdentity.value(QStringLiteral("document_id")).toString().isEmpty()
                    && previousIdentity.value(QStringLiteral("document_id")).toString()!=currentIdentity.value(QStringLiteral("document_id")).toString()) {
                setExternalChangePending(false);
                if (!current()) return;
                emit documentIdentityReplaced(previousIdentity);
                if(!current())return;
            }
            setMetadataDraft({});if(!current())return;
            if(operation==QStringLiteral("document_discard") && arguments.contains(QStringLiteral("external_identity"))) {
                setDocumentPropertiesDraft({});if(!current())return;
            }
            emit documentReset();if(!current())return;emit documentChanged();if(!current())return;emit dataChanged();if(!current())return;emit textPagesChanged();if(!current())return;
            submit(QStringLiteral("outline"));if(!current())return;submit(QStringLiteral("metadata"));if(!current())return;
            if(reloadForms){submit(QStringLiteral("forms"));if(!current())return;}
        } else if (operation == QStringLiteral("text")) {
            const int page = arguments.value(QStringLiteral("page")).toInt();
            m_textPending.remove(page);
            m_textPages.insert(QString::number(page), outcome.result);
            emit textPagesChanged();if(!current())return;
        } else if (operation == QStringLiteral("layout")) {
            const auto layout = outcome.result.toMap();
            m_pages = layout.value(QStringLiteral("pages")).toList();
            m_layoutRows = layout.value(QStringLiteral("rows")).toList();
            m_layoutConfiguration={{QStringLiteral("mode"),layout.value(QStringLiteral("mode"))},{QStringLiteral("gap"),layout.value(QStringLiteral("gap"))}};
            m_documentWidth = layout.value(QStringLiteral("width")).toDouble();
            m_documentHeight = layout.value(QStringLiteral("height")).toDouble();
            emit documentChanged();if(!current())return;
        } else if (!eraseControl && operation!=QStringLiteral("annotation_copy")
                   && !operation.startsWith(QStringLiteral("reduction_"))
                   && !operation.startsWith(QStringLiteral("external_document_")) && operation!=QStringLiteral("ai_summary_cached") && !operation.startsWith(QStringLiteral("region_")) && !operation.startsWith(QStringLiteral("knowledge_"))) {
            const bool marks=operation==QStringLiteral("ink_erase_commit") || operation==QStringLiteral("marks") || operation.startsWith(QStringLiteral("mark_")) || operation.startsWith(QStringLiteral("marks_")) || operation.startsWith(QStringLiteral("bookmark_")) || operation.startsWith(QStringLiteral("file_"));
            m_data.insert(marks ? QStringLiteral("marks") : operation, outcome.result);
            emit dataChanged();if(!current())return;
        }
        if (!outcome.error.isEmpty() && operation == QStringLiteral("text"))
            m_textPending.remove(arguments.value(QStringLiteral("page")).toInt());
        if(outcome.error.isEmpty() && draftMatchesRequest && m_editDrafts.value(draftKey)==savedDraft)
            {setEditDraft(draftKey,{});if(!current())return;}
        if(!outcome.error.isEmpty() && operation==QStringLiteral("content_stage") && draftMatchesRequest && m_editDrafts.value(draftKey)==savedDraft) {
            auto preserved=savedDraft.toMap();preserved.insert(QStringLiteral("error"),outcome.error);setEditDraft(draftKey,preserved);if(!current())return;
        }
        if(outcome.error.isEmpty() && operation==QStringLiteral("document_discard")) {
            for(auto it=discardedNotes.cbegin();it!=discardedNotes.cend();++it)if(m_noteDrafts.value(it.key())==it.value()){clearNoteDraft(it.key());if(!current())return;}
            for(auto it=discardedEdits.cbegin();it!=discardedEdits.cend();++it)if(m_editDrafts.value(it.key())==it.value()){setEditDraft(it.key(),{});if(!current())return;}
        }
        if(outcome.error.isEmpty() && (operation==QStringLiteral("mark_update") || operation==QStringLiteral("mark_text_update"))) {
            const auto annotationId=arguments.value(QStringLiteral("id")).toString();
            const auto patch=arguments.value(QStringLiteral("patch")).toMap();
            if(patch.contains(QStringLiteral("note")) && m_noteDrafts.value(annotationId)==patch.value(QStringLiteral("note"))){clearNoteDraft(annotationId);if(!current())return;}
        }
        if (outcome.error.isEmpty() && (operation == QStringLiteral("document_save")
                || operation == QStringLiteral("page_apply") || operation.startsWith(QStringLiteral("replace_")))) {
            const auto result = outcome.result.toMap();
            const auto report = operation.startsWith(QStringLiteral("replace_"))
                ? result : result.value(QStringLiteral("report")).toMap();
            const auto backup = report.value(QStringLiteral("backup_path")).toString();
            if (!backup.isEmpty()) {
                m_latestBackupUrl = QUrl::fromLocalFile(backup);
                emit latestBackupChanged();
                if (!current()) return;
            }
        }
        emit commandFinished(id, operation, outcome.result, outcome.error);
    });
    const auto regionArguments=regionPayload ? arguments : QVariantMap{};
    auto task=[document,bytes,operation,regionArguments,regionPayload,generationError] {
        if(!generationError.isEmpty())return CommandResult{{},generationError,{}};
        auto payload=bytes;
        if(regionPayload) {
            auto request=QJsonObject::fromVariantMap(regionArguments);request.insert(QStringLiteral("op"),operation);
            payload=QJsonDocument(request).toJson(QJsonDocument::Compact);
        }
        CommandResult result;
        LyraReaderBuffer output{}, error{};
        if (!lyra_reader_desktop_command(document.get(), reinterpret_cast<const std::uint8_t *>(payload.constData()), payload.size(), &output, &error)) {
            result.error = takeError(error);
            return result;
        }
        QJsonParseError parseError{};
        const auto json = QJsonDocument::fromJson(QByteArray::fromRawData(reinterpret_cast<const char *>(output.data), qsizetype(output.len)), &parseError);
        lyra_reader_desktop_buffer_free(output);
        if (parseError.error != QJsonParseError::NoError || !json.isObject())
            result.error = QStringLiteral("The document service returned an invalid response.");
        else result.result = json.object().value(QStringLiteral("result")).toVariant();
        if(result.error.isEmpty() && (operation==QStringLiteral("region_get") || operation==QStringLiteral("region_reopen"))) {
            auto detail=result.result.toMap();
            const auto png=operation==QStringLiteral("region_get") ? detail.value(QStringLiteral("attachment")).toMap().value(QStringLiteral("png")) : detail.value(QStringLiteral("image_png"));
            detail.insert(QStringLiteral("image_url"),QUrl(QStringLiteral("data:image/png;base64,")+png.toString()));
            result.result=detail;
        }
        if(result.error.isEmpty() && operation==QStringLiteral("region_thumbnail")) {
            const auto capture=result.result.toMap();
            // Decode off the GUI thread under the existing temporary-pixel admission budget.
            auto reservation=RenderBudget::reserve(RenderBudget::Kind::Resident,RenderBudget::maximumJobBytes);
            if(!reservation)result.error=QStringLiteral("Preview memory is busy. Reopen Reading notes to try again.");
            else {
                const auto url=QUrl(QStringLiteral("data:image/png;base64,")+capture.value(QStringLiteral("png")).toString());
                const auto image=NativeImageProvider::rawImage(url,64*1024,&result.error);
                QByteArray png;QBuffer buffer(&png);
                if(image.isNull() || !buffer.open(QIODevice::WriteOnly) || !image.save(&buffer,"PNG"))result.error=QStringLiteral("The saved capture thumbnail could not be decoded.");
                else result.result=QVariantMap{{QStringLiteral("id"),capture.value(QStringLiteral("id"))},{QStringLiteral("revision"),capture.value(QStringLiteral("revision"))},{QStringLiteral("width"),image.width()},{QStringLiteral("height"),image.height()},{QStringLiteral("image_url"),QUrl(QStringLiteral("data:image/png;base64,")+QString::fromLatin1(png.toBase64()))}};
            }
            if(!result.error.isEmpty())result.result=QVariantMap{};
        }
        if(result.error.isEmpty() && (operation==QStringLiteral("content_stage") || operation==QStringLiteral("page_stage") || operation==QStringLiteral("page_undo") || operation==QStringLiteral("page_redo") || operation==QStringLiteral("page_discard") || operation==QStringLiteral("page_apply") || operation==QStringLiteral("document_save") || operation==QStringLiteral("document_discard")))
            result.source=NativeRasterSource::prepare(document,false,&result.error);
        return result;
    };
    const bool regionWrite=operation.startsWith(QStringLiteral("region_")) && operation!=QStringLiteral("region_get") && operation!=QStringLiteral("region_list") && operation!=QStringLiteral("region_thumbnail") && operation!=QStringLiteral("region_reopen");
    if(mutation || regionWrite || eraseControl || summaryOrderedPreview || operation.startsWith(QStringLiteral("ai_summary_review_")) || operation==QStringLiteral("ai_start") || operation==QStringLiteral("ai_cancel") || operation==QStringLiteral("knowledge_start") || operation==QStringLiteral("knowledge_cancel") || operation==QStringLiteral("knowledge_skip")){
        auto promise=std::make_shared<QPromise<CommandResult>>();promise->start();watcher->setFuture(promise->future());
        m_mutations->append([task,promise]{try{promise->addResult(task());}catch(...){promise->addResult(CommandResult{{},QStringLiteral("The command worker stopped unexpectedly.")});}promise->finish();});
    }else watcher->setFuture(QtConcurrent::run(std::move(task)));
    return id;
}

QStringList ReaderController::signatureFonts() const {return SignatureArtwork::fonts();}
QColor ReaderController::paperBackground(const QString &appearance)const{return PaperAppearance::displayColor(Qt::white,PaperAppearance::mode(appearance));}
QVariantMap ReaderController::typedSignatureImage(const QString &name,const QString &family) const {return SignatureArtwork::typed(name,family);}
QVariantMap ReaderController::formattedAnnotationDate(double referenceSeconds,const QString &localeName)const{return DateFormatting::annotationCreated(referenceSeconds,localeName);}
QVariantMap ReaderController::formattedDate(const QString &style,const QString &isoDay,const QString &localeName) const {return DateFormatting::format(style,isoDay,localeName);}
QVariantMap ReaderController::datePicture(const QString &text,int clockwiseDegrees) const {return DateFormatting::picture(text,clockwiseDegrees);}
QVariantMap ReaderController::signatureImage(const QUrl &url) const {
    if(!url.isLocalFile())return {{"error",tr("Choose a local PNG or JPEG signature image.")}};
    QFile file(url.toLocalFile());
    if(!file.open(QIODevice::ReadOnly) || file.size()>8*1024*1024)return {{"error",tr("The signature image could not be read or exceeds 8 MiB.")}};
    const auto bytes=file.read(8*1024*1024+1);const auto size=NativeImageProvider::artworkSize(bytes);
    if(size.isEmpty())return {{"error",tr("Choose a PNG or JPEG up to 8192 pixels per side and 16 megapixels.")}};
    return {{"image",QString::fromLatin1(bytes.toBase64())},{"width",size.width()},{"height",size.height()}};
}
QVariantMap ReaderController::selectionText(int page,int start,int end) const {
    if(!m_document)return {{QStringLiteral("ready"),false}};
    if(page<0 || start<0 || end<0)return {{QStringLiteral("error"),QStringLiteral("The selection indices are invalid")}};
    LyraReaderBuffer out{},error{};
    const auto status=lyra_reader_desktop_selection_text(m_document.get(),uint(page),uint(start),uint(end),&out,&error);
    if(status==LyraReaderSelectionStatus::Error)return {{QStringLiteral("error"),takeError(error)}};
    if(status==LyraReaderSelectionStatus::NotPrepared)return {{QStringLiteral("ready"),false}};
    return {{QStringLiteral("ready"),true},{QStringLiteral("text"),takeError(out)}};
}
QVariantList ReaderController::selectionRects(int page,int start,int end) {
    if (!m_document || page<0 || start<0 || end<0) return {};
    LyraReaderSelectionRects out{};
    LyraReaderBuffer error{};
    const auto status=lyra_reader_desktop_selection_rects(m_document.get(),uint(page),uint(start),uint(end),&out,&error);
    if (status==LyraReaderSelectionStatus::Error) {
        qWarning().noquote()<<takeError(error);
        return {};
    }
    if (status==LyraReaderSelectionStatus::NotPrepared) {
        // The bounded Rust page cache can evict geometry while the Qt text
        // layer is still available. Warm it off the GUI thread once per page.
        if (!m_textPending.contains(page)) {
            m_textPending.insert(page);
            const auto generation=m_generation;
            QMetaObject::invokeMethod(this,[this,page,generation] {
                if (generation==m_generation) submit(QStringLiteral("text"),{{QStringLiteral("page"),page}});
            },Qt::QueuedConnection);
        }
        return {};
    }
    QVariantList rects;
    rects.reserve(qsizetype(out.len));
    for (std::size_t i=0;i<out.len;++i) {
        const auto &r=out.rects[i];
        rects.append(QVariantMap{{"x",r.x},{"y",r.y},{"width",r.width},{"height",r.height}});
    }
    lyra_reader_desktop_selection_rects_free(out);
    return rects;
}
QVariantMap ReaderController::normalizedCopiedText(const QString &text) const {
    // At most three UTF-8 bytes per UTF-16 unit; bound the conversion before allocating.
    if(quint64(text.size())>lyra_reader_desktop_selection_copy_limit()/3)
        return {{QStringLiteral("error"),QStringLiteral("The copied selection exceeds the native clipboard size limit")}};
    const auto utf8=text.toUtf8();LyraReaderBuffer out{},error{};
    if(!lyra_reader_desktop_selection_copy_text(reinterpret_cast<const std::uint8_t *>(utf8.constData()),std::size_t(utf8.size()),&out,&error))
        return {{QStringLiteral("error"),takeError(error)}};
    return {{QStringLiteral("text"),takeError(out)}};
}
namespace {
// One page index as QML can deliver it: a finite, non-negative integer that fits the C ABI's
// u32. Range against the document is deliberately NOT checked here: the shared policy
// sanitizes an out-of-document click, a stale selection entry and a stale anchor instead of
// refusing them, and this adapter must not resurrect the old Qt refusal.
bool pageSelectionIndex(const QVariant &value,double *result) {
    if(value.metaType().id()==QMetaType::QString || value.metaType().id()==QMetaType::Bool)return false;
    bool ok=false;const double page=value.toDouble(&ok);
    if(!ok || !std::isfinite(page) || page!=std::floor(page) || page<0
            || page>double(std::numeric_limits<std::uint32_t>::max()))return false;
    *result=page;return true;
}
}
QVariantMap ReaderController::updatePageSelection(const QVariantList &selected,const QVariant &anchor,double page,int intent) const {
    const auto failure=[](const QString &message){return QVariantMap{{QStringLiteral("error"),message}};};
    if(intent<0 || intent>2)return failure(tr("The page selection action is invalid."));
    double target=0;if(!pageSelectionIndex(page,&target))return failure(tr("The page selection target is outside the document."));
    QVector<std::uint32_t> pages;pages.reserve(selected.size());
    for(const auto &value:selected){double p=0;if(!pageSelectionIndex(value,&p))return failure(tr("The page selection belongs to a different document revision."));pages.append(std::uint32_t(p));}
    const auto rawAnchor=anchor.metaType()==QMetaType::fromType<QJSValue>()?anchor.value<QJSValue>().toVariant():anchor;
    std::int64_t selectedAnchor=-1;
    if(rawAnchor.isValid() && !rawAnchor.isNull()){double p=0;if(!pageSelectionIndex(rawAnchor,&p))return failure(tr("The page selection anchor is invalid."));selectedAnchor=std::int64_t(p);}
    const LyraReaderPageSelectionRequest request{std::uint32_t(pageCount()),std::uint32_t(target),std::uint32_t(intent),selectedAnchor,pages.constData(),std::size_t(pages.size())};
    LyraReaderBuffer out{},error{};
    if(!lyra_reader_desktop_page_selection_update(&request,&out,&error))return failure(takeError(error));
    const auto release=qScopeGuard([&]{lyra_reader_desktop_buffer_free(out);});
    if(out.len>std::size_t(std::numeric_limits<qsizetype>::max()))return failure(tr("The native page selection response is invalid."));
    QJsonParseError parse{};const auto result=QJsonDocument::fromJson(QByteArray::fromRawData(reinterpret_cast<const char *>(out.data),qsizetype(out.len)),&parse);
    if(parse.error!=QJsonParseError::NoError || !result.isObject())return failure(tr("The native page selection response is invalid."));
    return result.object().toVariantMap();
}
qint64 ReaderController::pageSelectionEditAnchor(const QVariantList &selected) const {
    QVector<std::uint32_t> pages;pages.reserve(selected.size());
    for(const auto &value:selected){double p=0;if(!pageSelectionIndex(value,&p))return -1;pages.append(std::uint32_t(p));}
    return lyra_reader_desktop_page_selection_edit_anchor(pages.constData(),std::size_t(pages.size()));
}
void ReaderController::requestText(int page) {
    if (page < 0 || page >= pageCount() || m_textPages.contains(QString::number(page)) || m_textPending.contains(page)) return;
    m_textPending.insert(page);
    submit(QStringLiteral("text"), {{QStringLiteral("page"),page}});
}

quint64 ReaderController::requestNoteMarkers(int page,const QVariantList &entries) {
    const auto id=++m_commandSequence;const auto source=m_source;const auto generation=m_generation;
    if(!source || page<0 || page>=pageCount())return id;
    ++m_pendingCommands;emit commandsChanged();
    auto *watcher=new QFutureWatcher<CommandResult>(this);
    connect(watcher,&QFutureWatcher<CommandResult>::finished,this,[this,watcher,id,page,source,generation]{
        const auto result=watcher->result();watcher->deleteLater();--m_pendingCommands;emit commandsChanged();
        if(source!=m_source || generation!=m_generation)return;
        emit noteMarkersReady(id,page,result.result.toMap().value(QStringLiteral("markers")).toList(),result.error);
    });
    const bool textWasLoaded=m_textPages.contains(QString::number(page));
    watcher->setFuture(QtConcurrent::run([source,page,entries,textWasLoaded]{
        const QVariantMap query{{QStringLiteral("op"),QStringLiteral("note_markers")},
            {QStringLiteral("page"),page},{QStringLiteral("entries"),entries}};
        CommandResult result;result.result=source->query(query,&result.error);
        // The bounded engine cache may have evicted a page still held by the view.
        // Warm only this live page, on the worker and on this same immutable source.
        if(result.error.isEmpty() && textWasLoaded && !result.result.toMap().value(QStringLiteral("prepared")).toBool()) {
            source->query({{QStringLiteral("op"),QStringLiteral("text")},{QStringLiteral("page"),page}},&result.error);
            if(result.error.isEmpty())result.result=source->query(query,&result.error);
        }
        return result;
    }));
    return id;
}

void ReaderController::setLayout(const QString &mode, double gap) {
    if(!m_fitPresentation.isEmpty() && (m_fitPresentation.value(QStringLiteral("mode")).toString()!=mode
            || m_fitPresentation.value(QStringLiteral("preferredGap")).toDouble()!=gap))clearFitPageSpacing();
    clearAiRegionPaper();
    submit(QStringLiteral("layout"), {{QStringLiteral("mode"),mode},{QStringLiteral("gap"),gap}});
}

double ReaderController::zoomOffset(double offset, double anchor, double oldZoom, double newZoom) const {
    return lyra_reader_desktop_zoom_offset(offset, anchor, oldZoom, newZoom);
}
uint ReaderController::fitPercent(bool fitPage,double pageWidth,double pageHeight,double viewportWidth,double viewportHeight,double calibration) const {
    return lyra_reader_desktop_fit_percent(fitPage,pageWidth,pageHeight,viewportWidth,viewportHeight,calibration);
}
uint ReaderController::viewportFitPercent(uint currentPercent,double pageWidth,double pageHeight,double viewportWidth,double viewportHeight,double calibration) const {
    return lyra_reader_desktop_viewport_fit(uint(pageCount()),currentPercent,pageWidth,pageHeight,viewportWidth,viewportHeight,calibration);
}
bool ReaderController::configureFitPageSpacing(double pageHeight,double viewportHeight,double zoom,double preferredGap) {
    const auto spacing=lyra_reader_desktop_fit_page_spacing(pageHeight,viewportHeight,zoom,preferredGap);
    if(!std::isfinite(spacing.inset_pt) || !std::isfinite(spacing.gap_pt))return false;
    const QVariantMap next{{QStringLiteral("inset"),spacing.inset_pt},{QStringLiteral("gap"),spacing.gap_pt},
        {QStringLiteral("preferredGap"),preferredGap},{QStringLiteral("zoom"),zoom},
        {QStringLiteral("mode"),m_layoutConfiguration.value(QStringLiteral("mode"))}};
    if(next!=m_fitPresentation){m_fitPresentation=next;emit fitPresentationChanged();}
    return true;
}
void ReaderController::clearFitPageSpacing() {
    if(m_fitPresentation.isEmpty())return;
    m_fitPresentation.clear();emit fitPresentationChanged();
}
double ReaderController::clampScroll(double offset,double contentHeight,double viewportHeight) const {
    return lyra_reader_desktop_clamp_scroll(offset,contentHeight,viewportHeight);
}

QString ReaderController::rasterKey(int page, double scale,bool embedded,bool screenText) {
    return QString::number(page) + QLatin1Char(':') + QString::number(scale,'g',14)+(embedded?QStringLiteral(":annotations"):QString{})+(screenText?QStringLiteral(":screen-text"):QString{});
}

QImage ReaderController::cachedPage(int page,double scale,bool embedded,bool screenText) const {
    return RasterCache::get(m_cachePrefix+rasterKey(page,scale,embedded,screenText));
}
QImage ReaderController::cachedTile(const QString &key)const{return RasterCache::get(m_cachePrefix+key);}
QString ReaderController::backdropKey(int page)const{return m_cachePrefix+QStringLiteral("backdrop:")+QString::number(page);}
QImage ReaderController::cachedBackdrop(int page,bool embedded)const{return embedded ? RasterCache::get(thumbnailPreviewKey(page)) : RasterCache::backdrop(backdropKey(page));}
void ReaderController::enqueue(const Request &request) {
    if(RasterCache::contains(m_cachePrefix+request.key) || m_pending.contains(request.key) || m_failed.contains(request.key))return;
    while(m_requests.size()>=128){m_pending.remove(m_requests.last().key);m_manualDemand.remove(m_requests.last().key);m_requests.removeLast();}
    m_pending.insert(request.key);
    auto position=m_requests.begin();while(position!=m_requests.end() && position->priority>=request.priority)++position;
    m_requests.insert(position,request);
}
void ReaderController::requestPage(int page,double scale,bool embedded) {
    requestPageInternal(page,scale,embedded,true);
}
void ReaderController::requestPageForConsumer(quintptr consumer,int page,double scale,bool embedded,bool screenText) {
    if(!m_source || page<0 || page>=pageCount() || !std::isfinite(scale) || scale<=0 || scale>128){clearRasterDemand(consumer);return;}
    m_pageDemand.insert(consumer,rasterKey(page,scale,embedded,screenText));pruneTileRequests();
    requestPageInternal(page,scale,embedded,false,screenText);
}
void ReaderController::requestPageInternal(int page,double scale,bool embedded,bool manual,bool screenText) {
    if(!m_source || page<0 || page>=pageCount() || !std::isfinite(scale) || scale<=0 || scale>128)return;
    // Settled pages use the requested physical density. Tile LOD stays in the
    // shared planner; whole-page buckets would resample text a second time.
    const auto dimensions=m_pages.at(page).toMap();
    const QRectF region(0,0,dimensions.value(QStringLiteral("width")).toDouble(),dimensions.value(QStringLiteral("height")).toDouble());
    if(manual && !RasterCache::contains(m_cachePrefix+rasterKey(page,scale,embedded,screenText)))m_manualDemand.insert(rasterKey(page,scale,embedded,screenText));
    enqueue({page,scale,rasterKey(page,scale,embedded,screenText),embedded,false,region,embedded?0:2,screenText});startNextRaster();
}
void ReaderController::pruneTileRequests() {
    QSet<QString> wanted;for(const auto &keys:m_tileDemand)wanted.unite(keys);
    QSet<QString> pages=m_manualDemand;for(const auto &key:m_pageDemand)pages.insert(key);
    for(auto it=m_requests.begin();it!=m_requests.end();) {
        if(!(it->tile?wanted:pages).contains(it->key)){m_pending.remove(it->key);it=m_requests.erase(it);}else ++it;
    }
    for(const auto &active:m_activeRasters)if(!(active.tile?wanted:pages).contains(active.key))RasterJobs::cancel(active.ticket);
}
void ReaderController::clearTileDemand(quintptr consumer){m_tileDemand.remove(consumer);pruneTileRequests();}
void ReaderController::clearRasterDemand(quintptr consumer){m_pageDemand.remove(consumer);clearTileDemand(consumer);}
QList<TileSpec> ReaderController::requestTiles(quintptr consumer,int page,int level,const QRectF &visible,const QSet<QString> &retained) {
    LyraReaderTilePlanRequest density{};density.tier=level;return requestPlannedTiles(consumer,page,density,visible,retained).tiles;
}
TilePlanResult ReaderController::requestTilesForSurface(quintptr consumer,int page,double scale,qint64 bytes,const QRectF &visible,const QSet<QString> &retained,bool screenText) {
    if(bytes<0){clearTileDemand(consumer);setError(tr("The surface pixel budget is invalid."));return {};}
    LyraReaderTilePlanRequest density{};density.density_kind=2;density.required_scale=scale;density.resident_bytes=std::uint64_t(bytes);return requestPlannedTiles(consumer,page,density,visible,retained,screenText);
}
TilePlanResult ReaderController::requestPlannedTiles(quintptr consumer,int page,const LyraReaderTilePlanRequest &density,const QRectF &visible,const QSet<QString> &retained,bool screenText) {
    if(!m_source || page<0 || page>=pageCount() || visible.isEmpty() || !std::isfinite(visible.x()) || !std::isfinite(visible.y()) || !std::isfinite(visible.width()) || !std::isfinite(visible.height())){clearTileDemand(consumer);return {};}
    const auto dimensions=m_pages.at(page).toMap();
    auto request=density;request.page=std::uint32_t(page);request.width=dimensions.value("width").toDouble();request.height=dimensions.value("height").toDouble();request.visible={visible.x(),visible.y(),visible.width(),visible.height()};
    LyraReaderTilePlanBatch output{};LyraReaderBuffer error{};
    const auto release=qScopeGuard([&]{lyra_reader_desktop_tile_plan_free(output);});
    ++m_tilePlanBatches;
    if(!lyra_reader_desktop_plan_tiles(&request,1,&output,&error)) {
        const auto message=takeError(error);clearTileDemand(consumer);setError(message);return {};
    }
    lyra_reader_desktop_buffer_free(error);
    if(output.len!=1 || !output.plans){clearTileDemand(consumer);setError(tr("The tile planner returned an invalid batch."));return {};}
    const auto &plan=output.plans[0];const int level=plan.tier;const double scale=plan.scale;
    if(plan.page!=std::uint32_t(page) || level< -24 || level>28 || !std::isfinite(scale) || scale<=0 || plan.tile_count>96){clearTileDemand(consumer);setError(tr("The tile planner returned an invalid batch."));return {};}
    // Subpixel coverage is retained only at actual device density. Coarse budget
    // fallbacks and legacy explicit tiers stay gray; their pixels will be resampled.
    const bool exactScreenText=screenText && density.density_kind==2 && scale==density.required_scale;
    QList<TileSpec> result;result.reserve(qsizetype(plan.tile_count));
    const auto decode=[](const LyraReaderTileRect &r){return QRectF(r.x,r.y,r.width,r.height);};
    const auto finite=[](const QRectF &r){return std::isfinite(r.x()) && std::isfinite(r.y()) && std::isfinite(r.width()) && std::isfinite(r.height()) && r.width()>0 && r.height()>0;};
    for(std::size_t i=0;i<plan.tile_count;++i){const auto &t=plan.tiles[i];const auto target=decode(t.target),render=decode(t.render);
        if(t.column>2147483645u || t.row>2147483645u || !finite(target) || !finite(render)){clearTileDemand(consumer);setError(tr("The tile planner returned invalid tile geometry."));return {};}
        const int column=int(t.column),row=int(t.row);
        const auto key=density.density_kind==2
            ? QStringLiteral("tile-exact:%1:%2:%3:%4:%5:%6").arg(page).arg(level).arg(column).arg(row).arg(QString::number(scale,'g',17)).arg(exactScreenText?"lcd":"gray")
            : QStringLiteral("tile:%1:%2:%3:%4").arg(page).arg(level).arg(column).arg(row);
        result.append({key,page,level,column,row,scale,target,render,exactScreenText});
    }
    QSet<QString> wanted;for(const auto &tile:result)wanted.insert(tile.key);
    m_tileDemand.insert(consumer,wanted);pruneTileRequests();
    for(const auto &tile:result)if(!retained.contains(tile.key))enqueue({page,scale,tile.key,false,true,tile.render,1,tile.screenText});
    startNextRaster();return {result,true};
}

void ReaderController::startNextRaster() {
    if(m_rendering || m_requests.isEmpty() || !m_source)return;
    struct Task { Request request; RasterJobs::Handle ticket; bool annotated,retainBackdrop; };
    struct Completion { Request request; RasterResult result; };
    QList<Task> tasks;
    const auto first=m_requests.first();
    // A few same-page tiles can advance while the GUI waits for a scene frame.
    // Keep individual admission/cancellation and release PDFium's lock per crop;
    // whole-page and thumbnail work retain their single-request behavior.
    const int limit=first.tile?4:1;
    while(tasks.size()<limit && !m_requests.isEmpty()) {
        const auto request=m_requests.first();
        if(request.tile!=first.tile || request.page!=first.page || request.scale!=first.scale
            || request.screenText!=first.screenText || request.priority!=first.priority)break;
        auto ticket=RasterJobs::enqueue(request.embedded?RasterJobs::Work::Background:RasterJobs::Work::Interactive);
        if(!ticket)break;
        m_requests.removeFirst();
        tasks.append({request,ticket,request.embedded || m_snapshotMode,
            !request.tile && !request.embedded && !RasterCache::hasBackdrop(backdropKey(request.page))});
        m_activeRasters.append({request.key,request.tile,ticket});
    }
    if(tasks.isEmpty()) {
        if(!m_rasterRetryQueued){m_rasterRetryQueued=true;QTimer::singleShot(100,this,[this]{m_rasterRetryQueued=false;startNextRaster();});}
        return;
    }
    const auto generation=m_generation;const auto source=m_source;m_rendering=true;
    auto *watcher=new QFutureWatcher<QList<Completion>>(this);
    connect(watcher,&QFutureWatcher<QList<Completion>>::finished,this,[this,watcher,generation]{
        auto results=watcher->result();watcher->deleteLater();m_rendering=false;m_activeRasters.clear();QSet<int> readyPages;
        for(auto &completion:results) {
            const auto &request=completion.request;auto &result=completion.result;
            if(generation!=m_generation || result.cancelled){++m_discarded;if(generation==m_generation)m_pending.remove(request.key);}
            else if(result.pressure) {
                m_pending.remove(request.key);
                emit rasterPressure(request.page);
                QTimer::singleShot(100,this,[this,request,generation] {
                    if(generation!=m_generation)return;
                    bool wanted=!request.tile && (m_manualDemand.contains(request.key) || m_pageDemand.values().contains(request.key));
                    if(request.tile)for(const auto &keys:m_tileDemand)wanted=wanted || keys.contains(request.key);
                    if(wanted){enqueue(request);startNextRaster();}
                });
            }else {
                m_pending.remove(request.key);
                m_manualDemand.remove(request.key);
                if(result.image.isNull()){m_failed.insert(request.key);setError(result.error);emit rasterFailed(request.page);}
                else {
                    if(request.embedded && !request.tile && !request.screenText && !m_snapshotMode) {
                        RasterCache::remove(thumbnailPreviewKey(request.page));
                        RasterCache::put(m_cachePrefix+request.key,result.image.pixels,request.page,request.scale);
                    } else {
                        RasterCache::put(m_cachePrefix+request.key,result.image.pixels);
                    }
                    ++m_completed;
                    if(!result.backdrop.isNull())RasterCache::putBackdrop(backdropKey(request.page),result.backdrop);
                    if(request.tile)readyPages.insert(request.page);
                    else {qInfo().nospace()<<"lyra-reader-qt-raster: page="<<request.page<<" requested="<<request.scale<<" actual="<<result.actualScale<<" bytes="<<result.image.pixels.sizeInBytes()<<" ms="<<result.elapsedMs<<" global-cache-kib="<<RasterCache::costKiB();emit pageReady(request.page,request.scale);}
                }
            }
        }
        if(generation==m_generation)for(int page:readyPages)emit tileReady(page);
        emit statisticsChanged();startNextRaster();
    });
    watcher->setFuture(QtConcurrent::run(RasterJobs::pool(),[source,tasks]{
        const auto render=[source](const Task &task) {
            const auto &request=task.request;const auto &ticket=task.ticket;
            const bool annotated=task.annotated,retainBackdrop=task.retainBackdrop;
            RasterJobs::Run run(ticket);RasterResult result;QElapsedTimer timer;timer.start();
            if(ticket->cancelled.load()){result.cancelled=true;return result;}
            auto reservation=RenderBudget::reserve(RenderBudget::Kind::Resident,RenderBudget::maximumJobBytes);
            if(!reservation){result.pressure=true;return result;}
            const double width=request.region.width()*request.scale,height=request.region.height()*request.scale;
            const bool smallThumbnail=request.embedded && !request.tile && width<=512 && height<=1024;
            // Match the Mac thumbnail path: PDFium's minimum-width stroke is
            // integrated over a larger raster before reducing to display pixels.
            const double renderScale=smallThumbnail?qMin(128.0,request.scale*4):request.scale;
            auto image=source->crop(request.page,request.region,renderScale,annotated,false,&result.error,&result.actualScale,request.screenText);
            if(smallThumbnail && !image.isNull() && result.actualScale>request.scale) {
                const QSize target(qCeil(width),qCeil(height));
                auto reducedCharge=RenderBudget::reserve(RenderBudget::Kind::Resident,qint64(target.width())*target.height()*4);
                if(!reducedCharge){result.pressure=true;return result;}
                auto reduced=image.scaled(target,Qt::IgnoreAspectRatio,Qt::SmoothTransformation);
                if(reduced.isNull()){result.error=QStringLiteral("Could not reduce the page thumbnail.");return result;}
                result.image=ResidentImage::publish(std::move(reducedCharge),std::move(reduced));
                result.actualScale=request.scale;
            } else if(!image.isNull()) {
                result.image=ResidentImage::publish(std::move(reservation),std::move(image));
            }
            if(retainBackdrop && !result.image.isNull() && !ticket->cancelled.load()) {
                // No extra PDFium work or GUI-thread downsampling. Reserve before allocating the
                // bounded reduction; cache pressure may skip this optional history entry.
                if(result.image.pixels.width()<=512 && result.image.pixels.height()<=1024)result.backdrop=result.image;
                else if(auto charge=RenderBudget::reserve(RenderBudget::Kind::Resident,512LL*1024*4))
                    result.backdrop=ResidentImage::publish(std::move(charge),result.image.pixels.scaled(512,1024,Qt::KeepAspectRatio,Qt::SmoothTransformation));
            }
            if(ticket->cancelled.load()){result.image={};result.backdrop={};result.cancelled=true;}
            result.elapsedMs=timer.elapsed();return result;
        };
        QList<Completion> results;results.reserve(tasks.size());
        for(const auto &task:tasks)results.append({task.request,render(task)});
        return results;
    }));
}
