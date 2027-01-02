#include "frame-reader.h"

#include "ffmpeg.h"

#include "engine/sources/source.h"

#include <algorithm>
#include <cmath>

namespace flux::vision {

namespace {

constexpr std::size_t kCacheBytes = std::size_t(192) << 20;

/* One D3D11 device for every decoder of the program. */
AVBufferRef *shared_device()
{
    static AVBufferRef *device = [] {
        AVBufferRef *ref = nullptr;
        if (av_hwdevice_ctx_create(&ref, AV_HWDEVICE_TYPE_D3D11VA, nullptr, nullptr, 0) < 0)
            return static_cast<AVBufferRef *>(nullptr);
        return ref;
    }();
    return device;
}

AVPixelFormat pick_format(AVCodecContext *, const AVPixelFormat *formats)
{
    for (const AVPixelFormat *f = formats; *f != AV_PIX_FMT_NONE; ++f)
        if (*f == AV_PIX_FMT_D3D11)
            return *f;
    /* The driver cannot: the first one in system memory. */
    for (const AVPixelFormat *f = formats; *f != AV_PIX_FMT_NONE; ++f)
        if (const AVPixFmtDescriptor *d = av_pix_fmt_desc_get(*f); d && !(d->flags & AV_PIX_FMT_FLAG_HWACCEL))
            return *f;
    return AV_PIX_FMT_NONE;
}

/* A quarter turn (or two, three) of a picture whose pixels are `bytes` big. */
template <int Bytes>
void turn(const std::uint8_t *from, int width, int height, std::uint8_t *to, int degrees)
{
    const int out = degrees == 180 ? width : height;
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            int tx = width - 1 - x, ty = height - 1 - y;
            if (degrees == 90)
                tx = height - 1 - y, ty = x;
            else if (degrees == 270)
                tx = y, ty = width - 1 - x;
            std::memcpy(to + (std::size_t(ty) * out + tx) * Bytes, from + (std::size_t(y) * width + x) * Bytes, Bytes);
        }
}

void turn_frame(VideoFrame &frame, int degrees)
{
    if (!degrees)
        return;
    std::vector<std::uint8_t> out(frame.data.size());
    const int w = int(frame.width), h = int(frame.height);
    const std::uint8_t *from = frame.data.data();
    switch (frame.format) {
    case DXGI_FORMAT_NV12:
        turn<1>(from, w, h, out.data(), degrees);
        turn<2>(from + std::size_t(w) * h, w / 2, h / 2, out.data() + std::size_t(w) * h, degrees);
        break;
    case DXGI_FORMAT_P010:
        turn<2>(from, w, h, out.data(), degrees);
        turn<4>(from + std::size_t(w) * h * 2, w / 2, h / 2, out.data() + std::size_t(w) * h * 2, degrees);
        break;
    case DXGI_FORMAT_R16G16B16A16_UNORM: turn<8>(from, w, h, out.data(), degrees); break;
    default: turn<4>(from, w, h, out.data(), degrees); break;
    }
    frame.data = std::move(out);
    if (degrees != 180)
        std::swap(frame.width, frame.height);
}

} // namespace

std::uint64_t next_frame_serial()
{
    static std::atomic<std::uint64_t> serial{1};
    return serial.fetch_add(1);
}

/* The file, on the reader's thread. */
struct FrameReader::Decoder {
    FormatPtr format;
    CodecPtr codec;
    FramePtrAv frame{av_frame_alloc()}, moved{av_frame_alloc()};
    PacketPtr packet{av_packet_alloc()};
    ScalerPtr scaler;
    AVPixelFormat scalerFrom = AV_PIX_FMT_NONE;
    int stream = -1, degrees = 0;
    double zero = 0;     /* the file's first moment, in stream seconds */
    double length = 0.04; /* of a picture, when nothing says */
    bool draining = false, hardware = false;
    double passing = -1e9; /* what nothing is made from is left out up to there */

