#include "ReadingTargets.h"
#include <QFutureWatcher>
#include <QScopeGuard>
#include <QThreadPool>
#include <QtConcurrentRun>
#include <algorithm>
#include <cmath>

namespace {
constexpr qsizetype MaximumTargets=4096;
constexpr int MaximumQueuedPages=16;
std::atomic_int queuedPages{0};
QThreadPool *targetPool() {
    static QThreadPool pool;
    static const bool configured=[] {pool.setMaxThreadCount(1);pool.setThreadPriority(QThread::LowPriority);return true;}();
    Q_UNUSED(configured);
    return &pool;
}
struct Targets {QVector<QRectF> rects;QHash<int, QString> links;QString error;};
bool finiteRect(const QRectF &r) {
    return std::isfinite(r.x()) && std::isfinite(r.y()) && std::isfinite(r.width()) && std::isfinite(r.height())
        && std::isfinite(r.right()) && std::isfinite(r.bottom()) && r.width()>0 && r.height()>0;
}
Targets readTargets(const std::shared_ptr<NativeRasterSource> &source,int page,int pages,
                    const QRectF &bounds,const NativeRasterSource::Cancellation &cancelled) {
    Targets out;
    const auto targets=source->query({{"op","page_targets"},{"page",page}},&out.error,cancelled).toMap();
    if(!out.error.isEmpty() || cancelled->load())return out;
    const auto links=targets.value("links").toList(),citations=targets.value("citations").toList(),mentions=targets.value("mentions").toList();
    if(links.size()>MaximumTargets || citations.size()>MaximumTargets-links.size()
            || mentions.size()>MaximumTargets-links.size()-citations.size()) {
        out.error=QStringLiteral("The page exceeds the cursor hint geometry limit.");return out;
    }
    const auto append=[&](const QVariantMap &value) {
        const QRectF r(value.value("x_pt").toDouble(),value.value("y_pt").toDouble(),
                       value.value("width_pt").toDouble(),value.value("height_pt").toDouble());
        if(finiteRect(r)){const auto clipped=r.intersected(bounds);if(!clipped.isEmpty())out.rects.append(clipped);}
    };
    for(const auto &value:links) {
        const auto link=value.toMap();const QUrl uri(link.value("uri").toString());const auto scheme=uri.scheme().toLower();
        bool validPage=false;const double destination=link.value("page").toDouble(&validPage);
        const bool external=uri.isValid() && (scheme=="https" || scheme=="http" || scheme=="mailto");
        const bool supported=external
            || (!link.value("page").isNull() && validPage && std::isfinite(destination)
                && destination==std::floor(destination) && destination>=0 && destination<pages);
        if (supported) {
            const int index=out.rects.size();
            append(link);
            if (index<out.rects.size())
                out.links.insert(index,external ? link.value("uri").toString() : QString{});
        }
    }
    for(const auto &value:citations)append(value.toMap());
    if(!mentions.isEmpty()) {
        const auto figures=source->query({{"op","figures"}},&out.error,cancelled).toList();
        if(!out.error.isEmpty() || cancelled->load()){out.rects.clear();return out;}
        if(figures.size()>MaximumTargets){out.rects.clear();out.error=QStringLiteral("The figure index exceeds the cursor hint geometry limit.");return out;}
        QSet<QPair<QString,QString>> keys;
        for(const auto &value:figures){const auto figure=value.toMap();keys.insert({figure.value("kind").toString(),figure.value("label").toString()});}
        for(const auto &value:mentions) {
            const auto mention=value.toMap();
            if(keys.contains({mention.value("kind").toString(),mention.value("label").toString()}))append(mention);
        }
    }
    return out;
}
}

