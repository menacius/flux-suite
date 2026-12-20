#include "performance-monitor.h"

#include "app-settings.h"
#include "engine-controller.h"
#include "output-controller.h"

#include <QDir>
#include <QStorageInfo>

#include <windows.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <psapi.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cwchar>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace {

std::uint64_t ticks(const FILETIME &time)
{
    return (std::uint64_t(time.dwHighDateTime) << 32) | time.dwLowDateTime;
}

/* The use of one GPU as Task Manager counts it: the processes' shares of each
 * of its engines added up, the busiest engine. Windows' counters take some
 * milliseconds to read, so on a thread of their own. */
void sample_gpu(std::stop_token stop, LUID luid, std::atomic<double> &result)
{
    wchar_t wanted[64];
    swprintf_s(wanted, L"luid_0x%08lx_0x%08lx", static_cast<unsigned long>(luid.HighPart), luid.LowPart);
    PDH_HQUERY query = nullptr;
    PDH_HCOUNTER counter = nullptr;
    if (PdhOpenQueryW(nullptr, 0, &query) != ERROR_SUCCESS)
        return;
    if (PdhAddEnglishCounterW(query, L"\\GPU Engine(*)\\Utilization Percentage", 0, &counter) == ERROR_SUCCESS) {
        PdhCollectQueryData(query);
        std::mutex mutex;
        std::condition_variable_any wake;
        std::vector<unsigned char> buffer;
        std::unique_lock lock(mutex);
        while (!stop.stop_requested()) {
            wake.wait_for(lock, stop, std::chrono::seconds(1), [] { return false; });
            if (stop.stop_requested() || PdhCollectQueryData(query) != ERROR_SUCCESS)
                continue;
            DWORD size = 0, count = 0;
            if (PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &size, &count, nullptr) != PDH_MORE_DATA)
                continue;
            buffer.resize(size);
            auto *items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W *>(buffer.data());
            if (PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &size, &count, items) != ERROR_SUCCESS)
                continue;
            std::map<std::wstring, double> engines;
            for (DWORD i = 0; i < count; ++i) {
                std::wstring name = items[i].szName;
                CharLowerW(name.data());
                const std::size_t at = name.find(wanted);
                const std::size_t type = name.find(L"_engtype");
                if (at != std::wstring::npos && type != std::wstring::npos && type > at)
                    engines[name.substr(at, type - at)] += items[i].FmtValue.doubleValue;
            }
            double busiest = 0;
            for (const auto &[engine, share] : engines)
                busiest = std::max(busiest, share);
            result.store(std::min(busiest, 100.0));
        }
    }
    PdhCloseQuery(query);
}

} // namespace

PerformanceMonitor::PerformanceMonitor(QObject *parent) : QObject(parent)
{
    if (auto *engine = EngineController::engine())
        m_gpuThread = std::jthread(sample_gpu, engine->context().adapterLuid(), std::ref(m_gpu));
    m_timer.setInterval(1000);
    connect(&m_timer, &QTimer::timeout, this, &PerformanceMonitor::sample);
    m_timer.start();
    sample();
}

void PerformanceMonitor::add(const QString &key, double value)
{
    QVariantList list = m_history.value(key).toList();
    list.append(value);
    while (list.size() > kSamples)
        list.removeFirst();
    m_history.insert(key, list);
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
    m_history.clear();
    m_lastMissed = m_lastSkipped = 0;
    sample();
}