    bool open(const QString &path, bool wantHardware, QString &error)
    {
        format = open_input(path, &error);
        if (!format)
            return false;
        const AVCodec *decoder = nullptr;
        stream = av_find_best_stream(format.get(), AVMEDIA_TYPE_VIDEO, -1, -1, &decoder, 0);
        if (stream < 0 || !decoder) {
            error = QStringLiteral("There is no picture in the file.");
            return false;
        }
        for (unsigned i = 0; i < format->nb_streams; ++i)
            format->streams[i]->discard = int(i) == stream ? AVDISCARD_DEFAULT : AVDISCARD_ALL;
        const AVStream *s = format->streams[stream];
        /* The native decoder of VP8 and VP9 drops their alpha. */
        if (const AVDictionaryEntry *alpha = av_dict_get(s->metadata, "alpha_mode", nullptr, 0);
            alpha && QByteArray(alpha->value) == "1") {
            wantHardware = false;
            if (const AVCodec *lib = avcodec_find_decoder_by_name(
                    s->codecpar->codec_id == AV_CODEC_ID_VP9 ? "libvpx-vp9" : "libvpx"))
                decoder = lib;
        }
        codec.reset(avcodec_alloc_context3(decoder));
        avcodec_parameters_to_context(codec.get(), s->codecpar);
        codec->pkt_timebase = s->time_base;
        codec->thread_count = 0;
        const AVPixFmtDescriptor *desc = av_pix_fmt_desc_get(AVPixelFormat(s->codecpar->format));
        const bool plain = desc && desc->log2_chroma_w == 1 && desc->log2_chroma_h == 1;
        hardware = false;
        if (wantHardware && plain && std::max(s->codecpar->width, s->codecpar->height) >= 1280 &&
            (decoder->id == AV_CODEC_ID_H264 || decoder->id == AV_CODEC_ID_HEVC || decoder->id == AV_CODEC_ID_VP9 ||
             decoder->id == AV_CODEC_ID_AV1)) {
            /* The native AV1 decoder is hardware only; the default is dav1d. */
            for (int i = 0;; ++i) {
                const AVCodecHWConfig *config = avcodec_get_hw_config(decoder, i);
                if (!config)
                    break;
                if (config->device_type == AV_HWDEVICE_TYPE_D3D11VA &&
                    (config->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX) && shared_device()) {
                    codec->hw_device_ctx = av_buffer_ref(shared_device());
                    codec->get_format = pick_format;
                    codec->extra_hw_frames = 4;
                    hardware = true;
                    break;
                }
            }
        }
        if (const int code = avcodec_open2(codec.get(), decoder, nullptr); code < 0) {
            error = ffmpeg_error(code);
            return false;
        }
        if (format->start_time != AV_NOPTS_VALUE)
            zero = double(format->start_time) / AV_TIME_BASE;
        const AVRational rate = av_guess_frame_rate(format.get(), format->streams[stream], nullptr);
        if (rate.num > 0 && rate.den > 0)
            length = av_q2d(av_inv_q(rate));
        degrees = stream_rotation(s);
        return true;
    }

    double aspect() const
    {
        const AVRational sar = av_guess_sample_aspect_ratio(format.get(), format->streams[stream], nullptr);
        double a = sar.num > 0 && sar.den > 0 ? av_q2d(sar) : 1.0;
        return degrees % 180 ? 1.0 / a : a;
    }

    void seek(double time)
    {
        const AVStream *s = format->streams[stream];
        const std::int64_t at = std::int64_t(std::floor((std::max(0.0, time) + zero) / av_q2d(s->time_base)));
        if (time <= 0 || av_seek_frame(format.get(), stream, at, AVSEEK_FLAG_BACKWARD) < 0)
            if (av_seek_frame(format.get(), stream, s->start_time != AV_NOPTS_VALUE ? s->start_time : 0,
                              AVSEEK_FLAG_BACKWARD) < 0)
                avformat_seek_file(format.get(), -1, INT64_MIN, 0, INT64_MAX, AVSEEK_FLAG_BYTE);
        avcodec_flush_buffers(codec.get());
        draining = false;
    }

