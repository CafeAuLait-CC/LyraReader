#include "ReaderController.h"
#include "NativeRaster.h"
#include <QFutureWatcher>
#include <QtConcurrentRun>
#include <cmath>
#include <QDebug>

namespace {
struct SelectionResult { QVariantMap frame; QString error; };
SelectionResult prepareSelection(const std::shared_ptr<NativeRasterSource> &source,
        const QVariantMap &request,const std::shared_ptr<std::atomic_bool> &cancelled) {
    SelectionResult result;
    auto query=[&](const QVariantMap &input){return source->query(input,&result.error,cancelled).toMap();};
    if(cancelled->load())return result;
    result.frame=query(request);
    auto missing=result.frame.value(QStringLiteral("selection")).toMap().value(QStringLiteral("missing_pages")).toList();
    // The shared builder validates both endpoints and the maximum span before returning
    // missing pages. Each retry prepares one named page; cancellation wins between pages.
    const auto attempts=missing.size();
    for(qsizetype step=0;result.error.isEmpty() && !cancelled->load() && !missing.isEmpty() && step<attempts;++step) {
        query({{QStringLiteral("op"),QStringLiteral("text")},{QStringLiteral("page"),missing.first()}});
        if(!result.error.isEmpty() || cancelled->load())break;
        result.frame=query(request);
        missing=result.frame.value(QStringLiteral("selection")).toMap().value(QStringLiteral("missing_pages")).toList();
    }
    if(result.error.isEmpty() && !cancelled->load() && !missing.isEmpty())
        result.error=QObject::tr("The selected pages could not remain prepared. Select a smaller passage and try again.");
    return result;
}
}

void ReaderController::initDocumentSelection() {
    connect(this,&ReaderController::documentReset,this,&ReaderController::clearDocumentSelection);
}
void ReaderController::clearDocumentSelection() {
    ++m_selectionSequence;m_selectionWanted.clear();m_selectionState.clear();
    if(m_selectionCancellation)m_selectionCancellation->store(true);
    emit documentSelectionChanged();
}
quint64 ReaderController::requestDocumentSelection(int anchorPage,int anchorIndex,int endPage,int endIndex) {
    const QVariantMap input{{QStringLiteral("op"),QStringLiteral("document_selection")},
        {QStringLiteral("anchor_page"),anchorPage},{QStringLiteral("anchor_index"),anchorIndex},
        {QStringLiteral("end_page"),endPage},{QStringLiteral("end_index"),endIndex},
        {QStringLiteral("include_text"),true}};
    if(input==m_selectionWanted)return m_selectionSequence;
    if(m_selectionCancellation)m_selectionCancellation->store(true);
    m_selectionWanted=input;++m_selectionSequence;
    m_selectionState={{QStringLiteral("pending"),true},{QStringLiteral("request"),input}};
    QPointer<ReaderController> alive(this);emit documentSelectionChanged();
    if(alive && !m_selectionRunning)startDocumentSelection();
    return alive ? m_selectionSequence : 0;
}
void ReaderController::startDocumentSelection() {
    const auto source=m_source;const auto generation=m_generation,sequence=m_selectionSequence;
    const auto request=m_selectionWanted;
    if(!source || request.isEmpty())return;
    m_selectionRunning=true;
    const auto cancelled=std::make_shared<std::atomic_bool>(false);m_selectionCancellation=cancelled;
    auto *watcher=new QFutureWatcher<SelectionResult>(this);
    connect(watcher,&QFutureWatcher<SelectionResult>::finished,this,[this,watcher,source,generation,sequence,request,cancelled]{
        const auto result=watcher->result();watcher->deleteLater();
        // The source is an immutable revision lease. Never publish into a reopened tab,
        // a newer drag, or a cancelled selection, even when native work already finished.
        m_selectionRunning=false;
        if(source==m_source && generation==m_generation && sequence==m_selectionSequence && !cancelled->load()) {
            m_selectionState=result.frame;
            m_selectionState.insert(QStringLiteral("request"),request);
            m_selectionState.insert(QStringLiteral("pending"),false);
            m_selectionState.insert(QStringLiteral("error"),result.error);
            QPointer<ReaderController> alive(this);emit documentSelectionChanged();if(!alive)return;
            if(result.error.isEmpty())prepareSelectionMargins();
        }
        if(!m_selectionRunning && !m_selectionWanted.isEmpty() && (source!=m_source || generation!=m_generation || sequence!=m_selectionSequence))startDocumentSelection();
    });
    watcher->setFuture(QtConcurrent::run([source,request,cancelled]{return prepareSelection(source,request,cancelled);}));
}
QVariantMap ReaderController::selectionHit(int page,double x,double y,bool extending,bool word) const {
    if(!m_source || page<0 || page>=pageCount() || !std::isfinite(x) || !std::isfinite(y))return {{QStringLiteral("ready"),false}};
    QString error;
    const auto result=m_source->query({{QStringLiteral("op"),QStringLiteral("selection_hit")},
        {QStringLiteral("page"),page},{QStringLiteral("x"),x},{QStringLiteral("y"),y},
        {QStringLiteral("extending"),extending},{QStringLiteral("word"),word}},&error).toMap();
    return error.isEmpty() ? result : QVariantMap{{QStringLiteral("error"),error}};
}

void ReaderController::prepareSelectionMargins() {
    const auto source=m_source;const auto generation=m_generation;
    if(!source || m_selectionWanted.isEmpty() || m_selectionMarginsRunning || m_selectionMarginSource.lock()==source
        || m_selectionWanted.value(QStringLiteral("anchor_page"))==m_selectionWanted.value(QStringLiteral("end_page")))return;
    m_selectionMarginsRunning=true;
    auto *watcher=new QFutureWatcher<SelectionResult>(this);
    connect(watcher,&QFutureWatcher<SelectionResult>::finished,this,[this,watcher,source,generation]{
        const auto result=watcher->result();watcher->deleteLater();m_selectionMarginsRunning=false;
        if(source!=m_source || generation!=m_generation){prepareSelectionMargins();return;}
        m_selectionMarginSource=source;
        if(!result.error.isEmpty()) {
            // Optional repeated-margin evidence may fail; the shared page-local model
            // remains valid and the already published selection is kept intact.
            qWarning().noquote()<<"Selection margin scan unavailable:"<<result.error;return;
        }
        if(m_selectionWanted.isEmpty())return;
        ++m_selectionSequence;
        if(m_selectionCancellation)m_selectionCancellation->store(true);
        if(!m_selectionRunning)startDocumentSelection();
    });
    watcher->setFuture(QtConcurrent::run([source]{
        SelectionResult result;
        result.frame=source->query({{QStringLiteral("op"),QStringLiteral("selection_margin_summary")}},&result.error).toMap();
        if(result.error.isEmpty() && result.frame.value(QStringLiteral("evidence"))==QStringLiteral("unprepared"))
            result.frame=source->query({{QStringLiteral("op"),QStringLiteral("selection_margins")}},&result.error).toMap();
        return result;
    }));
}
