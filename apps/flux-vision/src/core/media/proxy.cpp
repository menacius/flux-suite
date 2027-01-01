#include "proxy.h"

#include "ffmpeg.h"
#include "frame-reader.h"

#include "engine/sources/source.h"

#include <QCoreApplication>
#include <QFile>

#include <algorithm>
#include <cmath>

namespace flux::vision {

namespace {
struct OutputFree {
    void operator()(AVFormatContext *f) const
    {
        if (f->pb)
            avio_closep(&f->pb);
        avformat_free_context(f);
    }
};
} // namespace

bool make_proxy(const QString &path, const QString &to, int height, double fps, double duration, const Watch &watch, QString *error)
{
    const auto fail = [&](const QString &why) {
        if (error)
            *error = why;
        QFile::remove(to);
        return false;
    };
    FrameReader reader(path);
    fps = fps > 0 ? fps : 25;
    FramePtr frame = reader.frame(0, true);
    if (!frame)
        return fail(reader.error());
    AVPixelFormat from = AV_PIX_FMT_NONE;
    switch (frame->format) {
    case DXGI_FORMAT_NV12: from = AV_PIX_FMT_NV12; break;
    case DXGI_FORMAT_P010: from = AV_PIX_FMT_P010; break;
    case DXGI_FORMAT_R8G8B8A8_UNORM: from = AV_PIX_FMT_RGBA; break;
    case DXGI_FORMAT_B8G8R8A8_UNORM: from = AV_PIX_FMT_BGRA; break;
    default: return fail(QCoreApplication::translate("Proxy", "Files of this kind are not copied."));
    }
    if (frame->yuv & (broadcaster::engine::kYuvPq | broadcaster::engine::kYuvHlg | broadcaster::engine::kYuvBt2020))
        return fail(QCoreApplication::translate("Proxy", "HDR videos have no proxies: their colours would change."));
    const bool planes = from == AV_PIX_FMT_NV12 || from == AV_PIX_FMT_P010;
    const int deep = from == AV_PIX_FMT_P010 ? 2 : 1;
    const int w = int(frame->width), h = int(frame->height), tall = std::min(h, height) & ~1;
    const int wide = std::max(2, int(std::lround(double(w) * tall / h)) & ~1);

    AVFormatContext *raw = nullptr;
    const QByteArray name = to.toUtf8();
    if (avformat_alloc_output_context2(&raw, nullptr, "mov", name.constData()) < 0)
        return fail(QStringLiteral("mov"));
    std::unique_ptr<AVFormatContext, OutputFree> out(raw);
    const AVCodec *codec = avcodec_find_encoder(AV_CODEC_ID_MJPEG);
    AVStream *stream = codec ? avformat_new_stream(out.get(), codec) : nullptr;
    if (!stream)
        return fail(QStringLiteral("mjpeg"));
    CodecPtr encoder(avcodec_alloc_context3(codec));
    encoder->width = wide;
    encoder->height = tall;
    encoder->pix_fmt = AV_PIX_FMT_YUV420P;
    encoder->color_range = AVCOL_RANGE_JPEG;
    encoder->colorspace = AVCOL_SPC_SMPTE170M;
    encoder->time_base = {1, 90000};
    encoder->flags |= AV_CODEC_FLAG_QSCALE;
    encoder->global_quality = FF_QP2LAMBDA * 4;
    encoder->thread_count = 4;
    if (out->oformat->flags & AVFMT_GLOBALHEADER)
        encoder->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    if (avcodec_open2(encoder.get(), codec, nullptr) < 0)
        return fail(QStringLiteral("mjpeg"));
    avcodec_parameters_from_context(stream->codecpar, encoder.get());
    stream->time_base = encoder->time_base;
    stream->avg_frame_rate = av_d2q(fps, 60000);
    if (avio_open(&out->pb, name.constData(), AVIO_FLAG_WRITE) < 0 || avformat_write_header(out.get(), nullptr) < 0)
        return fail(QCoreApplication::translate("Proxy", "The copy could not be written."));

    std::unique_ptr<SwsContext, ScalerFree> scaler(
        sws_getContext(w, h, from, wide, tall, AV_PIX_FMT_YUV420P, SWS_AREA, nullptr, nullptr, nullptr));
    if (!scaler)
        return fail(QStringLiteral("swscale"));
    const bool full = !planes || (frame->yuv & broadcaster::engine::kYuvFullRange);
    const int matrix = frame->yuv & broadcaster::engine::kYuvBt601 ? SWS_CS_ITU601 : SWS_CS_ITU709;
    sws_setColorspaceDetails(scaler.get(), sws_getCoefficients(matrix), full, sws_getCoefficients(SWS_CS_ITU601), 1, 0, 1 << 16, 1 << 16);
    FramePtrAv shrunk(av_frame_alloc());
    shrunk->format = AV_PIX_FMT_YUV420P;
    shrunk->width = wide;
    shrunk->height = tall;
    shrunk->color_range = AVCOL_RANGE_JPEG;
    shrunk->colorspace = AVCOL_SPC_SMPTE170M;
    shrunk->quality = encoder->global_quality;
    if (av_frame_get_buffer(shrunk.get(), 0) < 0)
        return fail(QStringLiteral("memory"));
    PacketPtr packet(av_packet_alloc());
    const auto drain = [&] {
        while (avcodec_receive_packet(encoder.get(), packet.get()) == 0) {
            packet->stream_index = stream->index;
            av_packet_rescale_ts(packet.get(), encoder->time_base, stream->time_base);
            if (av_interleaved_write_frame(out.get(), packet.get()) < 0)
                return false;
        }
        return true;
    };
    std::uint64_t serial = 0;
    std::int64_t last = -1;
    for (qint64 i = 0; (i + 0.5) / fps < duration; ++i) {
        if (watch.stopped())
            return fail({});
        frame = reader.frame((i + 0.5) / fps, true);
        if (!frame)
            break;
        if (frame->serial == serial || int(frame->width) != w || int(frame->height) != h)
            continue;
        serial = frame->serial;
        const std::uint8_t *data[4] = {frame->data.data(), planes ? frame->data.data() + std::size_t(w) * h * deep : nullptr};
        const int stride[4] = {planes ? w * deep : w * 4, planes ? (w + 1) / 2 * 2 * deep : 0};
        if (av_frame_make_writable(shrunk.get()) < 0)
            return fail(QStringLiteral("memory"));
        sws_scale(scaler.get(), data, stride, 0, h, shrunk->data, shrunk->linesize);
        shrunk->pts = std::max<std::int64_t>(last + 1, std::llround(frame->time * 90000));
        last = shrunk->pts;
        if (avcodec_send_frame(encoder.get(), shrunk.get()) < 0 || !drain())
            return fail(QCoreApplication::translate("Proxy", "The copy could not be written."));
        if (i % 25 == 0)
            watch.say((i / fps) / std::max(0.001, duration));
    }
    avcodec_send_frame(encoder.get(), nullptr);
    if (!drain() || av_write_trailer(out.get()) < 0)
        return fail(QCoreApplication::translate("Proxy", "The copy could not be written."));
    return true;
}

} // namespace flux::vision
