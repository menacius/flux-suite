#include "muxer.h"

#include "media-clock.h"

extern "C" {
#include <libavformat/avformat.h>
#include <libavutil/opt.h>
}

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstdio>

namespace flux::broadcaster::media {

namespace {

AVCodecID codec_id(const std::string &codec)
{
    if (codec == "h264") return AV_CODEC_ID_H264;
    if (codec == "hevc") return AV_CODEC_ID_HEVC;
    if (codec == "av1") return AV_CODEC_ID_AV1;
    if (codec == "aac") return AV_CODEC_ID_AAC;
    if (codec == "opus") return AV_CODEC_ID_OPUS;
    return AV_CODEC_ID_NONE;
}

std::string error_text(int code)
{
    char text[AV_ERROR_MAX_STRING_SIZE] = {};
    av_strerror(code, text, sizeof(text));
    return text;
}

AVRational time_base(const StreamInfo &info)
{
    return AVRational{info.timeBaseNum, info.timeBaseDen};
}

} // namespace

Muxer::Muxer(MuxerSettings settings, StreamInfo video, std::vector<StreamInfo> audio,
             std::function<void()> requestKeyframe)
    : m_settings(std::move(settings)), m_video(std::move(video)), m_audio(std::move(audio)),
      m_requestKeyframe(std::move(requestKeyframe))
{
    m_audioEnd.assign(m_audio.size(), INT64_MIN);
    m_lastAudioDts.assign(m_audio.size(), INT64_MIN);
    m_url = m_settings.url;
    if (!m_settings.network)
        m_stats.file = m_url;
    m_stats.delayLeft = m_settings.delaySeconds;
    m_thread = std::thread([this] { run(); });
}

Muxer::~Muxer()
{
    finish();
}

void Muxer::finish()
{
    m_stopping = true;
    m_wake.notify_all();
    /* A stream gets 2 s to close properly (WHIP tells the server with an
     * HTTP DELETE, RTMP and SRT say goodbye too); one stuck in a network
     * call gives up then. A file is always finished. */
    if (m_settings.network)
        m_abortAtMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                          std::chrono::steady_clock::now().time_since_epoch()).count() + 2000;
    if (m_thread.joinable())
        m_thread.join();
}

int Muxer::interrupt(void *opaque)
{
    const auto *muxer = static_cast<Muxer *>(opaque);
    if (muxer->m_abort || muxer->m_restart)
        return 1;
    const std::int64_t deadline = muxer->m_abortAtMs.load();
    return deadline != 0 &&
                   std::chrono::duration_cast<std::chrono::milliseconds>(
                       std::chrono::steady_clock::now().time_since_epoch()).count() >= deadline
               ? 1
               : 0;
}

void Muxer::reconnect()
{
    if (!m_settings.network)
        return;
    {
        /* Only a connection that is up: an attempt under way is left alone. */
        std::lock_guard lock(m_statsMutex);
        if (m_stats.state != MuxerState::Active)
            return;
        m_restart = true;
    }
    m_wake.notify_one();
}

bool Muxer::waitRetry()
{
    if (!m_settings.reconnect || (m_settings.maxRetries > 0 && m_retries >= m_settings.maxRetries)) {
        setState(MuxerState::Failed);
        return false;
    }
    ++m_retries;
    {
        std::lock_guard lock(m_statsMutex);
        m_stats.state = MuxerState::Reconnecting;
        m_stats.kbps = 0;
        m_stats.congestion = 0;
    }
    m_windowStart = 0;
    m_windowBytes = 0;
    /* Only fresh packets are kept for the new connection. */
    const int steps = std::max(1, int(m_settings.retrySeconds * 10));
    for (int i = 0; i < steps && !m_stopping; ++i) {
        Sleep(100);
        std::lock_guard lock(m_mutex);
        m_queue.clear();
    }
    return true;
}

void Muxer::setState(MuxerState state, std::string error)
{
    std::lock_guard lock(m_statsMutex);
    m_stats.state = state;
    if (!error.empty())
        m_stats.error = std::move(error);
}

