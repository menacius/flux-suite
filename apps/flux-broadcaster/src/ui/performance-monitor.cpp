#include "performance-monitor.h"

#include "app-settings.h"
#include "engine-controller.h"
#include "output-controller.h"

#include <QDir>
#include <QStorageInfo>

#include <winsock2.h>
#include <windows.h>
#include <winternl.h>
#include <d3dkmthk.h>
#include <ws2ipdef.h>
#include <iphlpapi.h>
#include <netioapi.h>
#include <psapi.h>

#include <algorithm>
#include <cmath>
#include <set>

namespace {

std::uint64_t ticks(const FILETIME &time)
{
    return (std::uint64_t(time.dwHighDateTime) << 32) | time.dwLowDateTime;
}

/* How many engines (nodes) a GPU has; 0 when its statistics cannot be read. */
ULONG gpu_nodes(LUID luid)
{
    D3DKMT_QUERYSTATISTICS query{};
    query.Type = D3DKMT_QUERYSTATISTICS_ADAPTER;
    query.AdapterLuid = luid;
    return D3DKMTQueryStatistics(&query) >= 0 ? query.QueryResult.AdapterInformation.NodeCount : 0;
}

/* The time an engine of the GPU has run, all programs together, in 100 ns;
 * -1 when it cannot be read. */
std::int64_t gpu_running(LUID luid, ULONG node)
{
    D3DKMT_QUERYSTATISTICS query{};
    query.Type = D3DKMT_QUERYSTATISTICS_NODE;
    query.AdapterLuid = luid;
    query.QueryNode.NodeId = node;
    if (D3DKMTQueryStatistics(&query) < 0)
        return -1;
    return query.QueryResult.NodeInformation.GlobalInformation.RunningTime.QuadPart;
}

const std::deque<double> kNoSamples;

/* 0 below `warning`, 1 above it, 2 above `limit`. */
int level_above(double value, double warning, double limit)
{
    return value > limit ? 2 : value > warning ? 1 : 0;
}

QString rate_text(double kbps)
{
    if (kbps < 0)
        return QStringLiteral("—");
    return kbps >= 1000 ? QObject::tr("%1 Mb/s").arg(kbps / 1000, 0, 'f', kbps >= 10000 ? 1 : 2)
                        : QObject::tr("%1 kb/s").arg(qRound(kbps));
}

} // namespace

PerformanceMonitor::PerformanceMonitor(QObject *parent) : QObject(parent)
{
    if (auto *engine = EngineController::engine()) {
        m_luid = engine->context().adapterLuid();
        m_gpuRunning.assign(gpu_nodes(m_luid), 0);
        m_hasGpu = !m_gpuRunning.empty();
        if (IDXGIAdapter1 *adapter = engine->context().adapter()) {
            adapter->QueryInterface(IID_PPV_ARGS(&m_adapter));
            DXGI_ADAPTER_DESC1 desc{};
            if (SUCCEEDED(adapter->GetDesc1(&desc)) && desc.DedicatedVideoMemory > 0)
                m_vramTotalMb = double(desc.DedicatedVideoMemory) / (1024.0 * 1024.0);
        }
    }
    m_timer.setInterval(1000);
    connect(&m_timer, &QTimer::timeout, this, &PerformanceMonitor::sample);
    m_timer.start();
    sample();
}

void PerformanceMonitor::push(std::deque<double> &list, double value, int capacity)
{
    list.push_back(value);
    while (int(list.size()) > capacity)
        list.pop_front();
}

void PerformanceMonitor::add(const QString &key, double value, int level, int capacity)
{
    push(m_series[key], value, capacity);
    push(m_levels[key], level, capacity);
}

const std::deque<double> &PerformanceMonitor::series(const QString &key) const
{
    const auto it = m_series.find(key);
    return it != m_series.end() ? it->second : kNoSamples;
}

const std::deque<double> &PerformanceMonitor::sampleLevels(const QString &key) const
{
    const auto it = m_levels.find(key);
    return it != m_levels.end() ? it->second : kNoSamples;
}

int PerformanceMonitor::recentLevel(const QString &key, int seconds) const
{
    const std::deque<double> &list = sampleLevels(key);
    double worst = 0;
    for (std::size_t i = list.size() - std::min(list.size(), std::size_t(seconds)); i < list.size(); ++i)
        worst = std::max(worst, list[i]);
    return int(worst);
}

