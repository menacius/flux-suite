#pragma once

/* A title's sound as samples, and a WAV file of them. */

#include "audio-interfaces.h"
#include "title-audio-runtime.h"
#include "title-data.h"

#include <QDataStream>
#include <QFile>
#include <QString>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

class CapturingAudioBackend final : public fxm::audio::IAudioBackend {
public:
    CapturingAudioBackend(std::uint32_t sample_rate, std::uint64_t target_frames)
        : sample_rate_(sample_rate), target_frames_(target_frames) {}

    std::uint32_t sample_rate() const noexcept override { return sample_rate_; }

    bool submit(const fxm::audio::AudioPacketView &packet,
                std::string *error) override
    {
        if (error)
            error->clear();
        if (!packet.valid() || packet.sample_rate != sample_rate_ ||
            packet.channel_layout != fxm::audio::AudioChannelLayout::Stereo) {
            if (error)
                *error = "Unexpected Flux Motion audio packet format";
            return false;
        }
        std::lock_guard<std::mutex> lock(mutex_);
        const std::uint64_t already = pcm_.size() / 2;
        const std::uint32_t accepted = static_cast<std::uint32_t>(
            std::min<std::uint64_t>(packet.frames,
                                    target_frames_ > already
                                        ? target_frames_ - already : 0));
        pcm_.reserve(pcm_.size() + static_cast<std::size_t>(accepted) * 2);
        for (std::uint32_t frame = 0; frame < accepted; ++frame) {
            pcm_.push_back(packet.planes[0][frame]);
            pcm_.push_back(packet.planes[1][frame]);
        }
        ready_cv_.notify_all();
        return true;
    }

    bool wait_until_ready(std::chrono::milliseconds timeout)
    {
        std::unique_lock<std::mutex> lock(mutex_);
        return ready_cv_.wait_for(lock, timeout, [&] {
            return pcm_.size() / 2 >= target_frames_;
        });
    }

    std::vector<float> pcm() const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return pcm_;
    }

private:
    std::uint32_t sample_rate_ = 48000;
    std::uint64_t target_frames_ = 0;
    mutable std::mutex mutex_;
    std::condition_variable ready_cv_;
    std::vector<float> pcm_;
};

inline bool title_has_audio(const Title &title)
{
    return std::any_of(title.layers.begin(), title.layers.end(),
                       [](const auto &layer) {
                           return layer && layer->type == LayerType::Audio;
                       });
}

inline bool write_float_wav(const QString &path, std::uint32_t sample_rate,
                     const std::vector<float> &pcm, QString *error)
{
    if (pcm.size() > std::numeric_limits<quint32>::max() / sizeof(float)) {
        if (error)
            *error = QStringLiteral("Audio output is too large for WAV");
        return false;
    }
    QFile output(path);
    if (!output.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error)
            *error = output.errorString();
        return false;
    }
    const quint32 data_bytes = static_cast<quint32>(pcm.size() * sizeof(float));
    QDataStream stream(&output);
    stream.setByteOrder(QDataStream::LittleEndian);
    stream.setFloatingPointPrecision(QDataStream::SinglePrecision);
    stream.writeRawData("RIFF", 4);
    stream << quint32(36 + data_bytes);
    stream.writeRawData("WAVEfmt ", 8);
    stream << quint32(16) << quint16(3) << quint16(2)
           << quint32(sample_rate) << quint32(sample_rate * 8)
           << quint16(8) << quint16(32);
    stream.writeRawData("data", 4);
    stream << data_bytes;
    for (float sample : pcm)
        stream << sample;
    output.close();
    if (stream.status() != QDataStream::Ok) {
        if (error)
            *error = QStringLiteral("Could not finish WAV output");
        return false;
    }
    return true;
}

/* The sound of a title from `start` on, interleaved stereo. */
inline bool capture_title_audio(const std::shared_ptr<Title> &title, double start,
                                std::uint64_t target_frames, std::uint32_t sample_rate,
                                std::chrono::milliseconds timeout, std::vector<float> &pcm)
{
    pcm.clear();
    if (title_has_audio(*title) && target_frames > 0) {
        auto backend = std::make_unique<CapturingAudioBackend>(sample_rate, target_frames);
        CapturingAudioBackend *capture = backend.get();
        fxm::audio::SourceAudioRuntime runtime(
            std::move(backend), "Flux Encoder OBS-compatible audio", false);
        runtime.bind_title(title, 0);
        runtime.transport(start, true, true, true, false, 1.0);
        runtime.pump();
        const bool ready = capture->wait_until_ready(timeout);
        runtime.stop(false);
        if (!ready)
            return false;
        pcm = capture->pcm();
    }
    pcm.resize(static_cast<std::size_t>(target_frames) * 2, 0.0f);
    return true;
}