MuxerStats Muxer::stats() const
{
    std::lock_guard lock(m_statsMutex);
    return m_stats;
}

void Muxer::pause()
{
    std::lock_guard lock(m_mutex);
    if (m_settings.network || m_pause == Pause::Paused)
        return;
    if (m_pause == Pause::None)
        m_videoCut = false;
    m_pause = Pause::Paused;
    m_pausedAt = now_seconds();
    m_resumeAudio.clear();
}

void Muxer::resume()
{
    {
        std::lock_guard lock(m_mutex);
        if (m_pause != Pause::Paused)
            return;
        m_pause = Pause::Resuming;
        m_resumedAt = now_seconds();
    }
    if (m_requestKeyframe)
        m_requestKeyframe();
}

void Muxer::accept(const PacketPtr &packet)
{
    const bool video = packet->type == MediaType::Video;
    if (m_pause != Pause::None) {
        /* The encoders run behind the clock: what was captured before the
         * pause still arrives, and belongs in the file. */
        if (packet->time < m_pausedAt && (!video || !m_videoCut)) {
            queue(packet);
            return;
        }
        if (video)
            m_videoCut = true;
        if (m_pause == Pause::Paused)
            return;
        if (!video) {
            m_resumeAudio.push_back(packet);
            while (m_resumeAudio.size() > 300 * m_audio.size())
                m_resumeAudio.pop_front();
            return;
        }
        if (!packet->keyframe || packet->time < m_resumedAt)
            return;
        if (m_videoEnd != INT64_MIN) {
            m_videoShift += packet->pts - m_videoEnd;
            m_audioShift = av_rescale_q(m_videoShift, time_base(m_video), time_base(m_audio.front()));
        }
        m_pause = Pause::None;
        queue(packet);
        for (const PacketPtr &audio : m_resumeAudio)
            if (audio->time >= packet->time)
                queue(audio);
        m_resumeAudio.clear();
        return;
    }
    queue(packet);
}

void Muxer::queue(const PacketPtr &packet)
{
    const bool video = packet->type == MediaType::Video;
    const std::int64_t shift = video ? m_videoShift : m_audioShift;
    if (video) {
        const std::int64_t frame =
            packet->duration > 0 ? packet->duration
                                 : av_rescale_q(1, AVRational{int(m_video.fpsDen), int(std::max(1u, m_video.fpsNum))},
                                                time_base(m_video));
        m_videoEnd = std::max(m_videoEnd, packet->pts + frame);
    } else {
        /* An audio frame across the join would overlap the one before it. */
        std::int64_t &end = m_audioEnd[std::size_t(packet->track)];
        if (end != INT64_MIN && packet->pts - shift < end - packet->duration / 2)
            return;
        end = packet->pts - shift + packet->duration;
    }
    if (shift == 0) {
        m_queue.push_back(packet);
        return;
    }
    auto moved = std::make_shared<EncodedPacket>(*packet);
    moved->pts -= shift;
    moved->dts -= shift;
    m_queue.push_back(std::move(moved));
}

void Muxer::deliver(const PacketPtr &packet)
{
    if (m_dropUntilKeyframe && packet->type == MediaType::Video) {
        if (!packet->keyframe) {
            std::lock_guard stats(m_statsMutex);
            ++m_stats.droppedFrames;
            return;
        }
        m_dropUntilKeyframe = false;
    }
    accept(packet);

    /* Congestion: the oldest queued video is too old. */
    if (!m_settings.network)
        return;
    const EncodedPacket *oldest = nullptr;
    for (const PacketPtr &queued : m_queue)
        if (queued->type == MediaType::Video) {
            oldest = queued.get();
            break;
        }
    const double waiting = oldest ? packet->time - oldest->time : 0.0;
    {
        std::lock_guard stats(m_statsMutex);
        m_stats.congestion = std::clamp(waiting / kMaxQueueSeconds, 0.0, 1.0);
    }
    if (waiting > kMaxQueueSeconds) {
        std::uint64_t dropped = 0;
        std::erase_if(m_queue, [&](const PacketPtr &queued) {
            const bool video = queued->type == MediaType::Video;
            dropped += video ? 1 : 0;
            return video;
        });
        m_dropUntilKeyframe = true;
        std::lock_guard stats(m_statsMutex);
        m_stats.droppedFrames += dropped;
    }
}