std::uint64_t PerformanceMonitor::since(const QString &key, std::uint64_t count)
{
    m_counts[key] = count;
    std::uint64_t &base = m_bases[key];
    if (count < base)
        base = 0;
    return count - base;
}

void PerformanceMonitor::reset()
{
    m_bases = m_counts;
    m_series.clear();
    m_levels.clear();
    m_streamTracks.clear();
    m_lastMissed = m_lastSkipped = 0;
    sample();
}

void PerformanceMonitor::sample()
{
    /* CPU: the program's share of all the cores since the last sample. */
    FILETIME created, exited, kernel, user, now;
    GetSystemTimeAsFileTime(&now);
    double cpu = 0, uptime = -1;
    if (GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) {
        const std::uint64_t used = ticks(kernel) + ticks(user), wall = ticks(now);
        SYSTEM_INFO system{};
        GetSystemInfo(&system);
        if (m_wallTime && wall > m_wallTime)
            cpu = 100.0 * double(used - m_cpuTime) / double(wall - m_wallTime) /
                  double(std::max<DWORD>(1, system.dwNumberOfProcessors));
        m_cpuTime = used;
        m_wallTime = wall;
        if (wall > ticks(created))
            uptime = double(wall - ticks(created)) / 1e7;
    }
    m_values[QStringLiteral("uptimeSeconds")] = uptime;
    sampleRenderer();
    cpu = std::min(100.0, cpu + m_rendererCpu);
    PROCESS_MEMORY_COUNTERS memory{};
    GetProcessMemoryInfo(GetCurrentProcess(), &memory, sizeof memory);
    const double memoryMb = double(memory.WorkingSetSize) / (1024.0 * 1024.0) + m_rendererMemoryMb;
    MEMORYSTATUSEX total{};
    total.dwLength = sizeof total;
    GlobalMemoryStatusEx(&total);
    sampleGpu();
    m_values[QStringLiteral("cpu")] = cpu;
    m_values[QStringLiteral("gpu")] = m_gpu;
    m_values[QStringLiteral("memoryMb")] = memoryMb;
    m_values[QStringLiteral("memoryPercent")] =
        total.ullTotalPhys ? 100.0 * memoryMb * 1024.0 * 1024.0 / double(total.ullTotalPhys) : 0.0;
    m_values[QStringLiteral("systemMemoryPercent")] = double(total.dwMemoryLoad);
    m_values[QStringLiteral("systemMemoryFreeMb")] = double(total.ullAvailPhys) / (1024.0 * 1024.0);
    add(QStringLiteral("cpu"), cpu);
    add(QStringLiteral("gpu"), std::max(0.0, m_gpu));
    add(QStringLiteral("memoryMb"), memoryMb);
    add(QStringLiteral("systemMemoryPercent"), double(total.dwMemoryLoad),
        level_above(double(total.dwMemoryLoad), 90, 97));

    double fps = 0, gpuMs = 0, graphicsMs = 0, cpuMs = 0;
    double rate = 0; /* the main canvas's: its frames must fit in it */
    std::uint64_t missed = 0, frames = 0;
    if (auto *engine = EngineController::engine()) {
        const auto stats = engine->stats();
        rate = engine->canvas().fps;
        fps = stats.fps;
        gpuMs = stats.gpuFrameMs;
        graphicsMs = stats.gpuGraphicsMs;
        cpuMs = stats.cpuFrameMs;
        missed = stats.lateFrames;
        frames = stats.frames;
    }
    m_values[QStringLiteral("fps")] = fps;
    m_values[QStringLiteral("gpuMs")] = gpuMs;
    m_values[QStringLiteral("gpuGraphicsMs")] = graphicsMs;
    m_values[QStringLiteral("cpuMs")] = cpuMs;
    const double budgetMs = rate > 0 ? 1000.0 / rate : 1e9;
    add(QStringLiteral("fps"), fps, fps <= 0 ? 0 : fps < rate * 0.8 ? 2 : fps < rate * 0.95 ? 1 : 0);
    add(QStringLiteral("gpuMs"), gpuMs, level_above(gpuMs, budgetMs * 0.9, budgetMs));
    add(QStringLiteral("cpuMs"), cpuMs, level_above(cpuMs, budgetMs * 0.9, budgetMs));

    missed = since(QStringLiteral("missed"), missed);
    frames = since(QStringLiteral("frames"), frames);

    /* The outputs and their state, read once for all that follows. */
    QVariantList outputList;
    QVariantMap status;
    bool recording = false;
    std::uint64_t skipped = 0, sent = 0, dropped = 0;
    QVariantMap encodeSkipped;
    if (auto *outputs = OutputController::instance()) {
        outputList = outputs->outputs();
        status = outputs->status();
        for (const QVariant &encode : outputs->encodes()) {
            const QVariantMap map = encode.toMap();
            const QString letter = map.value(QStringLiteral("letter")).toString();
            const std::uint64_t count = since(QStringLiteral("encode ") + letter,
                                              map.value(QStringLiteral("skipped")).toULongLong());
            encodeSkipped.insert(letter, qulonglong(count));
            /* A late tick is missed by every encode: not added up. */
            skipped = std::max<std::uint64_t>(skipped, count);
        }
        for (const QVariant &output : status) {
            const QVariantMap map = output.toMap();
            sent = std::max(sent, map.value(QStringLiteral("frames")).toULongLong());
            dropped += map.value(QStringLiteral("dropped")).toULongLong();
        }
        recording = outputs->recording();
    }
    sent = since(QStringLiteral("sent"), sent);
    dropped = since(QStringLiteral("dropped"), dropped);
    m_values[QStringLiteral("encodeSkipped")] = encodeSkipped;
    m_values[QStringLiteral("missed")] = qulonglong(missed);
    m_values[QStringLiteral("missedPercent")] = missed + frames ? 100.0 * double(missed) / double(missed + frames) : 0.0;
    m_values[QStringLiteral("skipped")] = qulonglong(skipped);
    m_values[QStringLiteral("skippedPercent")] = skipped + sent ? 100.0 * double(skipped) / double(skipped + sent) : 0.0;
    m_values[QStringLiteral("dropped")] = qulonglong(dropped);
    /* Over the limit: a tenth of the second's frames. */
    const double missedNow = missed > m_lastMissed ? double(missed - m_lastMissed) : 0.0;
    add(QStringLiteral("missed"), missedNow, level_above(missedNow, 0, rate * 0.1));
    /* An encoder started again counts from zero. */
    const double skippedNow = skipped > m_lastSkipped ? double(skipped - m_lastSkipped) : 0.0;
    add(QStringLiteral("skipped"), skippedNow, level_above(skippedNow, 0, rate * 0.1));
    m_lastMissed = missed;
    m_lastSkipped = skipped;

    sampleDisk(outputList, status, recording);
    sampleSystem();
    sampleNetwork(outputList, status);

    QVariantMap levels;
    for (const auto &[key, list] : m_levels) {
        /* Counts are of one second: they stay in sight for five. */
        const bool counts = key == QLatin1String("missed") || key == QLatin1String("skipped") ||
                            key == QLatin1String("streamKbps");
        levels.insert(key, recentLevel(key, counts ? 5 : 1));
    }
    m_values[QStringLiteral("levels")] = levels;
    emit sampled();
}

