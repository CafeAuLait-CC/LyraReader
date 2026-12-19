#pragma once

#include <QObject>
#include <QPointer>
#include <QQuickWindow>
#include <QTimer>
#include <QVariantMap>
#include <array>
#include <memory>

// A bounded history of Qt scene queue intervals, in microseconds. A single
// frame provides an origin, not a zero interval. Keep idle gaps in the sample.
class FrameIntervals {
public:
    static constexpr int capacity = 120;
    void record(qint64 timestampUs);
    QVariantMap snapshot() const;
private:
    std::array<qint64, capacity> m_intervals{};
    quint64 m_frames = 0;
    qint64 m_last = 0;
};

// Created only by the drawer. Never starts the trace recorder or requests
// repaints, page data or raster jobs.
class ReadingPerformance : public QObject {
    Q_OBJECT
    Q_PROPERTY(QQuickWindow *window READ window WRITE setWindow NOTIFY windowChanged)
    Q_PROPERTY(QVariantMap snapshot READ snapshot NOTIFY snapshotChanged)
public:
    explicit ReadingPerformance(QObject *parent = nullptr);
    ~ReadingPerformance() override;
    QQuickWindow *window() const { return m_window; }
    void setWindow(QQuickWindow *window);
    QVariantMap snapshot() const { return m_snapshot; }
signals:
    void windowChanged();
    void snapshotChanged();
private:
    struct Samples;
    void sample();
    void stop();
    QPointer<QQuickWindow> m_window;
    QMetaObject::Connection m_frames, m_destruction;
    std::shared_ptr<Samples> m_samples;
    QVariantMap m_snapshot;
    QTimer m_timer;
};