void Muxer::push(const PacketPtr &packet)
{
    bool askKeyframe = false;
    {
        std::lock_guard lock(m_mutex);
        if (m_settings.delaySeconds > 0) {
            m_delayed.push_back(packet);
            const double due = packet->time - m_settings.delaySeconds;
            {
                std::lock_guard stats(m_statsMutex);
                m_stats.delayLeft = std::max(0.0, m_delayed.front()->time - due);
            }
            while (!m_delayed.empty() && m_delayed.front()->time <= due) {
                deliver(m_delayed.front());
                m_delayed.pop_front();
            }
        } else {
            deliver(packet);
        }
        askKeyframe = m_dropUntilKeyframe;
    }
    if (askKeyframe && m_requestKeyframe)
        m_requestKeyframe();
    m_wake.notify_one();
}

bool Muxer::open()
{
    const char *format = m_settings.format.empty() ? nullptr : m_settings.format.c_str();
    int result = avformat_alloc_output_context2(&m_context, nullptr, format, m_url.c_str());
    if (result < 0 || !m_context) {
        setState(MuxerState::Failed, "Unsupported output: " + error_text(result));
        return false;
    }
    m_context->interrupt_callback.callback = &Muxer::interrupt;
    m_context->interrupt_callback.opaque = this;

    std::vector<const StreamInfo *> streams{&m_video};
    for (const StreamInfo &audio : m_audio)
        streams.push_back(&audio);
    for (const StreamInfo *info : streams) {
        AVStream *stream = avformat_new_stream(m_context, nullptr);
        AVCodecParameters *par = stream->codecpar;
        par->codec_type = info->type == MediaType::Video ? AVMEDIA_TYPE_VIDEO : AVMEDIA_TYPE_AUDIO;
        par->codec_id = codec_id(info->codec);
        par->bit_rate = info->bitrate;
        if (info->type == MediaType::Video) {
            par->width = int(info->width);
            par->height = int(info->height);
            par->format = is_10bit(info->color) ? AV_PIX_FMT_P010LE : AV_PIX_FMT_NV12;
            par->color_range = AVCOL_RANGE_MPEG;
            const bool hdr = is_hdr(info->color);
            par->color_primaries = hdr ? AVCOL_PRI_BT2020 : AVCOL_PRI_BT709;
            par->color_trc = info->color == VideoColor::Pq    ? AVCOL_TRC_SMPTE2084
                             : info->color == VideoColor::Hlg ? AVCOL_TRC_ARIB_STD_B67
                                                              : AVCOL_TRC_BT709;
            par->color_space = hdr ? AVCOL_SPC_BT2020_NCL : AVCOL_SPC_BT709;
            if (is_10bit(info->color))
                par->bits_per_raw_sample = 10;
            par->chroma_location = AVCHROMA_LOC_LEFT;
            stream->avg_frame_rate = AVRational{int(info->fpsNum), int(info->fpsDen)};
            stream->r_frame_rate = stream->avg_frame_rate;
        } else {
            par->sample_rate = int(info->sampleRate);
            av_channel_layout_default(&par->ch_layout, int(info->channels));
            par->frame_size = int(info->frameSize);
        }
        if (!info->extradata.empty()) {
            par->extradata = static_cast<std::uint8_t *>(av_mallocz(info->extradata.size() + AV_INPUT_BUFFER_PADDING_SIZE));
            std::copy(info->extradata.begin(), info->extradata.end(), par->extradata);
            par->extradata_size = int(info->extradata.size());
        }
        stream->time_base = time_base(*info);
        /* Several: named, so an editor shows which is which. */
        if (info->type == MediaType::Audio && m_audio.size() > 1 && !info->title.empty())
            av_dict_set(&stream->metadata, "title", info->title.c_str(), 0);
    }

    AVDictionary *options = nullptr;
    if (m_settings.network) /* in microseconds */
        av_dict_set_int(&options, "rw_timeout", std::int64_t(m_settings.timeoutSeconds * 1e6), 0);
    if (!(m_context->oformat->flags & AVFMT_NOFILE)) {
        result = avio_open2(&m_context->pb, m_url.c_str(), AVIO_FLAG_WRITE, &m_context->interrupt_callback, &options);
        if (result < 0) {
            av_dict_free(&options);
            setState(m_settings.network ? MuxerState::Reconnecting : MuxerState::Failed,
                     (m_settings.network ? "Could not connect: " : "Could not create the file: ") + error_text(result));
            avformat_free_context(m_context);
            m_context = nullptr;
            return false;
        }
    }
    av_dict_free(&options);

    AVDictionary *header = nullptr;
    for (const auto &[key, value] : m_settings.options)
        av_dict_set(&header, key.c_str(), value.c_str(), 0);
    if (m_settings.format == "mp4" || m_settings.format == "mov")
        av_dict_set(&header, "movflags", "frag_keyframe+empty_moov+default_base_moof", 0);
    if (m_settings.format == "flv")
        av_dict_set(&header, "flvflags", "no_duration_filesize", 0);
    result = avformat_write_header(m_context, &header);
    av_dict_free(&header);
    if (result < 0) {
        setState(m_settings.network ? MuxerState::Reconnecting : MuxerState::Failed,
                 "The server or file refused the stream: " + error_text(result));
        close(false);
        return false;
    }
    m_lastVideoDts = INT64_MIN;
    m_lastAudioDts.assign(m_audio.size(), INT64_MIN);
    setState(MuxerState::Active);
    return true;
}

