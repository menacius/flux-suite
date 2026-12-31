#include "audio-cache.h"

#include "../media/ffmpeg.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace flux::vision {

namespace {

struct Header {
    char magic[8];
    std::int64_t frames;
    std::int64_t peaks;
    std::int64_t reserved[5];
};
static_assert(sizeof(Header) == 64);
constexpr char kMagic[8] = {'F', 'V', 'S', 'N', 'D', '0', '1', 0};

} // namespace

Sound::~Sound() = default;

void Sound::read(std::int64_t from, std::int64_t count, float *out) const
{
    const std::int64_t begin = std::clamp<std::int64_t>(-from, 0, count);
    const std::int64_t end = std::clamp<std::int64_t>(m_frames - from, begin, count);
    std::memset(out, 0, std::size_t(begin) * 2 * sizeof(float));
    if (end > begin)
        std::memcpy(out + begin * 2, m_samples + (from + begin) * 2, std::size_t(end - begin) * 2 * sizeof(float));
    std::memset(out + end * 2, 0, std::size_t(count - end) * 2 * sizeof(float));
}

AudioCache::AudioCache(const QString &folder) : m_folder(folder)
{
    QDir().mkpath(folder);
    for (int i = 0; i < 2; ++i)
        m_threads.emplace_back([this] { run(); });
}

AudioCache::~AudioCache()
{
    {
        std::lock_guard lock(m_mutex);
        m_quit = true;
    }
    m_wake.notify_all();
    m_done.notify_all();
    for (std::thread &thread : m_threads)
        thread.join();
}

QString AudioCache::fileOf(const QString &path) const
{
    const QFileInfo info(path);
    QCryptographicHash hash(QCryptographicHash::Sha1);
    hash.addData(QStringLiteral("%1|%2|%3")
                     .arg(info.absoluteFilePath().toLower())
                     .arg(info.size())
                     .arg(info.lastModified().toMSecsSinceEpoch())
                     .toUtf8());
    return m_folder + QLatin1Char('/') + QString::fromLatin1(hash.result().toHex()) + QStringLiteral(".fvsnd");
}

SoundPtr AudioCache::open(const QString &name) const
{
    auto sound = std::make_shared<Sound>();
    sound->m_file = std::make_unique<QFile>(name);
    if (!sound->m_file->open(QIODevice::ReadOnly) || sound->m_file->size() < qint64(sizeof(Header)))
        return {};
    const uchar *data = sound->m_file->map(0, sound->m_file->size());
    if (!data)
        return {};
    const auto *header = reinterpret_cast<const Header *>(data);
    const std::int64_t samples = header->frames * 2 * std::int64_t(sizeof(float));
    if (std::memcmp(header->magic, kMagic, sizeof kMagic) != 0 || header->frames < 0 || header->peaks < 0 ||
        std::int64_t(sizeof(Header)) + samples + header->peaks * std::int64_t(sizeof(Sound::Peak)) !=
            sound->m_file->size())
        return {};
    sound->m_frames = header->frames;
    sound->m_peakCount = header->peaks;
    sound->m_samples = reinterpret_cast<const float *>(data + sizeof(Header));
    sound->m_peaks = reinterpret_cast<const Sound::Peak *>(data + sizeof(Header) + samples);
    return sound;
}

SoundPtr AudioCache::get(const QString &path)
{
    std::lock_guard lock(m_mutex);
    const auto [at, fresh] = m_items.try_emplace(path);
    if (fresh) {
        m_queue.push_back(path);
        m_wake.notify_one();
    }
    return at->second.sound;
}

SoundPtr AudioCache::wait(const QString &path, QString *error)
{
    get(path);
    std::unique_lock lock(m_mutex);
    m_done.wait(lock, [&] {
        const auto found = m_items.find(path);
        return m_quit || found == m_items.end() || found->second.done;
    });
    const auto found = m_items.find(path);
    if (found == m_items.end())
        return {};
    if (error)
        *error = found->second.error;
    return found->second.sound;
}

void AudioCache::forget(const QString &path)
{
    std::lock_guard lock(m_mutex);
    if (const auto found = m_items.find(path); found != m_items.end() && found->second.done)
        m_items.erase(found);
}

void AudioCache::setReady(std::function<void(const QString &)> ready)
{
    std::lock_guard lock(m_mutex);
    m_ready = std::move(ready);
}

double AudioCache::progress(QString *name) const
{
    std::lock_guard lock(m_mutex);
    if (name)
        *name = m_name;
    return m_making.empty() ? -1 : m_progress;
}