void PerformanceMonitor::sample()
{
    /* CPU: the program's share of all the cores since the last sample. */
    FILETIME created, exited, kernel, user, now;
    GetSystemTimeAsFileTime(&now);
    double cpu = 0;
    if (GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) {
        const std::uint64_t used = ticks(kernel) + ticks(user), wall = ticks(now);
        SYSTEM_INFO system{};
        GetSystemInfo(&system);
        if (m_wallTime && wall > m_wallTime)
            cpu = 100.0 * double(used - m_cpuTime) / double(wall - m_wallTime) /
                  double(std::max<DWORD>(1, system.dwNumberOfProcessors));
        m_cpuTime = used;
        m_wallTime = wall;
    }
    PROCESS_MEMORY_COUNTERS memory{};
    GetProcessMemoryInfo(GetCurrentProcess(), &memory, sizeof memory);
    const double memoryMb = double(memory.WorkingSetSize) / (1024.0 * 1024.0);
    MEMORYSTATUSEX total{};
    total.dwLength = sizeof total;
    GlobalMemoryStatusEx(&total);
    m_values[QStringLiteral("cpu")] = cpu;
    m_values[QStringLiteral("gpu")] = m_gpu.load();
    m_values[QStringLiteral("memoryMb")] = memoryMb;
    m_values[QStringLiteral("memoryPercent")] =
        total.ullTotalPhys ? 100.0 * double(memory.WorkingSetSize) / double(total.ullTotalPhys) : 0.0;
    add(QStringLiteral("cpu"), cpu);
    add(QStringLiteral("gpu"), std::max(0.0, m_gpu.load()));
    add(QStringLiteral("memoryMb"), memoryMb);

    double fps = 0, gpuMs = 0, cpuMs = 0;
    std::uint64_t missed = 0, frames = 0;
    if (auto *engine = EngineController::engine()) {
        const auto stats = engine->stats();
        fps = stats.fps;
        gpuMs = stats.gpuFrameMs;
        cpuMs = stats.cpuFrameMs;
        missed = stats.lateFrames;
        frames = stats.frames;
    }
    m_values[QStringLiteral("fps")] = fps;
    m_values[QStringLiteral("gpuMs")] = gpuMs;
    m_values[QStringLiteral("cpuMs")] = cpuMs;
    add(QStringLiteral("fps"), fps);
    add(QStringLiteral("gpuMs"), gpuMs);
    add(QStringLiteral("cpuMs"), cpuMs);

    missed = since(QStringLiteral("missed"), missed);
    frames = since(QStringLiteral("frames"), frames);

    std::uint64_t skipped = 0, sent = 0, dropped = 0;
    QVariantMap encodeSkipped;
    if (auto *outputs = OutputController::instance()) {
        for (const QVariant &encode : outputs->encodes()) {
            const QVariantMap map = encode.toMap();
            const QString letter = map.value(QStringLiteral("letter")).toString();
            const std::uint64_t count = since(QStringLiteral("encode ") + letter,
                                              map.value(QStringLiteral("skipped")).toULongLong());
            encodeSkipped.insert(letter, qulonglong(count));
            skipped += count;
        }
        const QVariantMap status = outputs->status();
        for (const QVariant &output : status) {
            const QVariantMap map = output.toMap();
            sent = std::max(sent, map.value(QStringLiteral("frames")).toULongLong());
            dropped += map.value(QStringLiteral("dropped")).toULongLong();
        }
    }
    sent = since(QStringLiteral("sent"), sent);
    dropped = since(QStringLiteral("dropped"), dropped);
    m_values[QStringLiteral("encodeSkipped")] = encodeSkipped;
    m_values[QStringLiteral("missed")] = qulonglong(missed);
    m_values[QStringLiteral("missedPercent")] = missed + frames ? 100.0 * double(missed) / double(missed + frames) : 0.0;
    m_values[QStringLiteral("skipped")] = qulonglong(skipped);
    m_values[QStringLiteral("skippedPercent")] = skipped + sent ? 100.0 * double(skipped) / double(skipped + sent) : 0.0;
    m_values[QStringLiteral("dropped")] = qulonglong(dropped);
    add(QStringLiteral("missed"), missed > m_lastMissed ? double(missed - m_lastMissed) : 0.0);
    /* An encoder started again counts from zero. */
    add(QStringLiteral("skipped"), skipped > m_lastSkipped ? double(skipped - m_lastSkipped) : 0.0);
    m_lastMissed = missed;
    m_lastSkipped = skipped;

    sampleDisk();
    emit sampled();
}

/* The disk of the first recording output (else the folder of new ones), and
 * how long it lasts: at the rate the running recordings write, or, when none
 * runs, at the bit rate set for them. */
void PerformanceMonitor::sampleDisk()
{
    QString folder;
    double written = 0, planned = 0; /* bytes per second */
    if (auto *outputs = OutputController::instance()) {
        const QVariantMap status = outputs->status();
        for (const QVariant &entry : outputs->outputs()) {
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
        if (!outputs->recording())
            written = 0;
    }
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