void Muxer::close(bool trailer)
{
    if (!m_context)
        return;
    if (trailer)
        av_write_trailer(m_context);
    if (m_context->pb && !(m_context->oformat->flags & AVFMT_NOFILE))
        avio_closep(&m_context->pb);
    avformat_free_context(m_context);
    m_context = nullptr;
}

bool Muxer::write(const PacketPtr &held)
{
    const EncodedPacket &packet = *held;
    const bool video = packet.type == MediaType::Video;
    if (m_waitKeyframe) {
        if (!video) {
            /* Video is slower to arrive than audio: keep audio until the
             * keyframe says where the output starts. */
            m_heldAudio.push_back(held);
            while (m_heldAudio.size() > 300 * m_audio.size())
                m_heldAudio.pop_front();
            return true;
        }
        if (!packet.keyframe)
            return true; /* skipped until the first keyframe */
        m_waitKeyframe = false;
        if (!m_haveOffset) {
            m_haveOffset = true;
            m_videoOffset = packet.pts;
            m_audioOffset = av_rescale_q(packet.pts, time_base(m_video), time_base(m_audio.front()));
        }
        if (!writePacket(packet))
            return false;
        std::deque<PacketPtr> audio;
        audio.swap(m_heldAudio);
        for (const PacketPtr &earlier : audio)
            if (!writePacket(*earlier))
                return false;
        return true;
    }
    return splitting() ? writeSplitting(held) : writePacket(packet);
}

/* A split puts every sample in the file of its picture, whichever of the two
 * encoders is ahead: audio waits for the video to reach it, and at a cut the
 * video waits for the audio to reach the keyframe. */