    /* The next picture, in `frame`: 1; 0 at the end; below 0 an error. */
    int next()
    {
        for (int bad = 0;;) {
            const int got = avcodec_receive_frame(codec.get(), frame.get());
            if (got >= 0)
                return 1;
            if (got == AVERROR_EOF)
                return 0;
            if (got != AVERROR(EAGAIN))
                return got;
            const int read = draining ? AVERROR_EOF : av_read_frame(format.get(), packet.get());
            if (read < 0) {
                if (draining)
                    return 0;
                draining = true;
                avcodec_send_packet(codec.get(), nullptr);
                continue;
            }
            int sent = 0;
            if (packet->stream_index == stream) {
                const double at = packet->pts == AV_NOPTS_VALUE
                                      ? 1e9 : double(packet->pts) * av_q2d(format->streams[stream]->time_base) - zero;
                codec->skip_frame = at < passing ? AVDISCARD_NONREF : AVDISCARD_DEFAULT;
                sent = avcodec_send_packet(codec.get(), packet.get());
            }
            av_packet_unref(packet.get());
            /* A damaged piece is passed over; a file of nothing else is not. */
            if (sent < 0 && sent != AVERROR(EAGAIN) && ++bad > 200)
                return sent;
        }
    }

    double time() const
    {
        const std::int64_t pts = frame->best_effort_timestamp != AV_NOPTS_VALUE ? frame->best_effort_timestamp : frame->pts;
        return pts == AV_NOPTS_VALUE ? NAN : double(pts) * av_q2d(format->streams[stream]->time_base) - zero;
    }

