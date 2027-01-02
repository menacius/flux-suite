#include "remux.h"

extern "C" {
#include <libavformat/avformat.h>
}

#include <filesystem>
#include <vector>

namespace flux::broadcaster::media {

namespace {

std::string text(int code)
{
    char buffer[AV_ERROR_MAX_STRING_SIZE] = {};
    av_strerror(code, buffer, sizeof(buffer));
    return buffer;
}

std::filesystem::path path_of(const std::string &utf8)
{
    return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
}

bool copy(const std::string &source, const std::string &target, std::string &error,
          const std::function<bool(double)> &progress)
{
    AVFormatContext *in = nullptr, *out = nullptr;
    AVPacket *packet = av_packet_alloc();
    const auto run = [&] {
        int result = avformat_open_input(&in, source.c_str(), nullptr, nullptr);
        if (result >= 0)
            result = avformat_find_stream_info(in, nullptr);
        if (result < 0) {
            error = "Could not read the file: " + text(result);
            return false;
        }
        result = avformat_alloc_output_context2(&out, nullptr, "mp4", target.c_str());
        if (result < 0 || !out) {
            error = text(result);
            return false;
        }
        /* Each stream of the source to its place in the MP4, or -1. */
        std::vector<int> map(in->nb_streams, -1);
        for (unsigned i = 0; i < in->nb_streams; ++i) {
            const AVStream *from = in->streams[i];
            const AVMediaType type = from->codecpar->codec_type;
            if (type != AVMEDIA_TYPE_VIDEO && type != AVMEDIA_TYPE_AUDIO)
                continue;
            AVStream *to = avformat_new_stream(out, nullptr);
            if (!to || (result = avcodec_parameters_copy(to->codecpar, from->codecpar)) < 0) {
                error = text(result);
                return false;
            }
            /* The tag of the source's container is not MP4's; HEVC as
             * players of Apple's want it. */
            to->codecpar->codec_tag =
                from->codecpar->codec_id == AV_CODEC_ID_HEVC ? MKTAG('h', 'v', 'c', '1') : 0;
            to->time_base = from->time_base;
            to->avg_frame_rate = from->avg_frame_rate;
            av_dict_copy(&to->metadata, from->metadata, 0);
            /* MP4 keeps a stream's name as its handler's. */
            if (const AVDictionaryEntry *title = av_dict_get(from->metadata, "title", nullptr, 0))
                av_dict_set(&to->metadata, "handler_name", title->value, 0);
            map[i] = to->index;
        }
        result = avio_open(&out->pb, target.c_str(), AVIO_FLAG_WRITE);
        if (result < 0) {
            error = "Could not create the file: " + text(result);
            return false;
        }
        AVDictionary *options = nullptr;
        av_dict_set(&options, "movflags", "faststart", 0);
        result = avformat_write_header(out, &options);
        av_dict_free(&options);
        if (result < 0) {
            error = "MP4 cannot hold this file: " + text(result);
            return false;
        }
        const std::int64_t size = in->pb ? avio_size(in->pb) : 0;
        for (int count = 0; (result = av_read_frame(in, packet)) >= 0; ++count) {
            if (progress && count % 64 == 0 && !progress(size > 0 ? double(avio_tell(in->pb)) / double(size) : 0.0)) {
                av_packet_unref(packet);
                error = "Stopped";
                return false;
            }
            const int index = packet->stream_index < int(map.size()) ? map[std::size_t(packet->stream_index)] : -1;
            if (index >= 0) {
                av_packet_rescale_ts(packet, in->streams[packet->stream_index]->time_base,
                                     out->streams[index]->time_base);
                packet->stream_index = index;
                packet->pos = -1;
                result = av_interleaved_write_frame(out, packet);
            }
            av_packet_unref(packet);
            if (result < 0) {
                error = "Write failed: " + text(result);
                return false;
            }
        }
        if (result != AVERROR_EOF) {
            error = "Could not read the file: " + text(result);
            return false;
        }
        result = av_write_trailer(out);
        if (result < 0) {
            error = "Write failed: " + text(result);
            return false;
        }
        return true;
    };
    const bool done = run();
    av_packet_free(&packet);
    if (out) {
        if (out->pb)
            avio_closep(&out->pb);
        avformat_free_context(out);
    }
    if (in)
        avformat_close_input(&in);
    return done;
}

} // namespace

bool remux_to_mp4(const std::string &source, const std::string &target, std::string &error,
                  const std::function<bool(double)> &progress)
{
    const std::string partial = target + ".part";
    std::error_code code;
    if (!copy(source, partial, error, progress)) {
        std::filesystem::remove(path_of(partial), code);
        return false;
    }
    std::filesystem::rename(path_of(partial), path_of(target), code);
    if (code) {
        error = "Could not name the file: " + code.message();
        return false;
    }
    return true;
}

} // namespace flux::broadcaster::media