ReadingTargets::ReadingTargets(QObject *parent):QObject(parent) {
    m_retry.setSingleShot(true);m_retry.setInterval(50);
    connect(&m_retry,&QTimer::timeout,this,&ReadingTargets::launch);
}
ReadingTargets::~ReadingTargets(){if(m_cancelled)m_cancelled->store(true);}
void ReadingTargets::setReader(ReaderController *reader) {
    if(m_reader==reader)return;
    for(const auto &connection:m_connections)disconnect(connection);
    m_connections.clear();m_reader=reader;
    if(reader) {
        m_connections.append(connect(reader,&ReaderController::documentChanged,this,&ReadingTargets::sync));
        m_connections.append(connect(reader,&ReaderController::loadingChanged,this,&ReadingTargets::sync));
        m_connections.append(connect(reader,&QObject::destroyed,this,&ReadingTargets::sync));
    }
    sync();
}
void ReadingTargets::setPage(int page){if(m_page!=page){m_page=page;sync();}}
void ReadingTargets::setActive(bool active){if(m_active!=active){m_active=active;sync();}}
void ReadingTargets::invalidate() {
    m_retry.stop();if(m_cancelled)m_cancelled->store(true);
    m_cancelled.reset();m_source.reset();m_rects.clear();m_links.clear();m_error.clear();m_busy=false;++m_revision;
}
void ReadingTargets::sync() {
    const bool valid=m_active && m_reader && !m_reader->loading() && m_page>=0 && m_page<m_reader->pageCount();
    const auto source=valid?m_reader->renderSource():std::shared_ptr<NativeRasterSource>{};
    const auto generation=m_reader?m_reader->documentGeneration():0;
    if(source==m_source && generation==m_generation && m_preparedPage==m_page){emit changed();return;}
    invalidate();m_generation=generation;m_preparedPage=m_page;m_source=source;
    if(source) {
        const auto size=m_reader->pages().at(m_page).toMap();m_bounds=QRectF(0,0,size.value("width").toDouble(),size.value("height").toDouble());
        if(finiteRect(m_bounds)){m_cancelled=std::make_shared<std::atomic_bool>(false);m_busy=true;}
        else m_error=QStringLiteral("The page has no valid cursor hint bounds.");
    }
    const auto revision=m_revision;
    // Let this turn finish admitting the visible page's raster work before the
    // optional index query observes foreground demand on its worker.
    QPointer<ReadingTargets> alive(this);emit changed();if(alive && revision==m_revision && m_busy)m_retry.start(0);
}
void ReadingTargets::launch() {
    if(!m_busy || !m_source || !m_cancelled || m_cancelled->load() || !m_reader)return;
    int count=queuedPages.load();
    while(count<MaximumQueuedPages && !queuedPages.compare_exchange_weak(count,count+1)){}
    if(count>=MaximumQueuedPages){m_retry.start(50);return;}
    const auto source=m_source;const auto cancelled=m_cancelled;const auto generation=m_generation;
    const int page=m_page,pages=m_reader->pageCount();const auto bounds=m_bounds;++m_requests;
    auto *watcher=new QFutureWatcher<Targets>(this);
    connect(watcher,&QFutureWatcher<Targets>::finished,this,[this,watcher,source,cancelled,generation,page] {
        const auto result=watcher->result();watcher->deleteLater();
        if(cancelled->load() || source!=m_source || generation!=m_generation || page!=m_page)return;
        m_busy=false;++m_completed;m_rects=result.rects;m_links=result.links;m_error=result.error;++m_revision;
        if(!m_error.isEmpty())qWarning()<<"lyra-reader-cursor: optional page hints unavailable:"<<m_error;
        emit changed();
    });
    watcher->setFuture(QtConcurrent::run(targetPool(),[source,cancelled,page,pages,bounds] {
        const auto release=qScopeGuard([] {--queuedPages;});
        if(cancelled->load())return Targets{};
        return readTargets(source,page,pages,bounds,cancelled);
    }));
}
bool ReadingTargets::contains(double x,double y)const {
    if(!m_active || !std::isfinite(x) || !std::isfinite(y))return false;
    return std::any_of(m_rects.cbegin(),m_rects.cend(),[&](const QRectF &r){return r.contains(QPointF(x,y));});
}
QVariantMap ReadingTargets::linkAt(double x, double y) const {
    if (!m_active || !m_error.isEmpty() || !std::isfinite(x) || !std::isfinite(y)) return {};
    for (int i=0; i<m_rects.size(); ++i) {
        if (m_rects.at(i).contains(QPointF(x,y)) && m_links.contains(i))
            return {{"uri",m_links.value(i)}};
    }
    return {};
}
QVariantMap ReadingTargets::statistics()const {
    return {{"requests",m_requests},{"completed",m_completed},{"targets",m_rects.size()},
        {"queuedPages",queuedPages.load()},{"queueLimit",MaximumQueuedPages},{"targetLimit",MaximumTargets}};
}
