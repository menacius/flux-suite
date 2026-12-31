#include "subtitle-embedded.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
}

#include <windows.h>

#include <algorithm>
#include <cstring>

namespace flux::broadcaster::engine {

namespace {

constexpr std::size_t kMaxCues = 100000;
/* A picture line that nothing ends stays this long at most. */
constexpr double kMaxShown = 10.0;

const char *format_name(AVCodecID id)
{
    switch (id) {
    case AV_CODEC_ID_SUBRIP: return "SubRip";
    case AV_CODEC_ID_ASS: return "SubStation";
    case AV_CODEC_ID_MOV_TEXT: return "MP4 text";
    case AV_CODEC_ID_WEBVTT: return "WebVTT";
    case AV_CODEC_ID_HDMV_PGS_SUBTITLE: return "PGS";
    case AV_CODEC_ID_DVD_SUBTITLE: return "VobSub";
    case AV_CODEC_ID_DVB_SUBTITLE: return "DVB";
    case AV_CODEC_ID_XSUB: return "XSUB";
    default: return avcodec_get_name(id);
    }
}

std::wstring wide_of(const char *text)
{
    const int length = text ? MultiByteToWideChar(CP_UTF8, 0, text, -1, nullptr, 0) : 0;
    if (length <= 1)
        return {};
    std::wstring wide(std::size_t(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text, -1, wide.data(), length);
    wide.pop_back();
    return wide;
}

bool greek(const std::string &language)
{
    return language == "ell" || language == "gre" || language == "el";
}

SubtitlePicture::Rect rect_of(const AVSubtitleRect &from)
{
    SubtitlePicture::Rect rect{from.x, from.y, from.w, from.h, {}, {}};
    rect.palette.resize(256, 0);
    std::memcpy(rect.palette.data(), from.data[1], std::size_t(std::clamp(from.nb_colors, 0, 256)) * 4);
    for (int y = 0; y < from.h; ++y) {
        const std::uint8_t *row = from.data[0] + std::size_t(y) * std::size_t(from.linesize[0]);
        for (int x = 0; x < from.w;) {
            int count = 1;
            while (x + count < from.w && count < 255 && row[x + count] == row[x])
                ++count;
            rect.runs.push_back(std::uint8_t(count));
            rect.runs.push_back(row[x]);
            x += count;
        }
    }
    return rect;
}

} // namespace

struct EmbeddedSubtitles::State {
    AVFormatContext *format = nullptr;
    AVCodecContext *codec = nullptr;
    AVPacket *packet = nullptr;
    int stream = -1;
    double start = 0; /* the file's first timestamp, seconds */
    const std::atomic<bool> *abort = nullptr;
};

EmbeddedSubtitles::~EmbeddedSubtitles()
{
    close();
}

void EmbeddedSubtitles::close()
{
    if (m_state) {
        avcodec_free_context(&m_state->codec);
        av_packet_free(&m_state->packet);
        avformat_close_input(&m_state->format);
        delete m_state;
        m_state = nullptr;
    }
    m_tracks.clear();
    m_cues.clear();
}

bool EmbeddedSubtitles::open(const std::string &path, const std::atomic<bool> *abort)
{
    close();
    m_state = new State;
    m_state->abort = abort;
    m_state->format = avformat_alloc_context();
    m_state->packet = av_packet_alloc();
    if (!m_state->format || !m_state->packet)
        return false;
    m_state->format->interrupt_callback.opaque = m_state;
    m_state->format->interrupt_callback.callback = [](void *opaque) {
        const auto *abort = static_cast<State *>(opaque)->abort;
        return abort && abort->load() ? 1 : 0;
    };
    if (avformat_open_input(&m_state->format, path.c_str(), nullptr, nullptr) < 0)
        return false;
    AVFormatContext *format = m_state->format;
    bool any = false;
    for (unsigned i = 0; i < format->nb_streams; ++i)
        any = any || format->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_SUBTITLE;
    /* Only a transport or program stream may show its tracks later. */
    const std::string container = format->iformat->name;
    if (!any && container != "mpegts" && container != "mpeg")
        return true;
    if (avformat_find_stream_info(format, nullptr) < 0)
        return false;
    int number = 0;
    for (unsigned i = 0; i < format->nb_streams; ++i) {
        AVStream *stream = format->streams[i];
        stream->discard = AVDISCARD_ALL;
        if (stream->codecpar->codec_type != AVMEDIA_TYPE_SUBTITLE)
            continue;
        ++number;
        const AVCodecDescriptor *descriptor = avcodec_descriptor_get(stream->codecpar->codec_id);
        if (!descriptor || !avcodec_find_decoder(stream->codecpar->codec_id))
            continue;
        EmbeddedSubtitle track;
        track.number = number;
        track.stream = int(i);
        if (const AVDictionaryEntry *language = av_dict_get(stream->metadata, "language", nullptr, 0))
            track.language = language->value;
        if (track.language == "und")
            track.language.clear();
        if (const AVDictionaryEntry *title = av_dict_get(stream->metadata, "title", nullptr, 0))
            track.title = title->value;
        track.format = format_name(stream->codecpar->codec_id);
        track.picture = descriptor->props & AV_CODEC_PROP_BITMAP_SUB;
        track.forced = stream->disposition & AV_DISPOSITION_FORCED;
        track.preferred = stream->disposition & AV_DISPOSITION_DEFAULT;
        m_tracks.push_back(std::move(track));
    }
    m_state->start = format->start_time != AV_NOPTS_VALUE ? double(format->start_time) / AV_TIME_BASE : 0.0;
    return true;
}

int EmbeddedSubtitles::automatic() const
{
    int best = 0, score = -1;
    for (const EmbeddedSubtitle &track : m_tracks) {
        const int mine = (greek(track.language) ? 4 : 0) + (track.forced ? 0 : 2) + (track.preferred ? 1 : 0);
        if (mine > score) {
            best = track.number;
            score = mine;
        }
    }
    return best;
}

bool EmbeddedSubtitles::choose(int number)
{
    const auto found = std::find_if(m_tracks.begin(), m_tracks.end(),
                                    [number](const EmbeddedSubtitle &t) { return t.number == number; });
    if (!m_state || found == m_tracks.end())
        return false;
    AVStream *stream = m_state->format->streams[found->stream];
    const AVCodec *codec = avcodec_find_decoder(stream->codecpar->codec_id);
    avcodec_free_context(&m_state->codec);
    m_state->codec = avcodec_alloc_context3(codec);
    if (!m_state->codec || avcodec_parameters_to_context(m_state->codec, stream->codecpar) < 0)
        return false;
    m_state->codec->pkt_timebase = stream->time_base;
    if (avcodec_open2(m_state->codec, codec, nullptr) < 0)
        return false;
    stream->discard = AVDISCARD_DEFAULT;
    m_state->stream = found->stream;
    m_format = found->format;
    m_picture = found->picture;
    m_cues.clear();
    return true;
}

bool EmbeddedSubtitles::read(int packets)
{
    if (!m_state || !m_state->codec)
        return false;
    for (int i = 0; i < packets; ++i) {
        if (av_read_frame(m_state->format, m_state->packet) < 0)
            return false;
        if (m_state->packet->stream_index == m_state->stream)
            decode();
        av_packet_unref(m_state->packet);
    }
    return true;
}

void EmbeddedSubtitles::decode()
{
    const AVPacket *packet = m_state->packet;
    AVSubtitle subtitle{};
    int got = 0;
    if (avcodec_decode_subtitle2(m_state->codec, &subtitle, &got, m_state->packet) < 0 || !got)
        return;
    const AVStream *stream = m_state->format->streams[m_state->stream];
    double pts = subtitle.pts != AV_NOPTS_VALUE ? double(subtitle.pts) / AV_TIME_BASE
                 : packet->pts != AV_NOPTS_VALUE ? double(packet->pts) * av_q2d(stream->time_base)
                                                 : -1e300;
    pts -= m_state->start;
    const double start = pts + subtitle.start_display_time / 1000.0;
    double end = subtitle.end_display_time > subtitle.start_display_time && subtitle.end_display_time != UINT32_MAX
                     ? pts + subtitle.end_display_time / 1000.0
                 : packet->duration > 0 ? pts + double(packet->duration) * av_q2d(stream->time_base)
                                        : start + kMaxShown;
    if (start >= -1.0 && m_cues.size() < kMaxCues) {
        if (m_picture) {
            /* A new picture, or an empty one, ends the one before it. */
            if (!m_cues.empty() && m_cues.back().end > start)
                m_cues.back().end = std::max(m_cues.back().start, start);
            auto picture = std::make_shared<SubtitlePicture>();
            picture->width = m_state->codec->width;
            picture->height = m_state->codec->height;
            for (unsigned i = 0; i < subtitle.num_rects; ++i) {
                const AVSubtitleRect &rect = *subtitle.rects[i];
                if (rect.type != SUBTITLE_BITMAP || rect.w <= 0 || rect.h <= 0 || rect.w > 8192 || rect.h > 8192)
                    continue;
                picture->rects.push_back(rect_of(rect));
            }
            if (!picture->rects.empty()) {
                SubtitleCue cue;
                cue.start = start;
                cue.end = std::min(end, start + kMaxShown);
                cue.picture = std::move(picture);
                m_cues.push_back(std::move(cue));
            }
        } else {
            for (unsigned i = 0; i < subtitle.num_rects; ++i) {
                const AVSubtitleRect &rect = *subtitle.rects[i];
                /* "ReadOrder,Layer,Style,Name,MarginL,MarginR,MarginV,Effect,Text" */
                std::wstring body = wide_of(rect.ass ? rect.ass : rect.text);
                if (rect.ass) {
                    std::size_t at = 0;
                    for (int comma = 0; comma < 8 && at != std::wstring::npos; ++comma)
                        at = body.find(L',', comma ? at + 1 : 0);
                    body = at == std::wstring::npos ? std::wstring() : body.substr(at + 1);
                }
                SubtitleCue cue = ass_cue(body, std::max(0.0, start), end);
                if (!cue.text.empty())
                    m_cues.push_back(std::move(cue));
            }
        }
    }
    avsubtitle_free(&subtitle);
}

std::shared_ptr<SubtitleTrack> EmbeddedSubtitles::track() const
{
    auto track = std::make_shared<SubtitleTrack>();
    track->segments = m_picture ? m_cues : subtitle_segments(m_cues);
    track->format = m_format;
    return track;
}

} // namespace flux::broadcaster::engine
