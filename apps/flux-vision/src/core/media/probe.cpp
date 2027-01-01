#include "probe.h"

#include "ffmpeg.h"

#include <QDateTime>
#include <QHash>
#include <QMutex>
#include <QDeadlineTimer>
#include <QFileInfo>
#include <QImageReader>
#include <QLocale>

#include <cmath>

namespace flux::vision {

namespace {

const QStringList kVideo{QStringLiteral("mp4"), QStringLiteral("mov"), QStringLiteral("mkv"), QStringLiteral("mxf"),
                         QStringLiteral("avi"), QStringLiteral("ts"),  QStringLiteral("mts"), QStringLiteral("m2ts"),
                         QStringLiteral("m4v"), QStringLiteral("webm"), QStringLiteral("wmv"), QStringLiteral("flv"),
                         QStringLiteral("mpg"), QStringLiteral("mpeg"), QStringLiteral("vob"), QStringLiteral("3gp"),
                         QStringLiteral("gif")};
const QStringList kAudio{QStringLiteral("wav"), QStringLiteral("mp3"), QStringLiteral("aac"), QStringLiteral("m4a"),
                         QStringLiteral("flac"), QStringLiteral("ogg"), QStringLiteral("opus"), QStringLiteral("aif"),
                         QStringLiteral("aiff"), QStringLiteral("wma")};
const QStringList kStill{QStringLiteral("png"), QStringLiteral("jpg"), QStringLiteral("jpeg"), QStringLiteral("bmp"),
                         QStringLiteral("tif"), QStringLiteral("tiff"), QStringLiteral("webp"), QStringLiteral("svg")};

} // namespace

QStringList media_patterns()
{
    QStringList list;
    for (const QStringList &group : {kVideo, kAudio, kStill})
        for (const QString &suffix : group)
            list << QStringLiteral("*.") + suffix;
    return list;
}

bool is_still_suffix(const QString &suffix) { return kStill.contains(suffix.toLower()); }

QList<SoundStream> sound_streams(const QString &path)
{
    QList<SoundStream> list;
    FormatPtr format = open_input(path, nullptr);
    if (!format)
        return list;
    const int main = av_find_best_stream(format.get(), AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    for (unsigned i = 0; i < format->nb_streams; ++i) {
        const AVStream *stream = format->streams[i];
        if (stream->codecpar->codec_type != AVMEDIA_TYPE_AUDIO)
            continue;
        SoundStream sound;
        const AVChannelLayout &layout = stream->codecpar->ch_layout;
        sound.channels = layout.nb_channels;
        sound.main = int(i) == main;
        const auto tag = [&](const char *name) {
            const AVDictionaryEntry *entry = av_dict_get(stream->metadata, name, nullptr, 0);
            return entry ? QString::fromUtf8(entry->value) : QString();
        };
        sound.title = tag("title");
        sound.language = tag("language");
        if (sound.language == QLatin1String("und"))
            sound.language.clear();
        for (int c = 0; c < layout.nb_channels; ++c) {
            char name[32] = {};
            const AVChannel channel = av_channel_layout_channel_from_index(&layout, unsigned(c));
            if (channel == AV_CHAN_NONE || av_channel_name(name, sizeof name, channel) < 0)
                name[0] = 0;
            sound.names << QString::fromLatin1(name);
        }
        list << sound;
    }
    return list;
}

QList<SoundStream> known_streams(const QString &path)
{
    struct Known {
        QDateTime written;
        qint64 size = 0;
        QList<SoundStream> streams;
        QDeadlineTimer good;
    };
    /* Asked for every block of sound: whether the file is still the same is
     * looked at now and then only. Of a file on a network each look takes
     * longer than mixing the block. */
    constexpr int kGoodMs = 3000;
    static QMutex mutex;
    static QHash<QString, Known> known;
    {
        const QMutexLocker lock(&mutex);
        if (const auto it = known.constFind(path); it != known.cend() && !it->good.hasExpired())
            return it->streams;
    }
    const QFileInfo file(path);
    const QDateTime written = file.lastModified();
    {
        const QMutexLocker lock(&mutex);
        if (const auto it = known.find(path); it != known.end() && it->written == written && it->size == file.size()) {
            it->good.setRemainingTime(kGoodMs);
            return it->streams;
        }
    }
    const QList<SoundStream> streams = sound_streams(path);
    const QMutexLocker lock(&mutex);
    known.insert(path, {written, file.size(), streams, QDeadlineTimer(kGoodMs)});
    return streams;
}

ChannelMap fitting_channels(const ChannelMap &map, const QString &path)
{
    if (!map.set)
        return map;
    const QList<SoundStream> streams = known_streams(path);
    ChannelMap fit;
    for (int side = 0; side < 2; ++side)
        for (ChannelRef ref : map.sides[side]) {
            const int there = ref.stream < streams.size() ? streams[ref.stream].channels : 0;
            if (there == 1)
                ref.channel = 0;
            if (ref.channel < there && !fit.sides[side].contains(ref))
                fit.sides[side].append(ref);
        }
    fit.set = !fit.sides[0].isEmpty() || !fit.sides[1].isEmpty();
    return fit;
}

bool probe_media(const QString &path, MediaItem &item, QString *error)
{
    const QFileInfo file(path);
    item.path = file.absoluteFilePath();
    if (item.name.isEmpty())
        item.name = file.fileName();
    if (is_still_suffix(file.suffix())) {
        QImageReader reader(item.path);
        reader.setAutoTransform(true);
        QSize size = reader.size();
        if (reader.transformation() & QImageIOHandler::TransformationRotate90)
            size.transpose();
        if (!size.isValid() || size.isEmpty()) {
            if (error)
                *error = reader.errorString();
            return false;
        }
        item.kind = MediaKind::Image;
        item.width = size.width();
        item.height = size.height();
        item.video = true;
        item.audio = false;
        item.duration = 0;
        item.info = QStringLiteral("%1 %2×%3").arg(file.suffix().toUpper()).arg(size.width()).arg(size.height());
        return true;
    }

    FormatPtr format = open_input(item.path, error);
    if (!format)
        return false;
    item.kind = MediaKind::File;
    item.video = item.audio = false;
    item.start = -1;
    QStringList info;
    const int video = av_find_best_stream(format.get(), AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    const int audio = av_find_best_stream(format.get(), AVMEDIA_TYPE_AUDIO, -1, video, nullptr, 0);
    if (video >= 0 && !(format->streams[video]->disposition & AV_DISPOSITION_ATTACHED_PIC)) {
        const AVStream *stream = format->streams[video];
        const AVCodecParameters *par = stream->codecpar;
        item.video = par->width > 0 && par->height > 0;
        item.width = par->width;
        item.height = par->height;
        /* Pixels that are not square, and pictures kept on their side. */
        const AVRational sar = av_guess_sample_aspect_ratio(format.get(), format->streams[video], nullptr);
        if (sar.num > 0 && sar.den > 0 && sar.num != sar.den)
            item.width = int(std::lround(double(item.width) * sar.num / sar.den));
        if (stream_rotation(stream) % 180)
            std::swap(item.width, item.height);
        const AVRational rate = av_guess_frame_rate(format.get(), format->streams[video], nullptr);
        item.fps = rate.num > 0 && rate.den > 0 ? av_q2d(rate) : 25.0;
        info << QString::fromLatin1(avcodec_get_name(par->codec_id)).toUpper()
             << QStringLiteral("%1×%2").arg(item.width).arg(item.height)
             << QStringLiteral("%1 fps").arg(QString::number(std::round(item.fps * 100) / 100));
        if (const AVPixFmtDescriptor *desc = av_pix_fmt_desc_get(AVPixelFormat(par->format)); desc && desc->comp[0].depth > 8)
            info << QStringLiteral("%1-bit").arg(desc->comp[0].depth);
        if (par->color_trc == AVCOL_TRC_SMPTE2084)
            info << QStringLiteral("HDR PQ");
        else if (par->color_trc == AVCOL_TRC_ARIB_STD_B67)
            info << QStringLiteral("HDR HLG");
    }
    if (audio >= 0) {
        const AVCodecParameters *par = format->streams[audio]->codecpar;
        item.audio = par->ch_layout.nb_channels > 0;
        info << QString::fromLatin1(avcodec_get_name(par->codec_id)).toUpper()
             << QStringLiteral("%1 kHz").arg(QString::number(par->sample_rate / 1000.0))
             << (par->ch_layout.nb_channels == 1   ? QStringLiteral("mono")
                 : par->ch_layout.nb_channels == 2 ? QStringLiteral("stereo")
                                                   : QStringLiteral("%1 ch").arg(par->ch_layout.nb_channels));
    }
    if (!item.video && !item.audio) {
        if (error)
            *error = QStringLiteral("There is no picture or sound in the file.");
        return false;
    }
    double duration = format->duration > 0 ? double(format->duration) / AV_TIME_BASE : 0;
    if (video >= 0 && item.video) {
        const AVStream *stream = format->streams[video];
        /* The picture's own length: a longer sound does not add frames. */
        if (stream->duration > 0)
            duration = item.audio ? std::max(double(stream->duration) * av_q2d(stream->time_base), 0.0)
                                  : double(stream->duration) * av_q2d(stream->time_base);
        else if (stream->nb_frames > 0 && item.fps > 0)
            duration = double(stream->nb_frames) / item.fps;
    }
    item.duration = std::max(duration, 0.04);
    /* The timecode the camera wrote. */
    const AVDictionaryEntry *code = av_dict_get(format->metadata, "timecode", nullptr, 0);
    for (unsigned i = 0; !code && i < format->nb_streams; ++i)
        code = av_dict_get(format->streams[i]->metadata, "timecode", nullptr, 0);
    if (code && item.fps > 0) {
        const Rate rate = Rate::of(item.fps);
        if (const qint64 frame = parse_timecode(QString::fromUtf8(code->value), rate, 0); frame >= 0)
            item.start = rate.seconds(frame);
    }
    item.info = info.join(QStringLiteral(" · "));
    return true;
}

} // namespace flux::vision
