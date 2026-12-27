#pragma once

/* What the Performance stats dock shows, sampled once a second, with the last
 * two minutes of it for the graphs (five for the network): CPU, GPU and memory
 * use, the program's and the computer's, the engine's rate and frame times,
 * frames missed (rendering) and skipped (encoding), how long the recording
 * disk lasts, and how each stream output sends.
 *
 * The graphs' samples stay here, in C++: a SparklineGraph reads its series by
 * name, so nothing but the current values crosses into QML each second. */

#include <QElapsedTimer>
#include <QObject>
#include <QTimer>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <dxgi1_4.h>
#include <wrl/client.h>

#include <cstdint>
#include <deque>
#include <map>
#include <vector>

class PerformanceMonitor : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    /* cpu, gpu (percent; gpu -1 until known), memoryMb, memoryPercent,
     * diskFreeGb, diskPath, fullSeconds (-1: unknown), fullEstimated, fps,
     * gpuMs (the engine's and the Graphics renderer's), gpuGraphicsMs (the
     * latter alone), cpuMs, missed, missedPercent, skipped, skippedPercent, dropped,
     * encodeSkipped (by encode letter); systemCpu, systemMemoryPercent,
     * systemMemoryFreeMb, vramMb, vramBudgetMb, vramTotalMb (-1: unknown),
     * uploadKbps, downloadKbps (all the computer's network adapters, -1
     * until known), uptimeSeconds, streamKbps (the stream outputs added up);
     * levels (by series: 0 normal, 1 a warning, 2 over the limit; of missed,
     * skipped and streamKbps the worst of the last 5 seconds).
     * cpu, memoryMb, memoryPercent and vramMb are the program's together
     * with its Graphics renderer's. */
    Q_PROPERTY(QVariantMap values READ values NOTIFY sampled)
    /* The stream outputs that are on or were since the reset: [{id, name,
     * state, kbps, targetKbps (0: unknown), avgKbps, peakKbps, dropped,
     * droppedPercent, reconnects}]. */
    Q_PROPERTY(QVariantList streams READ streams NOTIFY sampled)
    Q_PROPERTY(int networkSamples READ networkSamples CONSTANT)

public:
    static constexpr int kSamples = 120;
    static constexpr int kNetworkSamples = 300;

    explicit PerformanceMonitor(QObject *parent = nullptr);

    QVariantMap values() const { return m_values; }
    QVariantList streams() const { return m_streams; }
    int networkSamples() const { return kNetworkSamples; }
    /* The frame counts and the graphs start again from now. */
    Q_INVOKABLE void reset();

    /* A graph's samples, oldest first: cpu, gpu, memoryMb, vramMb,
     * systemCpu, systemMemoryPercent, fps, gpuMs, cpuMs, missed and skipped
     * (each second's), streamKbps, upload; empty when unknown. */
    const std::deque<double> &series(const QString &key) const;
    /* The level each of those samples had when it was taken, as in `levels`
     * above; as many as the samples. */
    const std::deque<double> &sampleLevels(const QString &key) const;
    /* What the network graph's tool tip says `ago` seconds back: each
     * stream's rate, frames dropped and whether it reconnected, then the
     * computer's upload. */
    Q_INVOKABLE QString describeNetwork(int ago) const;

signals:
    void sampled();

private:
    /* One stream output since the reset. */
    struct Stream {
        std::deque<double> kbps, dropped, reconnects;
        std::uint64_t lastDropped = 0, droppedTotal = 0, framesTotal = 0;
        std::uint32_t lastReconnects = 0, reconnectsTotal = 0;
        double sumKbps = 0, peakKbps = 0, kbpsNow = 0, target = 0;
        int liveSamples = 0;
        bool seen = false; /* on at least once */
        QString name, state;
    };

    void sample();
    void sampleGpu();
    void sampleDisk(const QVariantList &outputs, const QVariantMap &status, bool recording);
    void sampleSystem();
    void sampleRenderer();
    void sampleNetwork(const QVariantList &outputs, const QVariantMap &status);
    /* A count since the last reset; one that started again counts from zero. */
    std::uint64_t since(const QString &key, std::uint64_t count);
    void add(const QString &key, double value, int level = 0, int capacity = kSamples);
    static void push(std::deque<double> &list, double value, int capacity);
    /* The worst level of the last `seconds` samples. */
    int recentLevel(const QString &key, int seconds = 5) const;

    QVariantMap m_values;
    QVariantList m_streams;
    std::map<QString, std::deque<double>> m_series, m_levels;
    std::map<QString, Stream> m_streamTracks;
    QTimer m_timer;
    std::uint64_t m_cpuTime = 0, m_wallTime = 0;
    std::uint64_t m_lastMissed = 0, m_lastSkipped = 0;
    std::map<QString, std::uint64_t> m_counts, m_bases; /* as read; at the reset */
    std::uint64_t m_systemIdle = 0, m_systemBusy = 0;
    std::uint64_t m_netOut = 0, m_netIn = 0;
    QElapsedTimer m_netClock;
    /* The GPU's engines: their running times (100 ns) at the last sample. */
    LUID m_luid{};
    bool m_hasGpu = false;
    std::vector<std::int64_t> m_gpuRunning;
    QElapsedTimer m_gpuClock;
    double m_gpu = -1;
    Microsoft::WRL::ComPtr<IDXGIAdapter3> m_adapter;
    double m_vramTotalMb = -1;
    /* The Graphics renderer at the last sample. */
    unsigned long m_rendererId = 0;
    std::uint64_t m_rendererCpuTime = 0;
    QElapsedTimer m_rendererClock;
    double m_rendererCpu = 0, m_rendererMemoryMb = 0, m_rendererVramMb = 0; /* 0 while it does not run */
};