    FramePtr convert(double at)
    {
        using namespace broadcaster::engine;
        AVFrame *from = frame.get();
        if (from->format == AV_PIX_FMT_D3D11) {
            av_frame_unref(moved.get());
            if (av_hwframe_transfer_data(moved.get(), from, 0) < 0)
                return {};
            av_frame_copy_props(moved.get(), from);
            from = moved.get();
        }
        const AVPixelFormat source = AVPixelFormat(from->format);
        const AVPixFmtDescriptor *desc = av_pix_fmt_desc_get(source);
        if (!desc || from->width < 2 || from->height < 2)
            return {};
        const bool rgb = (desc->flags & AV_PIX_FMT_FLAG_RGB) || (desc->flags & AV_PIX_FMT_FLAG_PAL);
        const bool alpha = (desc->flags & AV_PIX_FMT_FLAG_ALPHA) || (desc->flags & AV_PIX_FMT_FLAG_PAL);
        const bool deep = desc->comp[0].depth > 8;
        const bool hdr = from->color_trc == AVCOL_TRC_SMPTE2084 || from->color_trc == AVCOL_TRC_ARIB_STD_B67;
        const bool full444 = !rgb && desc->log2_chroma_w == 0 && desc->nb_components > 2 && !hdr;

        auto out = std::make_shared<VideoFrame>();
        AVPixelFormat target;
        if (rgb || alpha || full444) {
            target = deep || full444 ? AV_PIX_FMT_RGBA64LE : AV_PIX_FMT_RGBA;
            out->format = deep || full444 ? DXGI_FORMAT_R16G16B16A16_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM;
            out->opaque = !alpha;
        } else {
            target = deep ? AV_PIX_FMT_P010LE : AV_PIX_FMT_NV12;
            out->format = deep ? DXGI_FORMAT_P010 : DXGI_FORMAT_NV12;
        }
        /* The planes are halved: whole pairs only. */
        const bool planes = target == AV_PIX_FMT_P010LE || target == AV_PIX_FMT_NV12;
        const int width = planes ? from->width & ~1 : from->width, height = planes ? from->height & ~1 : from->height;
        out->width = std::uint32_t(width);
        out->height = std::uint32_t(height);
        out->time = at;
        out->serial = next_frame_serial();
        const bool range = from->color_range == AVCOL_RANGE_JPEG || source == AV_PIX_FMT_YUVJ420P ||
                           source == AV_PIX_FMT_YUVJ422P || source == AV_PIX_FMT_YUVJ444P;
        const bool sd = from->colorspace == AVCOL_SPC_SMPTE170M || from->colorspace == AVCOL_SPC_BT470BG ||
                        (from->colorspace == AVCOL_SPC_UNSPECIFIED && from->height <= 576);
        const bool wide = from->colorspace == AVCOL_SPC_BT2020_NCL || from->colorspace == AVCOL_SPC_BT2020_CL;
        if (planes)
            out->yuv = (range ? kYuvFullRange : 0) | (wide ? kYuvBt2020 : sd ? kYuvBt601 : 0) |
                       (from->color_trc == AVCOL_TRC_SMPTE2084      ? kYuvPq
                        : from->color_trc == AVCOL_TRC_ARIB_STD_B67 ? kYuvHlg
                                                                    : 0);
        const int depth = target == AV_PIX_FMT_P010LE ? 2 : 1;
        const std::size_t luma = std::size_t(width) * height * depth;
        out->data.resize(planes ? luma + luma / 2
                                : std::size_t(width) * height * (target == AV_PIX_FMT_RGBA64LE ? 8 : 4));
        std::uint8_t *to[4] = {out->data.data(), planes ? out->data.data() + luma : nullptr, nullptr, nullptr};
        const int stride = planes ? width * depth : width * (target == AV_PIX_FMT_RGBA64LE ? 8 : 4);
        const int strides[4] = {stride, planes ? stride : 0, 0, 0};
        if (source == target) {
            for (int plane = 0; plane < (planes ? 2 : 1); ++plane)
                for (int y = 0; y < (plane ? height / 2 : height); ++y)
                    std::memcpy(to[plane] + std::size_t(y) * stride,
                                from->data[plane] + std::ptrdiff_t(y) * from->linesize[plane], std::size_t(stride));
        } else {
            scaler.reset(sws_getCachedContext(scaler.release(), width, height, source, width, height, target,
                                              SWS_BILINEAR | SWS_ACCURATE_RND | SWS_FULL_CHR_H_INT, nullptr, nullptr,
                                              nullptr));
            if (!scaler)
                return {};
            const int *matrix = sws_getCoefficients(wide ? SWS_CS_BT2020 : sd ? SWS_CS_ITU601 : SWS_CS_ITU709);
            sws_setColorspaceDetails(scaler.get(), matrix, range, matrix, planes ? range : 1, 0, 1 << 16, 1 << 16);
            if (sws_scale(scaler.get(), from->data, from->linesize, 0, height, to, strides) <= 0)
                return {};
        }
        turn_frame(*out, degrees);
        return out;
    }
};

FrameReader::FrameReader(const QString &path, bool hardware)
    : m_path(path), m_hardware(hardware), m_thread([this] { run(); })
{
}

FrameReader::~FrameReader()
{
    {
        std::lock_guard lock(m_mutex);
        m_quit = true;
    }
    m_wake.notify_all();
    m_done.notify_all();
    m_thread.join();
}

QString FrameReader::error() const
{
    std::lock_guard lock(m_mutex);
    return m_error;
}

const FrameReader::Cached *FrameReader::find(double time) const
{
    if (m_cache.empty())
        return nullptr;
    /* Times come from frames of a sequence: half a millisecond is rounding. */
    constexpr double kSlack = 0.0005;
    for (const Cached &c : m_cache)
        if (time + kSlack >= c.frame->time && time + kSlack < c.end)
            return &c;
    if (m_ended && time + kSlack >= m_cache.back().end)
        return &m_cache.back();
    /* Before the first picture there is: it. */
    if (m_cache.front().frame->time <= 0.0 + kSlack && time < m_cache.front().frame->time)
        return &m_cache.front();
    return nullptr;
}

/* With the mutex held. A jump (a small picture, a scrub) wants that place only;
 * the next one near it is playing, stepping or an export. */
