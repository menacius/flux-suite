#include "ffmpeg.h"

#include <cmath>

namespace flux::vision {

QString ffmpeg_error(int code)
{
    char text[AV_ERROR_MAX_STRING_SIZE] = {};
    av_strerror(code, text, sizeof text);
    return QString::fromUtf8(text);
}

FormatPtr open_input(const QString &path, QString *error)
{
    AVFormatContext *raw = nullptr;
    int code = avformat_open_input(&raw, path.toUtf8().constData(), nullptr, nullptr);
    FormatPtr format(raw);
    if (code >= 0)
        code = avformat_find_stream_info(format.get(), nullptr);
    if (code < 0) {
        if (error)
            *error = ffmpeg_error(code);
        return {};
    }
    return format;
}

int stream_rotation(const AVStream *stream)
{
    const AVPacketSideData *side = av_packet_side_data_get(
        stream->codecpar->coded_side_data, stream->codecpar->nb_coded_side_data, AV_PKT_DATA_DISPLAYMATRIX);
    if (!side || side->size < 9 * sizeof(int32_t))
        return 0;
    const double turn = -av_display_rotation_get(reinterpret_cast<const int32_t *>(side->data));
    if (std::isnan(turn))
        return 0;
    return (int(std::lround(turn / 90.0)) * 90 % 360 + 360) % 360;
}

} // namespace flux::vision