/* The use of the GPU as Task Manager shows it: its busiest engine, all the
 * programs together. Each engine's running time comes from the kernel's
 * graphics statistics: far cheaper than the "GPU Engine" performance
 * counters, which list every engine of every process. */
void PerformanceMonitor::sampleGpu()
{
    if (!m_hasGpu)
        return;
    const qint64 elapsedNs = m_gpuClock.isValid() ? m_gpuClock.nsecsElapsed() : 0;
    m_gpuClock.start();
    double busiest = 0;
    bool read = false;
    for (std::size_t node = 0; node < m_gpuRunning.size(); ++node) {
        const std::int64_t running = gpu_running(m_luid, ULONG(node));
        if (running < 0)
            continue;
        if (elapsedNs > 0 && m_gpuRunning[node] > 0 && running >= m_gpuRunning[node]) {
            busiest = std::max(busiest, 100.0 * double(running - m_gpuRunning[node]) * 100.0 / double(elapsedNs));
            read = true;
        }
        m_gpuRunning[node] = running;
    }
    if (read)
        m_gpu = std::min(busiest, 100.0);
}

/* The disk of the first recording output (else the folder of new ones), and
 * how long it lasts: at the rate the running recordings write, or, when none
 * runs, at the bit rate set for them. */
void PerformanceMonitor::sampleDisk(const QVariantList &outputs, const QVariantMap &status, bool recording)
{
    QString folder;
    double written = 0, planned = 0; /* bytes per second */
    for (const QVariant &entry : outputs) {
        const QVariantMap output = entry.toMap();
        if (output.value(QStringLiteral("kind")).toString() != QLatin1String("record"))
            continue;
        if (folder.isEmpty())
            folder = output.value(QStringLiteral("folder")).toString();
        const QVariantMap state = status.value(output.value(QStringLiteral("id")).toString()).toMap();
        const double seconds = state.value(QStringLiteral("seconds")).toDouble();
        if (state.value(QStringLiteral("state")).toString() == QLatin1String("live") && seconds > 2)
            written += state.value(QStringLiteral("megabytes")).toDouble() * 1024.0 * 1024.0 / seconds;
        /* A quality-based rate is not known beforehand. */
        if (output.value(QStringLiteral("rateControl")).toString() != QLatin1String("cqp"))
            planned += (output.value(QStringLiteral("bitrate")).toDouble() +
                        output.value(QStringLiteral("audioBitrate")).toDouble()) * 1000.0 / 8.0;
    }
    if (!recording)
        written = 0;
    if (folder.isEmpty())
        folder = AppSettings::instance()->value(QStringLiteral("recordFolder")).toString();
    /* A folder not made yet: its nearest parent's disk. */
    QString existing = folder;
    while (!existing.isEmpty() && !QDir(existing).exists()) {
        const int slash = existing.lastIndexOf(QLatin1Char('/'));
        existing = slash > 0 ? existing.left(slash) : QString();
    }
    const QStorageInfo disk(existing.isEmpty() ? QDir::homePath() : existing);
    const double free = disk.isValid() ? double(disk.bytesAvailable()) : -1;
    const double rate = written > 0 ? written : planned;
    m_values[QStringLiteral("diskFreeGb")] = free < 0 ? -1.0 : free / (1024.0 * 1024.0 * 1024.0);
    m_values[QStringLiteral("diskPath")] = QDir::toNativeSeparators(folder);
    m_values[QStringLiteral("fullSeconds")] = free >= 0 && rate > 0 ? free / rate : -1.0;
    m_values[QStringLiteral("fullEstimated")] = written <= 0;
}