void FrameReader::aim(double time, bool backwards)
{
    if (const double by = std::abs(time - m_target); by > 1e-6)
        m_follow = m_asked && by < 0.3;
    m_target = time;
    m_backwards = backwards;
    m_asked = true;
    m_wake.notify_all();
}

FramePtr FrameReader::frame(double time, bool wait, bool backwards)
{
    std::unique_lock lock(m_mutex);
    aim(time, backwards);
    if (const Cached *c = find(time))
        return c->frame;
    if (wait) {
        m_done.wait(lock, [&] { return m_quit || m_failed || find(m_target); });
        if (const Cached *c = find(time))
            return c->frame;
    }
    const Cached *nearest = nullptr;
    for (const Cached &c : m_cache)
        if (!nearest || std::abs(c.frame->time - time) < std::abs(nearest->frame->time - time))
            nearest = &c;
    return nearest ? nearest->frame : nullptr;
}

bool FrameReader::ready(double time)
{
    std::lock_guard lock(m_mutex);
    return m_failed || find(time);
}

void FrameReader::prepare(double time, bool backwards)
{
    std::lock_guard lock(m_mutex);
    aim(time, backwards);
}

/* With the mutex held: the pictures furthest from where it is read go. */
void FrameReader::trim()
{
    while (m_cache.size() > m_keep) {
        const bool frontIsBehind = m_cache.front().end <= m_target;
        const bool backIsAhead = m_cache.back().frame->time > m_target;
        if (frontIsBehind && (!backIsAhead || !m_backwards)) {
            m_cache.pop_front();
        } else if (backIsAhead) {
            m_cache.pop_back();
            m_ended = false;
        } else {
            break;
        }
    }
}

