#include "ReadingPerformance.h"
#include "RasterCache.h"
#include "RasterJobs.h"
#include "RenderBudget.h"
#include <algorithm>
#include <chrono>
#include <mutex>

void FrameIntervals::record(qint64 timestampUs) {
    if (m_frames) m_intervals[(m_frames - 1) % capacity] = timestampUs - m_last;
    ++m_frames;
    m_last = timestampUs;
}

QVariantMap FrameIntervals::snapshot() const {
    const auto count = int(std::min<quint64>(capacity, m_frames ? m_frames - 1 : 0));
    QVariantMap values{{"frames", m_frames}, {"count", count}};
    if (!count) return values;
    auto sorted = m_intervals;
    std::sort(sorted.begin(), sorted.begin() + count);
    // Nearest rank, matching the reading panel on macOS.
    values.insert("lastMs", m_intervals[(m_frames - 2) % capacity] / 1000.0);
    values.insert("p50Ms", sorted[(count * 50 - 1) / 100] / 1000.0);
    values.insert("p95Ms", sorted[(count * 95 - 1) / 100] / 1000.0);
    return values;
}

struct ReadingPerformance::Samples {
    std::mutex mutex;
    FrameIntervals intervals;
};

ReadingPerformance::ReadingPerformance(QObject *parent) : QObject(parent) {
    m_timer.setInterval(250);
    connect(&m_timer, &QTimer::timeout, this, &ReadingPerformance::sample);
}

ReadingPerformance::~ReadingPerformance() { stop(); }

void ReadingPerformance::stop() {
    m_timer.stop();
    disconnect(m_frames);
    disconnect(m_destruction);
    m_samples.reset();
    m_window.clear();
    m_snapshot.clear();
}

void ReadingPerformance::setWindow(QQuickWindow *window) {
    if (window == m_window && (window || !m_samples)) return;
    stop();
    if (window) {
        m_window = window;
        m_samples = std::make_shared<Samples>();
        // May run on the scene thread, even while the GUI is retiring a pane.
        // Only capture this observation period's independently owned ring.
        m_frames = connect(window, &QQuickWindow::frameSwapped, window, [samples = m_samples] {
            const auto time = std::chrono::steady_clock::now().time_since_epoch();
            std::lock_guard lock(samples->mutex);
            samples->intervals.record(std::chrono::duration_cast<std::chrono::microseconds>(time).count());
        }, Qt::DirectConnection);
        m_destruction = connect(window, &QObject::destroyed, this, [this] { setWindow(nullptr); });
        m_timer.start();
    }
    emit windowChanged();
    sample();
}

void ReadingPerformance::sample() {
    if (!m_samples) {
        emit snapshotChanged();
        return;
    }
    FrameIntervals frames;
    {
        std::lock_guard lock(m_samples->mutex);
        frames = m_samples->intervals;
    }
    auto values = frames.snapshot();
    const auto work = RasterJobs::liveCounts();
    values.insert("running", work.running);
    values.insert("queued", work.queued);
    values.insert("completed", work.completed);
    values.insert("cancelled", work.cancelled);
    if (work.lastWorker) {
        const auto &last = *work.lastWorker;
        values.insert("waitMs", (last.startedAt - last.queuedAt) / 1000.0);
        values.insert("workMs", (last.finishedAt - last.startedAt) / 1000.0);
    }
    values.insert("cacheKiB", RasterCache::costKiB());
    values.insert("budgetMiB", RasterCache::budgetMiB());
    values.insert("backdropKiB", RasterCache::backdropCostKiB());
    values.insert("backdropLimitKiB", RasterCache::maximumBackdropKiB);
    values.insert("payload", RenderBudget::statistics());
    if (values == m_snapshot) return;
    m_snapshot = std::move(values);
    emit snapshotChanged();
}