/* The whole computer's processors, and the GPU memory the program holds. */
void PerformanceMonitor::sampleSystem()
{
    FILETIME idle, kernel, user;
    double systemCpu = 0;
    if (GetSystemTimes(&idle, &kernel, &user)) {
        /* Kernel time includes the idle time. */
        const std::uint64_t idleNow = ticks(idle), busyNow = ticks(kernel) + ticks(user) - ticks(idle);
        const std::uint64_t idled = idleNow - m_systemIdle, busied = busyNow - m_systemBusy;
        if (m_systemBusy && idled + busied > 0)
            systemCpu = 100.0 * double(busied) / double(idled + busied);
        m_systemIdle = idleNow;
        m_systemBusy = busyNow;
    }
    m_values[QStringLiteral("systemCpu")] = systemCpu;
    /* A short peak is no trouble: the least of the last five seconds counts. */
    const std::deque<double> &cpu = series(QStringLiteral("systemCpu"));
    const double lasting = cpu.size() >= 4 ? std::min(systemCpu, *std::min_element(cpu.end() - 4, cpu.end())) : 0.0;
    add(QStringLiteral("systemCpu"), systemCpu, level_above(lasting, 90, 97));

    double vram = -1, budget = -1;
    DXGI_QUERY_VIDEO_MEMORY_INFO info{};
    if (m_adapter && SUCCEEDED(m_adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info))) {
        vram = double(info.CurrentUsage) / (1024.0 * 1024.0);
        budget = double(info.Budget) / (1024.0 * 1024.0);
    }
    const int vramLevel = budget > 0 ? level_above(vram, budget * 0.9, budget) : 0;
    if (vram >= 0)
        vram += m_rendererVramMb;
    m_values[QStringLiteral("vramMb")] = vram;
    m_values[QStringLiteral("vramBudgetMb")] = budget;
    m_values[QStringLiteral("vramTotalMb")] = m_vramTotalMb;
    add(QStringLiteral("vramMb"), std::max(0.0, vram), vramLevel);
}

/* The Graphics renderer is a process of its own (flux-motion-renderer): its
 * share of the cores and its memory, which the program's figures include.
 * ("GPU usage" counts all programs already.) */