bool Muxer::writeSplitting(const PacketPtr &held)
{
    const EncodedPacket &packet = *held;
    if (packet.type == MediaType::Audio) {
        /* Compared exactly: rounding to the video's frames would put an
         * audio frame just before a cut after it. */
        const AVRational audio = time_base(m_audio.front()), video = time_base(m_video);
        if (!m_cutVideo.empty()) {
            if (av_compare_ts(packet.pts, audio, m_cutVideo.front()->pts, video) < 0)
                return writePacket(packet);
            m_splitAudio.push_back(held);
            m_cutReached |= 1u << packet.track;
            return m_cutReached == (1u << m_audio.size()) - 1 ? rotate() : true;
        }
        if (m_videoLast == INT64_MIN || av_compare_ts(packet.pts, audio, m_videoLast, video) > 0) {
            m_splitAudio.push_back(held);
            return true;
        }
        return writePacket(packet);
    }
    if (!m_cutVideo.empty()) {
        m_cutVideo.push_back(held);
        /* A track that stays behind is not waited for past a second. */
        return m_cutVideo.size() > std::size_t(m_video.fpsNum / std::max(1u, m_video.fpsDen)) ? rotate() : true;
    }
    if (packet.keyframe && m_settings.nextUrl) {
        const AVRational base = time_base(m_video);
        const double length = double(packet.pts - m_videoOffset) * base.num / base.den;
        const bool longer = m_settings.splitSeconds > 0 && length > m_settings.splitSeconds - 0.01;
        const bool larger = m_settings.splitBytes > 0 && m_fileBytes >= m_settings.splitBytes;
        if (longer || larger) {
            m_cutVideo.push_back(held);
            m_cutReached = 0;
            for (const PacketPtr &audio : m_splitAudio)
                if (av_compare_ts(audio->pts, time_base(m_audio.front()), packet.pts, base) >= 0)
                    m_cutReached |= 1u << audio->track;
            if (!flushSplitAudio(packet.pts))
                return false;
            return m_cutReached == (1u << m_audio.size()) - 1 ? rotate() : true;
        }
    }
    return writeVideo(held);
}

bool Muxer::writeVideo(const PacketPtr &held)
{
    if (!writePacket(*held))
        return false;
    m_videoLast = std::max(m_videoLast, held->pts);
    return flushSplitAudio(m_videoLast + 1);
}

bool Muxer::rotate()
{
    const std::int64_t cut = m_cutVideo.front()->pts;
    const AVRational base = time_base(m_video);
    completeFile();
    m_secondsBefore += double(cut - m_videoOffset) * base.num / base.den;
    m_url = m_settings.nextUrl();
    m_fileBytes = 0;
    if (!open())
        return false;
    m_videoOffset = cut;
    m_audioOffset = av_rescale_q(cut, base, time_base(m_audio.front()));
    {
        std::lock_guard lock(m_statsMutex);
        m_stats.file = m_url;
    }
    std::deque<PacketPtr> video;
    video.swap(m_cutVideo);
    for (const PacketPtr &packet : video)
        if (!writeVideo(packet))
            return false;
    return true;
}

/* The held audio that starts before this video time. */
bool Muxer::flushSplitAudio(std::int64_t before)
{
    for (auto it = m_splitAudio.begin(); it != m_splitAudio.end();) {
        if (before != INT64_MAX &&
            av_compare_ts((*it)->pts, time_base(m_audio.front()), before, time_base(m_video)) >= 0) {
            ++it;
            continue;
        }
        if (!writePacket(**it))
            return false;
        it = m_splitAudio.erase(it);
    }
    return true;
}

void Muxer::completeFile()
{
    if (!m_context)
        return;
    close(true);
    if (!m_settings.network && m_settings.fileDone)
        m_settings.fileDone(m_url);
}