void AudioCache::clean(int days)
{
    const QDateTime before = QDateTime::currentDateTime().addDays(-days);
    for (const QFileInfo &file : QDir(m_folder).entryInfoList({QStringLiteral("*.fvsnd")}, QDir::Files))
        if (std::max(file.lastRead(), file.lastModified()) < before)
            QFile::remove(file.absoluteFilePath());
}

void AudioCache::run()
{
    std::unique_lock lock(m_mutex);
    while (!m_quit) {
        if (m_queue.empty()) {
            m_wake.wait(lock);
            continue;
        }
        const QString path = m_queue.front();
        m_queue.erase(m_queue.begin());
        m_making.insert(path);
        m_name = QFileInfo(path).fileName();
        m_progress = 0;
        lock.unlock();
        const QString file = fileOf(path);
        QString error;
        SoundPtr sound = QFile::exists(file) ? open(file) : nullptr;
        if (!sound && make(path, file, error))
            sound = open(file);
        lock.lock();
        m_making.erase(path);
        Item &item = m_items[path];
        item.sound = sound;
        item.error = error;
        item.done = true;
        const auto ready = m_ready;
        m_done.notify_all();
        if (ready) {
            lock.unlock();
            ready(path);
            lock.lock();
        }
    }
}

bool AudioCache::make(const QString &path, const QString &name, QString &error)
{
    FormatPtr format = open_input(path, &error);
    if (!format)
        return false;
    const AVCodec *decoder = nullptr;
    const int stream = av_find_best_stream(format.get(), AVMEDIA_TYPE_AUDIO, -1, -1, &decoder, 0);
    if (stream < 0 || !decoder) {
        error = QStringLiteral("There is no sound in the file.");
        return false;
    }
    for (unsigned i = 0; i < format->nb_streams; ++i)
        format->streams[i]->discard = int(i) == stream ? AVDISCARD_DEFAULT : AVDISCARD_ALL;
    CodecPtr codec(avcodec_alloc_context3(decoder));
    const AVStream *s = format->streams[stream];
    avcodec_parameters_to_context(codec.get(), s->codecpar);
    codec->pkt_timebase = s->time_base;
    if (const int code = avcodec_open2(codec.get(), decoder, nullptr); code < 0) {
        error = ffmpeg_error(code);
        return false;
    }
    const double zero = format->start_time != AV_NOPTS_VALUE ? double(format->start_time) / AV_TIME_BASE : 0;
    const double length = format->duration > 0 ? double(format->duration) / AV_TIME_BASE : 0;

    /* Under another name until it is whole. */
    const QString part = name + QStringLiteral(".part%1").arg(reinterpret_cast<quintptr>(&format), 0, 16);
    QFile file(part);
    if (!file.open(QIODevice::WriteOnly)) {
        error = file.errorString();
        return false;
    }
    Header header{};
    std::memcpy(header.magic, kMagic, sizeof kMagic);
    file.write(reinterpret_cast<const char *>(&header), sizeof header);

    std::vector<Sound::Peak> peaks;
    float low[2] = {}, high[2] = {};
    int inPeak = 0;
    std::int64_t written = 0;
    bool whole = true;
    const auto write = [&](const float *samples, std::int64_t count) {
        for (std::int64_t i = 0; i < count; ++i) {
            for (int c = 0; c < 2; ++c) {
                const float v = samples[i * 2 + c];
                low[c] = inPeak ? std::min(low[c], v) : v;
                high[c] = inPeak ? std::max(high[c], v) : v;
            }
            if (++inPeak == kPeakFrames) {
                const auto pack = [](float v) { return std::int16_t(std::lround(std::clamp(v, -1.0f, 1.0f) * 32767.0f)); };
                peaks.push_back({{pack(low[0]), pack(low[1])}, {pack(high[0]), pack(high[1])}});
                inPeak = 0;
            }
        }
        whole = whole && file.write(reinterpret_cast<const char *>(samples), count * 8) == count * 8;
        written += count;
    };

    ResamplerPtr resampler;
    AVChannelLayout layout{}, stereo = AV_CHANNEL_LAYOUT_STEREO;
    int rate = 0, sampleFormat = -1;
    std::vector<float> out;
    std::int64_t skip = 0; /* what lies before the file's beginning */
    const auto convert = [&](const AVFrame *frame) {
        if (frame && (!resampler || rate != frame->sample_rate || sampleFormat != frame->format ||
                      av_channel_layout_compare(&layout, &frame->ch_layout) != 0)) {
            rate = frame->sample_rate;
            sampleFormat = frame->format;
            av_channel_layout_uninit(&layout);
            av_channel_layout_copy(&layout, &frame->ch_layout);
            AVChannelLayout in{};
            if (frame->ch_layout.order == AV_CHANNEL_ORDER_UNSPEC)
                av_channel_layout_default(&in, frame->ch_layout.nb_channels);
            else
                av_channel_layout_copy(&in, &frame->ch_layout);
            SwrContext *made = nullptr;
            swr_alloc_set_opts2(&made, &stereo, AV_SAMPLE_FMT_FLT, kSampleRate, &in, AVSampleFormat(frame->format),
                                frame->sample_rate, 0, nullptr);
            av_channel_layout_uninit(&in);
            resampler.reset(made);
            if (!made || swr_init(made) < 0) {
                resampler.reset();
                return;
            }
        }
        if (!resampler)
            return;
        const int room = int(swr_get_out_samples(resampler.get(), frame ? frame->nb_samples : 0));
        if (room <= 0)
            return;
        out.resize(std::size_t(room) * 2);
        std::uint8_t *to = reinterpret_cast<std::uint8_t *>(out.data());
        const int got = swr_convert(resampler.get(), &to, room,
                                    frame ? const_cast<const std::uint8_t **>(frame->extended_data) : nullptr,
                                    frame ? frame->nb_samples : 0);
        if (got <= 0)
            return;
        const std::int64_t cut = std::min<std::int64_t>(skip, got);
        skip -= cut;
        write(out.data() + cut * 2, got - cut);
    };

    FramePtrAv frame(av_frame_alloc());
    PacketPtr packet(av_packet_alloc());
    bool first = true, draining = false;
    int last = -1;
    while (whole) {
        const int got = avcodec_receive_frame(codec.get(), frame.get());
        if (got == AVERROR(EAGAIN) && !draining) {
            {
                std::lock_guard lock(m_mutex);
                if (m_quit) {
                    file.remove();
                    error = QStringLiteral("Stopped.");
                    return false;
                }
            }
            if (av_read_frame(format.get(), packet.get()) < 0) {
                draining = true;
                avcodec_send_packet(codec.get(), nullptr);
                continue;
            }
            if (packet->stream_index == stream)
                avcodec_send_packet(codec.get(), packet.get());
            av_packet_unref(packet.get());
            continue;
        }
        if (got < 0)
            break;
        const std::int64_t pts = frame->best_effort_timestamp;
        if (pts != AV_NOPTS_VALUE) {
            const double at = double(pts) * av_q2d(s->time_base) - zero;
            const std::int64_t due = std::llround(at * kSampleRate);
            const std::int64_t now = written + (resampler ? swr_get_delay(resampler.get(), kSampleRate) : 0) - skip;
            /* Begins later than the picture, or has a hole: silence, so that
             * what follows is at its time. Small steps are rounding. */
            if (first && due < 0) {
                skip = -due;
            } else if (due - now > (first ? 0 : kSampleRate / 20)) {
                std::vector<float> quiet(std::size_t(kSampleRate) * 2, 0.0f);
                for (std::int64_t left = std::min<std::int64_t>(due - now, std::int64_t(kSampleRate) * 86400); left > 0;) {
                    const std::int64_t n = std::min<std::int64_t>(left, kSampleRate);
                    write(quiet.data(), n);
                    left -= n;
                }
            }
            first = false;
            const int percent = length > 0 ? int(at / length * 100) : 0;
            if (percent != last) {
                last = percent;
                std::lock_guard lock(m_mutex);
                m_progress = std::clamp(percent / 100.0, 0.0, 1.0);
            }
        }
        convert(frame.get());
        av_frame_unref(frame.get());
    }
    convert(nullptr);
    av_channel_layout_uninit(&layout);
    if (inPeak) {
        const std::vector<float> quiet(std::size_t(kPeakFrames - inPeak) * 2, 0.0f);
        write(quiet.data(), kPeakFrames - inPeak);
    }
    header.frames = written;
    header.peaks = std::int64_t(peaks.size());
    const qint64 bytes = qint64(peaks.size() * sizeof(Sound::Peak));
    whole = whole && file.write(reinterpret_cast<const char *>(peaks.data()), bytes) == bytes && file.seek(0) &&
            file.write(reinterpret_cast<const char *>(&header), sizeof header) == sizeof header && file.flush();
    if (!whole)
        error = file.errorString();
    file.close();
    if (!whole || (!QFile::exists(name) && !file.rename(name))) {
        QFile::remove(part);
        return false;
    }
    QFile::remove(part);
    return true;
}

} // namespace flux::vision