void PerformanceMonitor::sampleRenderer()
{
    m_rendererCpu = m_rendererMemoryMb = m_rendererVramMb = 0;
    auto *engine = EngineController::engine();
    const HANDLE process = engine ? HANDLE(engine->rendererProcess()) : nullptr;
    if (!process) {
        m_rendererId = 0;
        return;
    }
    FILETIME created, exited, kernel, user;
    if (GetProcessTimes(process, &created, &exited, &kernel, &user)) {
        const DWORD id = GetProcessId(process);
        /* Another process since (started again): nothing to compare with. */
        const bool same = id == m_rendererId && m_rendererClock.isValid();
        const double elapsed = same ? double(m_rendererClock.nsecsElapsed()) / 100.0 : 0.0; /* 100 ns */
        m_rendererClock.start();
        m_rendererId = id;

        const std::uint64_t used = ticks(kernel) + ticks(user);
        SYSTEM_INFO system{};
        GetSystemInfo(&system);
        if (elapsed > 0)
            m_rendererCpu = 100.0 * double(used - m_rendererCpuTime) / elapsed /
                            double(std::max<DWORD>(1, system.dwNumberOfProcessors));
        m_rendererCpuTime = used;

        PROCESS_MEMORY_COUNTERS memory{};
        if (GetProcessMemoryInfo(process, &memory, sizeof memory))
            m_rendererMemoryMb = double(memory.WorkingSetSize) / (1024.0 * 1024.0);

        D3DKMT_OPENADAPTERFROMLUID adapter{};
        adapter.AdapterLuid = m_luid;
        if (D3DKMTOpenAdapterFromLuid(&adapter) >= 0) {
            D3DKMT_QUERYVIDEOMEMORYINFO info{};
            info.hProcess = process;
            info.hAdapter = adapter.hAdapter;
            info.MemorySegmentGroup = D3DKMT_MEMORY_SEGMENT_GROUP_LOCAL;
            if (D3DKMTQueryVideoMemoryInfo(&info) >= 0)
                m_rendererVramMb = double(info.CurrentUsage) / (1024.0 * 1024.0);
            D3DKMT_CLOSEADAPTER close{adapter.hAdapter};
            D3DKMTCloseAdapter(&close);
        }
    }
    CloseHandle(process);
}

/* Each stream output's rate, the frames it dropped and its reconnections, a
 * second at a time; and what all the computer's network adapters send and
 * receive (other programs' traffic competes with the stream's). */