bool Muxer::writePacket(const EncodedPacket &packet)
{
    const bool video = packet.type == MediaType::Video;

    const int index = video ? 0 : 1 + packet.track;
    AVStream *stream = m_context->streams[index];
    const std::int64_t offset = video ? m_videoOffset : m_audioOffset;
    if (!video && packet.pts < offset)
        return true; /* audio from before the start */
    const AVRational from = time_base(video ? m_video : m_audio[std::size_t(packet.track)]);

    AVPacket *out = av_packet_alloc();
    av_new_packet(out, int(packet.data.size()));
    std::copy(packet.data.begin(), packet.data.end(), out->data);
    out->stream_index = index;
    out->pts = av_rescale_q(packet.pts - offset, from, stream->time_base);
    out->dts = av_rescale_q(packet.dts - offset, from, stream->time_base);
    out->duration = av_rescale_q(packet.duration, from, stream->time_base);
    if (packet.keyframe)
        out->flags |= AV_PKT_FLAG_KEY;

    /* Rounding into a coarse time base (FLV: ms) must not repeat a dts. */
    std::int64_t &last = video ? m_lastVideoDts : m_lastAudioDts[std::size_t(packet.track)];
    if (last != INT64_MIN && out->dts <= last) {
        out->dts = last + 1;
        out->pts = std::max(out->pts, out->dts);
    }
    last = out->dts;

    const std::size_t size = packet.data.size();
    const int result = av_interleaved_write_frame(m_context, out);
    av_packet_free(&out);
    if (result < 0) {
        setState(m_settings.network ? MuxerState::Reconnecting : MuxerState::Failed,
                 (m_settings.network ? "Connection lost: " : "Write failed: ") + error_text(result));
        return false;
    }

    const std::int64_t now = qpc_now();
    std::lock_guard lock(m_statsMutex);
    m_stats.bytes += std::int64_t(size);
    m_fileBytes += std::int64_t(size);
    m_windowBytes += std::int64_t(size);
    if (m_windowStart == 0)
        m_windowStart = now;
    const double elapsed = double(now - m_windowStart) / double(qpc_frequency());
    if (elapsed >= 1.0) {
        m_stats.kbps = double(m_windowBytes) * 8.0 / 1000.0 / elapsed;
        m_windowStart = now;
        m_windowBytes = 0;
    }
    if (video) {
        ++m_stats.frames;
        m_stats.seconds = m_secondsBefore + double(packet.pts - m_videoOffset) * from.num / from.den;
    }
    return true;
}

void Muxer::run()
{
    SetThreadDescription(GetCurrentThread(), L"Flux Broadcaster output");
    if (m_requestKeyframe)
        m_requestKeyframe();

    /* A connection that was up is over: count it and try again, or give up. */
    const auto lost = [this] {
        m_restart = false;
        close(false);
        if (!m_settings.network || !waitRetry())
            return false;
        std::lock_guard lock(m_statsMutex);
        ++m_stats.reconnects;
        return true;
    };

    while (!m_stopping) {
        if (m_context && m_restart) {
            setState(MuxerState::Reconnecting, "Reconnecting: the connection stayed poor");
            if (!lost())
                return;
        }
        if (!m_context) {
            /* A delayed stream connects when there is something to send. */
            if (m_settings.delaySeconds > 0) {
                std::unique_lock lock(m_mutex);
                m_wake.wait_for(lock, std::chrono::milliseconds(200),
                                [this] { return m_stopping || !m_queue.empty(); });
                if (m_queue.empty())
                    continue;
            }
            m_restart = false;
            if (!open()) {
                if (!m_settings.network || !waitRetry())
                    return; /* Failed; the error is in the stats */
                continue;
            }
            m_retries = 0;
            m_waitKeyframe = true;
            m_heldAudio.clear();
            if (m_requestKeyframe)
                m_requestKeyframe();
        }

        PacketPtr packet;
        {
            std::unique_lock lock(m_mutex);
            m_wake.wait_for(lock, std::chrono::milliseconds(200), [this] { return m_stopping || !m_queue.empty(); });
            if (m_queue.empty())
                continue;
            packet = m_queue.front();
            m_queue.pop_front();
        }
        if (!write(packet) && !lost())
            return;
    }

    /* Stopping: a file gets everything still queued, then its index; one
     * stopped before it was opened (a replay save hands over everything at
     * once) is opened now. A file that failed to open returned above. */
    if (!m_context && !m_settings.network && !open())
        return;
    if (m_context && !m_settings.network) {
        std::deque<PacketPtr> rest;
        {
            std::lock_guard lock(m_mutex);
            rest.swap(m_queue);
        }
        for (const PacketPtr &packet : rest)
            if (!write(packet))
                break;
        /* Stopped during a cut: it all stays in this file. */
        std::deque<PacketPtr> cut;
        cut.swap(m_cutVideo);
        for (const PacketPtr &packet : cut)
            if (!writeVideo(packet))
                break;
        flushSplitAudio(INT64_MAX);
    }
    completeFile();
    setState(MuxerState::Stopped);
}

} // namespace flux::broadcaster::media