void FrameReader::run()
{
    Decoder decoder;
    QString error;
    bool opened = decoder.open(m_path, m_hardware, error);
    if (!opened && m_hardware) {
        decoder = {};
        opened = decoder.open(m_path, false, error);
    }
    if (opened)
        m_aspect = decoder.aspect();
    /* Where the decoder stands: the end of the last picture it gave. */
    double at = -1;
    bool placed = false;
    FramePtr pending; /* decoded; its end is when the next one starts */
    int softened = 0;

    std::unique_lock lock(m_mutex);
    if (!opened) {
        m_failed = true;
        m_error = error;
        m_done.notify_all();
        return;
    }
    while (!m_quit) {
        const double target = m_target;
        const bool covered = find(target) != nullptr;
        const std::size_t ahead = m_follow ? std::max<std::size_t>(2, m_keep / 2) : 2;
        std::size_t have = 0;
        for (const Cached &c : m_cache)
            have += c.frame->time > target;
        if (!m_asked || (covered && (m_backwards || m_ended || have >= ahead))) {
            /* Reading back: the group before the one there is, in time. */
            const bool earlier = m_asked && covered && m_backwards && m_cache.front().frame->time > 0.001 &&
                                 target - m_cache.front().frame->time < 3 * decoder.length;
            if (!earlier) {
                m_wake.wait(lock);
                continue;
            }
        }
        /* Go on from where the decoder is, or start again nearer. */
        double goal = target;
        bool seek = false;
        if (!covered) {
            const double from = m_cache.empty() ? at : m_cache.back().end;
            seek = !placed || m_ended || target < (m_cache.empty() ? from : m_cache.front().frame->time) ||
                   target > from + 2.0;
        } else if (m_backwards) {
            goal = std::max(0.0, m_cache.front().frame->time - 0.5 * decoder.length);
            seek = true;
        }
        std::deque<Cached> kept;
        if (seek) {
            if (covered)
                kept = m_cache;
            m_cache.clear();
            m_ended = false;
        }
        lock.unlock();

        /* After a seek: every picture from the key picture to the goal, the
         * last ones of them kept. */
        std::deque<Cached> run;
        bool ended = false, failed = false;
        if (seek) {
            pending.reset();
            decoder.passing = goal - decoder.length * double(m_keep) - 0.5;
            double back = 0;
            for (int attempt = 0; attempt < 8; ++attempt) {
                decoder.seek(goal - back);
                const int got = decoder.next();
                const double first = got > 0 ? decoder.time() : NAN;
                if (got < 0) {
                    failed = true;
                    break;
                }
                if (got > 0 && (std::isnan(first) || first <= goal + 0.0005 || goal - back <= 0)) {
                    failed = false;
                    pending = decoder.convert(std::isnan(first) ? 0 : first);
                    failed = !pending;
                    break;
                }
                back = back ? back * 3 : 0.5;
                failed = true;
            }
            placed = !failed;
        }
        while (!failed) {
            const int got = decoder.next();
            if (got < 0) {
                failed = true;
                break;
            }
            double time = got > 0 ? decoder.time() : 0;
            if (got > 0 && std::isnan(time))
                time = pending ? pending->time + decoder.length : 0;
            /* A picture out of order (a damaged file) is not shown. */
            if (got > 0 && pending && time <= pending->time)
                continue;
            if (pending) {
                run.push_back({pending, got > 0 ? time : pending->time + decoder.length});
                while (run.size() > m_keep)
                    run.pop_front();
            }
            at = got > 0 ? time : at;
            /* Not converted while it is only passed over on the way. */
            if (got > 0) {
                const bool passed = seek && time + decoder.length * double(m_keep) < goal;
                if (passed) {
                    auto empty = std::make_shared<VideoFrame>();
                    empty->time = time;
                    pending = empty;
                } else {
                    pending = decoder.convert(time);
                    if (!pending) {
                        failed = true;
                        break;
                    }
                }
            } else {
                pending.reset();
                ended = true;
                break;
            }
            if (!run.empty() && (!seek || run.back().end > goal + 0.0005))
                break;
        }
        while (!run.empty() && run.front().frame->data.empty())
            run.pop_front();
        if (failed && decoder.hardware && softened++ == 0) {
            /* The card gave up: the same again without it. */
            QString why;
            Decoder soft;
            if (soft.open(m_path, false, why)) {
                decoder = std::move(soft);
                placed = false;
                pending.reset();
                lock.lock();
                m_cache.clear();
                continue;
            }
        }

        lock.lock();
        if (!m_cache.empty() && !run.empty() && std::abs(m_cache.back().end - run.front().frame->time) > 0.0005)
            m_cache.clear();
        for (Cached &c : run)
            m_cache.push_back(std::move(c));
        if (!kept.empty()) {
            /* What was there goes on after the group just read. */
            const double end = m_cache.empty() ? 0 : m_cache.back().end;
            if (!m_cache.empty() && std::abs(kept.front().frame->time - end) < 1.5 * decoder.length) {
                m_cache.back().end = kept.front().frame->time;
                for (Cached &c : kept)
                    m_cache.push_back(std::move(c));
                m_ended = false;
            } else if (m_cache.empty()) {
                m_cache = std::move(kept);
            }
            placed = false; /* the decoder is not at the cache's end */
        } else {
            m_ended = ended;
        }
        if (failed) {
            if (m_cache.empty()) {
                m_failed = true;
                m_error = QStringLiteral("The picture could not be decoded.");
                m_done.notify_all();
                return;
            }
            m_ended = true; /* what comes after cannot be read: the last one holds */
        }
        if (!m_cache.empty()) {
            const std::size_t bytes = std::max<std::size_t>(1, m_cache.back().frame->data.size());
            m_keep = std::clamp<std::size_t>(kCacheBytes / bytes, 6, 48);
        }
        const double last = m_cache.empty() ? 0 : m_cache.back().end;
        trim();
        /* Trimmed from the far end: the decoder is further on than the cache. */
        if (!m_cache.empty() && m_cache.back().end != last)
            placed = false;
        m_done.notify_all();
        if (seek && covered && m_backwards && m_cache.front().frame->time > 0.001 && failed)
            m_wake.wait(lock);
    }
}

} // namespace flux::vision
