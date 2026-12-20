#pragma once

/* What the Performance dock shows, sampled once a second, with the last two
 * minutes of it for the graphs: CPU, GPU and memory use, the engine's rate and
 * frame times, frames missed (rendering) and skipped (encoding), and how long
 * the recording disk lasts. */

#include <QObject>
#include <QTimer>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <atomic>
#include <cstdint>
#include <thread>

class PerformanceMonitor : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    /* cpu, gpu (percent; gpu -1 until known), memoryMb, memoryPercent,
     * diskFreeGb, diskPath, fullSeconds (-1: unknown), fullEstimated, fps,
     * gpuMs, cpuMs, missed, missedPercent, skipped, skippedPercent, dropped,
     * encodeSkipped (by encode letter) */
    Q_PROPERTY(QVariantMap values READ values NOTIFY sampled)
    /* The same names, a list each, oldest first; missed and skipped are the
     * frames of each second. */
    Q_PROPERTY(QVariantMap history READ history NOTIFY sampled)

public:
    static constexpr int kSamples = 120;

    explicit PerformanceMonitor(QObject *parent = nullptr);

    QVariantMap values() const { return m_values; }
    QVariantMap history() const { return m_history; }
    /* The frame counts and the graphs start again from now. */
    Q_INVOKABLE void reset();

signals:
    void sampled();

private:
    void sample();
    void sampleDisk();
    /* A count since the last reset; one that started again counts from zero. */
    std::uint64_t since(const QString &key, std::uint64_t count);
    void add(const QString &key, double value);

    QVariantMap m_values, m_history;
    QTimer m_timer;
    std::uint64_t m_cpuTime = 0, m_wallTime = 0;
    std::uint64_t m_lastMissed = 0, m_lastSkipped = 0;
    std::map<QString, std::uint64_t> m_counts, m_bases; /* as read; at the reset */
    std::atomic<double> m_gpu{-1.0};
    std::jthread m_gpuThread; /* last: stops before the rest goes */
};