void PerformanceMonitor::sampleNetwork(const QVariantList &outputs, const QVariantMap &status)
{
    std::set<QString> present;
    for (const QVariant &entry : outputs) {
        const QVariantMap output = entry.toMap();
        if (output.value(QStringLiteral("kind")).toString() != QLatin1String("stream"))
            continue;
        const QString id = output.value(QStringLiteral("id")).toString();
        const QVariantMap state = status.value(id).toMap();
        const QString name = state.value(QStringLiteral("state")).toString();
        const bool live = name == QLatin1String("live");
        const bool active = live || name == QLatin1String("connecting") || name == QLatin1String("reconnecting");
        Stream &track = m_streamTracks[id];
        present.insert(id);
        track.seen = track.seen || active;
        if (!track.seen)
            continue;
        const double kbps = live ? state.value(QStringLiteral("kbps")).toDouble() : 0.0;
        const std::uint64_t dropped = since(QStringLiteral("stream dropped ") + id,
                                            state.value(QStringLiteral("dropped")).toULongLong());
        const auto reconnects = std::uint32_t(since(QStringLiteral("stream reconnects ") + id,
                                                    state.value(QStringLiteral("reconnects")).toUInt()));
        push(track.kbps, kbps, kNetworkSamples);
        push(track.dropped, dropped > track.lastDropped ? double(dropped - track.lastDropped) : 0.0, kNetworkSamples);
        push(track.reconnects, reconnects > track.lastReconnects ? double(reconnects - track.lastReconnects) : 0.0,
             kNetworkSamples);
        track.lastDropped = dropped;
        track.lastReconnects = reconnects;
        if (live) {
            track.sumKbps += kbps;
            track.peakKbps = std::max(track.peakKbps, kbps);
            ++track.liveSamples;
        }
        /* A quality-based rate has no target. */
        const bool cqp = output.value(QStringLiteral("rateControl")).toString() == QLatin1String("cqp");
        track.target = cqp ? 0.0
                           : output.value(QStringLiteral("bitrate")).toDouble() +
                                 output.value(QStringLiteral("audioBitrate")).toDouble();
        track.name = output.value(QStringLiteral("name")).toString();
        track.state = name;
        track.kbpsNow = kbps;
        track.droppedTotal = dropped;
        track.framesTotal = since(QStringLiteral("stream frames ") + id,
                                  state.value(QStringLiteral("frames")).toULongLong());
        track.reconnectsTotal = reconnects;
    }
    for (auto it = m_streamTracks.begin(); it != m_streamTracks.end();)
        it = present.count(it->first) ? std::next(it) : m_streamTracks.erase(it);

    m_streams.clear();
    double streamKbps = 0;
    int streamLevel = 0; /* 1 dropping frames, 2 without its connection */
    for (const auto &[id, track] : m_streamTracks) {
        if (!track.seen)
            continue;
        streamKbps += track.kbpsNow;
        const double total = double(track.droppedTotal + track.framesTotal);
        if (track.reconnects.back() > 0 || track.state == QLatin1String("reconnecting") ||
            track.state == QLatin1String("failed"))
            streamLevel = 2;
        else if (track.dropped.back() > 0)
            streamLevel = std::max(streamLevel, 1);
        m_streams.append(QVariantMap{
            {QStringLiteral("id"), id},
            {QStringLiteral("name"), track.name},
            {QStringLiteral("state"), track.state},
            {QStringLiteral("kbps"), track.kbpsNow},
            {QStringLiteral("targetKbps"), track.target},
            {QStringLiteral("avgKbps"), track.liveSamples ? track.sumKbps / track.liveSamples : 0.0},
            {QStringLiteral("peakKbps"), track.peakKbps},
            {QStringLiteral("dropped"), qulonglong(track.droppedTotal)},
            {QStringLiteral("droppedPercent"), total > 0 ? 100.0 * double(track.droppedTotal) / total : 0.0},
            {QStringLiteral("reconnects"), track.reconnectsTotal},
        });
    }
    m_values[QStringLiteral("streamKbps")] = streamKbps;
    if (!m_streams.isEmpty() || !series(QStringLiteral("streamKbps")).empty())
        add(QStringLiteral("streamKbps"), streamKbps, streamLevel, kNetworkSamples);

    /* The physical adapters that are up: filters and virtual adapters would
     * count the same bytes again. */
    std::uint64_t out = 0, in = 0;
    bool read = false;
    MIB_IF_TABLE2 *table = nullptr;
    if (GetIfTable2(&table) == NO_ERROR) {
        for (ULONG i = 0; i < table->NumEntries; ++i) {
            const MIB_IF_ROW2 &row = table->Table[i];
            if (row.Type == IF_TYPE_SOFTWARE_LOOPBACK || row.OperStatus != IfOperStatusUp ||
                !row.InterfaceAndOperStatusFlags.HardwareInterface || row.InterfaceAndOperStatusFlags.FilterInterface)
                continue;
            out += row.OutOctets;
            in += row.InOctets;
        }
        FreeMibTable(table);
        read = true;
    }
    double upload = -1, download = -1;
    if (read) {
        const qint64 ms = m_netClock.isValid() ? m_netClock.restart() : 0;
        if (!m_netClock.isValid())
            m_netClock.start();
        if (ms > 0 && m_netOut && out >= m_netOut && in >= m_netIn) {
            upload = double(out - m_netOut) * 8.0 / double(ms); /* bits per ms = kbps */
            download = double(in - m_netIn) * 8.0 / double(ms);
        }
        m_netOut = out;
        m_netIn = in;
    }
    m_values[QStringLiteral("uploadKbps")] = upload;
    m_values[QStringLiteral("downloadKbps")] = download;
    add(QStringLiteral("upload"), std::max(0.0, upload), 0, kNetworkSamples);
}

QString PerformanceMonitor::describeNetwork(int ago) const
{
    const auto at = [ago](const std::deque<double> &list) {
        return ago >= 0 && ago < int(list.size()) ? list[list.size() - 1 - std::size_t(ago)] : -1.0;
    };
    QStringList lines{tr("Streams: %1").arg(rate_text(at(series(QStringLiteral("streamKbps")))))};
    for (const auto &[id, track] : m_streamTracks) {
        if (!track.seen)
            continue;
        const double dropped = at(track.dropped), reconnected = at(track.reconnects);
        QString line = track.name + QStringLiteral(": ") + rate_text(at(track.kbps));
        if (dropped > 0)
            line += QStringLiteral(" · ") + tr("%1 dropped").arg(qRound(dropped));
        if (reconnected > 0)
            line += QStringLiteral(" · ") + tr("reconnected");
        lines.append(line);
    }
    lines.append(tr("Computer upload: %1").arg(rate_text(at(series(QStringLiteral("upload"))))));
    return lines.join(QLatin1Char('\n'));
}
