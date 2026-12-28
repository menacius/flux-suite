#include "readback-encoder.h"

#include "media-clock.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>

namespace flux::broadcaster::media {

ReadbackEncoder::ReadbackEncoder(engine::D3D12Context &context, const VideoEncoderSettings &settings,
                                 PacketCallback onPacket)
    : m_settings(settings), m_onPacket(std::move(onPacket)),
      m_readback(std::make_unique<FrameReadback>(context, settings.width, settings.height, is_10bit(settings.color),
                                                 kSlots))
{
}

void ReadbackEncoder::start()
{
    m_thread = std::thread([this] { run(); });
    std::unique_lock lock(m_mutex);
    m_wake.wait(lock, [this] { return m_ready; });
    if (m_openError.empty())
        return;
    const std::string error = m_openError;
    lock.unlock();
    m_thread.join();
    throw std::runtime_error(error);
}

void ReadbackEncoder::stop()
{
    {
        std::lock_guard lock(m_mutex);
        m_stopping = true;
    }
    m_wake.notify_all();
    if (m_thread.joinable())
        m_thread.join();
}

VideoEncoderStats ReadbackEncoder::stats() const
{
    std::lock_guard lock(m_statsMutex);
    return m_stats;
}

ID3D12Resource *ReadbackEncoder::beginFrame(double time)
{
    /* A frame that failed before endFrame() gives its slot back. */
    if (m_recordingSlot >= 0) {
        m_busy[std::size_t(m_recordingSlot)] = false;
        m_recordingSlot = -1;
    }
    if (!m_started) {
        m_started = true;
        m_startTime = time;
    }
    /* As NvencEncoder: the timestamp counts frames since the first. */
    const std::int64_t pts =
        std::llround((time - m_startTime) * double(m_settings.fpsNum) / double(m_settings.fpsDen));
    if (pts <= m_lastPts)
        return nullptr;
    for (int i = 0; i < kSlots; ++i) {
        bool expected = false;
        if (m_busy[std::size_t(i)].compare_exchange_strong(expected, true)) {
            m_recordingSlot = i;
            m_recordingPts = pts;
            m_recordingTime = time;
            m_lastPts = pts;
            return m_readback->texture(i);
        }
    }
    std::lock_guard lock(m_statsMutex);
    ++m_stats.skipped;
    return nullptr;
}

void ReadbackEncoder::endFrame(ID3D12Fence *fence, std::uint64_t value)
{
    if (m_recordingSlot < 0)
        return;
    if (!fence) {
        m_busy[std::size_t(m_recordingSlot)] = false;
        m_recordingSlot = -1;
        return;
    }
    {
        std::lock_guard lock(m_mutex);
        m_queue.push_back({m_recordingSlot, fence, value, m_recordingPts, m_recordingTime});
    }
    m_recordingSlot = -1;
    m_wake.notify_all();
}

void ReadbackEncoder::run()
{
    SetThreadDescription(GetCurrentThread(), L"Flux Broadcaster encoder");
    std::string error;
    try {
        open();
    } catch (const std::exception &e) {
        error = e.what();
        if (error.empty())
            error = "The encoder did not start.";
        close();
    }
    {
        std::lock_guard lock(m_mutex);
        m_openError = error;
        m_ready = true;
    }
    m_wake.notify_all();
    if (!error.empty())
        return;

    /* The last picture, its slot still taken (its planes stay valid). */
    Frame previous;
    int held = -1;
    const double frameSeconds = double(m_settings.fpsDen) / double(m_settings.fpsNum);
    /* Longer pauses than this (the computer slept) stay gaps. */
    const std::int64_t longest = std::int64_t(10.0 / frameSeconds);
    const auto submit = [this](const Frame &frame) {
        m_times.emplace_back(frame.pts, frame.time);
        if (m_times.size() > 256)
            m_times.pop_front();
        m_submitted = qpc_now();
        encode(frame);
    };
    for (;;) {
        Pending pending;
        {
            std::unique_lock lock(m_mutex);
            m_wake.wait(lock, [this] { return m_stopping || !m_queue.empty(); });
            if (m_queue.empty())
                break; /* stopping */
            pending = m_queue.front();
            m_queue.pop_front();
        }
        Frame frame;
        bool read = false;
        try {
            frame.planes = m_readback->read(pending.slot, pending.fence, pending.fenceValue);
            frame.pts = pending.pts;
            frame.time = pending.time;
            read = true;
            const std::int64_t gap = held < 0 ? 0 : frame.pts - previous.pts - 1;
            if (gap > 0) {
                {
                    std::lock_guard lock(m_statsMutex);
                    m_stats.repeated += std::uint64_t(gap);
                }
                for (std::int64_t i = 1; i <= std::min(gap, longest); ++i) {
                    Frame again = previous;
                    again.pts += i;
                    again.time += double(i) * frameSeconds;
                    again.keyframe = m_forceKeyframe.exchange(false);
                    submit(again);
                }
            }
            frame.keyframe = m_forceKeyframe.exchange(false);
            submit(frame);
        } catch (const std::exception &e) {
            std::fprintf(stderr, "[encoder] %s\n", e.what());
        }
        if (!read) {
            m_busy[std::size_t(pending.slot)] = false;
            continue;
        }
        if (held >= 0)
            m_busy[std::size_t(held)] = false;
        held = pending.slot;
        previous = frame;
    }
    close();
}

void ReadbackEncoder::deliver(std::shared_ptr<EncodedPacket> packet)
{
    while (!m_times.empty() && m_times.front().first < packet->pts)
        m_times.pop_front();
    if (!m_times.empty())
        packet->time = m_times.front().second;
    const double ms = double(qpc_now() - m_submitted) * 1000.0 / double(qpc_frequency());
    {
        std::lock_guard lock(m_statsMutex);
        ++m_stats.encoded;
        m_stats.bytes += std::int64_t(packet->data.size());
        m_stats.encodeMs = m_stats.encoded == 1 ? ms : m_stats.encodeMs * 0.95 + ms * 0.05;
    }
    if (m_onPacket && !packet->data.empty())
        m_onPacket(packet);
}

} // namespace flux::broadcaster::media
