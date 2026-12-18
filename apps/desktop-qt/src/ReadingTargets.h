#pragma once
#include "ReaderController.h"
#include "NativeRaster.h"
#include <QPointer>
#include <QRectF>
#include <QTimer>

// One live page delegate's optional cursor hints. Geometry comes from the shared
// Rust queries; pointer motion reads only these bounded, page-space rectangles.
class ReadingTargets : public QObject {
    Q_OBJECT
    Q_PROPERTY(ReaderController *reader READ reader WRITE setReader NOTIFY changed)
    Q_PROPERTY(int page READ page WRITE setPage NOTIFY changed)
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY changed)
    Q_PROPERTY(qulonglong revision READ revision NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(int targetCount READ targetCount NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
public:
    explicit ReadingTargets(QObject *parent=nullptr);
    ~ReadingTargets() override;
    ReaderController *reader()const{return m_reader;}
    void setReader(ReaderController *reader);
    int page()const{return m_page;}
    void setPage(int page);
    bool active()const{return m_active;}
    void setActive(bool active);
    qulonglong revision()const{return m_revision;}
    bool busy()const{return m_busy;}
    int targetCount()const{return m_rects.size();}
    QString error()const{return m_error;}
    Q_INVOKABLE bool contains(double x,double y)const;
    Q_INVOKABLE QVariantMap linkAt(double x, double y) const;
    Q_INVOKABLE QVariantMap statistics()const;
signals:
    void changed();
private:
    void sync();
    void invalidate();
    void launch();
    QPointer<ReaderController> m_reader;
    QList<QMetaObject::Connection> m_connections;
    std::shared_ptr<NativeRasterSource> m_source;
    NativeRasterSource::Cancellation m_cancelled;
    QVector<QRectF> m_rects;
    QHash<int, QString> m_links;
    QRectF m_bounds;
    QTimer m_retry;
    QString m_error;
    int m_page=-1,m_preparedPage=-1;
    qulonglong m_generation=0,m_revision=0,m_requests=0,m_completed=0;
    bool m_active=false,m_busy=false;
};
