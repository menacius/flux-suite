#include "audio-cache.h"

#include "../media/ffmpeg.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <optional>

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

/* The names given here (pictures too) and by TitleSounds, whole or half made: the folder may
 * be one the user chose, with other things in it. */
QFileInfoList files_in(const QString &folder, bool titles, bool parts)
{
    static const QRegularExpression sound(QStringLiteral("^([0-9a-f]{40}\\.fvsnd|thumb-[0-9a-f]{40}\\.jpg)$"));
    static const QRegularExpression title(QStringLiteral("^title-[0-9a-f]{40}\\.wav$"));
    static const QRegularExpression part(
        QStringLiteral("^([0-9a-f]{40}\\.fvsnd\\.part[0-9a-f]+|title-[0-9a-f]{40}\\.wav\\.part)$"));
    QFileInfoList found;
    for (const QFileInfo &file : QDir(folder).entryInfoList(QDir::Files))
        if (sound.match(file.fileName()).hasMatch() || (titles && title.match(file.fileName()).hasMatch()) ||
            (parts && part.match(file.fileName()).hasMatch()))
            found << file;
    return found;
}

struct Part {
    QString path;
    int stream = -1, pair = 0; /* stream below 0: the main one, as stereo */
};
Part part_of(const QString &key)
{
    const qsizetype bar = key.indexOf(QLatin1Char('|')); /* no file can have it in its name */
    if (bar < 0)
        return {key};
    const QStringList numbers = key.mid(bar + 1).split(QLatin1Char('.'));
    return {key.left(bar), numbers.value(0).toInt(), numbers.value(1).toInt()};
}
int stream_of(const AVFormatContext *format, int sound)
{
    for (unsigned i = 0; i < format->nb_streams; ++i)
        if (format->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO && sound-- == 0)
            return int(i);
    return -1;
}
/* Two channels that are all of the main sound are what is kept for the file. */
QString whole_of(const QString &key)
{
    const Part part = part_of(key);
    if (part.stream < 0 || part.pair)
        return key;
    const FormatPtr format = open_input(part.path, nullptr);
    if (!format)
        return key;
    const int main = av_find_best_stream(format.get(), AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    return main >= 0 && main == stream_of(format.get(), part.stream) && format->streams[main]->codecpar->ch_layout.nb_channels == 2
               ? part.path : key;
}

} // namespace

/* What is read of a sound that is still being made: from the half made file,
 * through a handle of its own, until the whole one takes its place. */
struct Sound::Live {
    std::mutex mutex;
    QFile file;
    std::int64_t frames = 0;
    std::vector<Peak> peaks;
    SoundPtr whole;
};

Sound::Sound() = default;
Sound::~Sound() = default;

bool Sound::range(std::int64_t from, std::int64_t to, std::int64_t step, int low[2], int high[2]) const
{
    const auto look = [&](const Peak *peaks, std::int64_t count) {
        for (std::int64_t i = std::max<std::int64_t>(0, from); i < std::min(count, to); i += step)
            for (int c = 0; c < 2; ++c) {
                low[c] = std::min(low[c], int(peaks[i].low[c]));
                high[c] = std::max(high[c], int(peaks[i].high[c]));
            }
        return from < count;
    };
    if (!m_live)
        return look(m_peaks, m_peakCount);
    std::lock_guard lock(m_live->mutex);
    return m_live->whole ? m_live->whole->range(from, to, step, low, high)
                         : look(m_live->peaks.data(), std::int64_t(m_live->peaks.size()));
}

void Sound::read(std::int64_t from, std::int64_t count, float *out) const
{
    std::unique_lock<std::mutex> lock;
    std::int64_t frames = m_frames;
    if (m_live) {
        lock = std::unique_lock(m_live->mutex);
        if (const SoundPtr whole = m_live->whole) {
            lock.unlock();
            whole->read(from, count, out);
            return;
        }
        frames = m_live->file.isOpen() ? m_live->frames : 0;
    }
    const std::int64_t begin = std::clamp<std::int64_t>(-from, 0, count);
    const std::int64_t end = std::clamp<std::int64_t>(frames - from, begin, count);
    std::memset(out, 0, std::size_t(begin) * 2 * sizeof(float));
    if (m_live && end > begin) {
        const qint64 bytes = (end - begin) * 8;
        char *to = reinterpret_cast<char *>(out + begin * 2);
        const qint64 got = m_live->file.seek(qint64(sizeof(Header)) + (from + begin) * 8) ? std::max<qint64>(0, m_live->file.read(to, bytes)) : 0;
        std::memset(to + got, 0, std::size_t(bytes - got));
    } else if (end > begin)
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

QString AudioCache::fileOf(const QString &key) const
{
    const Part part = part_of(key);
    const QFileInfo info(part.path);
    QCryptographicHash hash(QCryptographicHash::Sha1);
    hash.addData(QStringLiteral("%1|%2|%3")
                     .arg(info.absoluteFilePath().toLower())
                     .arg(info.size())
                     .arg(info.lastModified().toMSecsSinceEpoch())
                     .toUtf8());
    if (part.stream >= 0)
        hash.addData(QStringLiteral("|%1.%2").arg(part.stream).arg(part.pair).toUtf8());
    return folder() + QLatin1Char('/') + QString::fromLatin1(hash.result().toHex()) + QStringLiteral(".fvsnd");
}

SoundPtr AudioCache::open(const QString &name) const
{
    /* When it was last used, for what goes first: Windows does not always
     * keep the time of the last reading. */
    if (QFile used(name); used.open(QIODevice::ReadWrite | QIODevice::ExistingOnly))
        used.setFileTime(QDateTime::currentDateTime(), QFileDevice::FileModificationTime);
    const std::shared_ptr<Sound> sound(new Sound);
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

SoundPtr AudioCache::get(const QString &path, bool soon)
{
    std::lock_guard lock(m_mutex);
    const auto [at, fresh] = m_items.try_emplace(path);
    if (fresh) {
        m_queue.insert(soon ? m_queue.begin() : m_queue.end(), path);
        m_wake.notify_one();
    } else if (soon && !at->second.done) {
        if (const auto found = std::find(m_queue.begin(), m_queue.end(), path); found != m_queue.end())
            std::rotate(m_queue.begin(), found, found + 1);
    }
    return at->second.sound;
}

SoundPtr AudioCache::wait(const QString &path, QString *error, const Waiting &waiting)
{
    get(path);
    std::unique_lock lock(m_mutex);
    ++m_waiting;
    const auto there = [&] {
        const auto found = m_items.find(path);
        return m_quit || found == m_items.end() || found->second.done;
    };
    if (!waiting)
        m_done.wait(lock, there);
    else
        while (!m_done.wait_for(lock, std::chrono::milliseconds(150), there)) {
            const auto making = m_making.find(path);
            const double at = making == m_making.end() ? 0 : making->second;
            lock.unlock();
            const bool on = waiting(path, at);
            lock.lock();
            if (!on)
                break;
        }
    --m_waiting;
    const auto found = m_items.find(path);
    if (found == m_items.end())
        return {};
    if (error)
        *error = found->second.error;
    return found->second.sound;
}

QString AudioCache::folder() const
{
    std::lock_guard lock(m_mutex);
    return m_folder;
}

void AudioCache::setFolder(const QString &folder)
{
    QDir().mkpath(folder);
    std::lock_guard lock(m_mutex);
    m_folder = folder;
}

void AudioCache::forget(const QString &path)
{
    std::lock_guard lock(m_mutex);
    std::erase_if(m_items, [&](const auto &item) { return item.second.done && part_of(item.first).path == path; });
}

void AudioCache::setReady(std::function<void(const QString &)> ready)
{
    std::lock_guard lock(m_mutex);
    m_ready = std::move(ready);
}

AudioCache::Reading AudioCache::reading() const
{
    std::lock_guard lock(m_mutex);
    Reading now;
    now.left = int(m_queue.size() + m_making.size());
    for (const auto &[key, progress] : m_making) {
        now.progress += progress;
        now.name = QFileInfo(part_of(key).path).fileName();
        now.files.emplace_back(now.name, progress);
    }
    for (std::size_t i = 0; i < std::min<std::size_t>(m_queue.size(), 4); ++i)
        now.next.push_back(QFileInfo(part_of(m_queue[i]).path).fileName());
    return now;
}

void AudioCache::clean(int days)
{
    const QDateTime before = QDateTime::currentDateTime().addDays(-days);
    const QDateTime yesterday = QDateTime::currentDateTime().addDays(-1);
    for (const QFileInfo &file : files_in(folder(), true, true)) {
        const bool half = file.fileName().contains(QLatin1String(".part"));
        if (std::max(file.lastRead(), file.lastModified()) < (half ? yesterday : before))
            QFile::remove(file.absoluteFilePath());
    }
}

void AudioCache::setLimit(qint64 bytes, bool titles)
{
    m_limit = bytes;
    if (bytes > 0)
        trim(bytes, titles);
}

void AudioCache::clear() { trim(0, false); }

void AudioCache::release()
{
    std::lock_guard lock(m_mutex);
    if (m_waiting == 0)
        std::erase_if(m_items, [](const auto &item) { return item.second.done; });
}

qint64 AudioCache::sizeOf(const QString &folder)
{
    qint64 sum = 0;
    for (const QFileInfo &file : files_in(folder, true, true))
        sum += file.size();
    return sum;
}

QString AudioCache::pictureFile(const QString &folder, const QByteArray &of)
{
    return folder + QStringLiteral("/thumb-") +
           QString::fromLatin1(QCryptographicHash::hash(of, QCryptographicHash::Sha1).toHex()) + QStringLiteral(".jpg");
}

void AudioCache::empty(const QString &folder)
{
    for (const QFileInfo &file : files_in(folder, true, true))
        QFile::remove(file.absoluteFilePath());
}

void AudioCache::trim(qint64 limit, bool titles) const
{
    const QString folder = this->folder();
    qint64 sum = sizeOf(folder);
    if (sum <= limit)
        return;
    QFileInfoList files = files_in(folder, titles, false);
    std::sort(files.begin(), files.end(),
              [](const QFileInfo &a, const QFileInfo &b) { return a.lastModified() < b.lastModified(); });
    for (const QFileInfo &file : files) {
        if (sum <= limit)
            break;
        /* One that is open, here or in the renderer, cannot be deleted. */
        if (QFile::remove(file.absoluteFilePath()))
            sum -= file.size();
    }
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
        m_making[path] = 0;
        lock.unlock();
        const QString whole = whole_of(path), file = fileOf(whole);
        QString error;
        SoundPtr sound = QFile::exists(file) ? open(file) : nullptr;
        if (!sound && make(whole, file, path, error)) {
            sound = open(file);
            if (const qint64 limit = m_limit; limit > 0)
                trim(limit, false);
        }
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

bool AudioCache::make(const QString &key, const QString &name, const QString &asked, QString &error)
{
    const Part wanted = part_of(key);
    FormatPtr format = open_input(wanted.path, &error);
    if (!format)
        return false;
    const AVCodec *decoder = nullptr;
    const int stream = wanted.stream < 0 ? av_find_best_stream(format.get(), AVMEDIA_TYPE_AUDIO, -1, -1, &decoder, 0)
                                         : stream_of(format.get(), wanted.stream);
    if (wanted.stream >= 0 && stream >= 0)
        decoder = avcodec_find_decoder(format->streams[stream]->codecpar->codec_id);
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

    /* What is there of it can be heard already. */
    const std::shared_ptr<Sound> growing(new Sound);
    growing->m_live = std::make_unique<Sound::Live>();
    Sound::Live &live = *growing->m_live;
    live.file.setFileName(part);
    /* Nothing may hold the file when it gets its name, or goes. */
    struct Closed {
        Sound::Live &live;
        ~Closed()
        {
            std::lock_guard lock(live.mutex);
            live.file.close();
        }
    };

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
        /* A second at a time, and the first of it at once. */
        if (written - live.frames < (live.frames ? kSampleRate : kSampleRate / 4) || !whole || !file.flush())
            return;
        const bool begins = !live.file.isOpen();
        {
            std::lock_guard lock(live.mutex);
            if (begins && !live.file.open(QIODevice::ReadOnly | QIODevice::Unbuffered))
                return;
            live.peaks.insert(live.peaks.end(), peaks.begin() + std::ptrdiff_t(live.peaks.size()), peaks.end());
            live.frames = written;
        }
        if (begins) {
            std::lock_guard lock(m_mutex);
            if (const auto item = m_items.find(asked); item != m_items.end() && !item->second.done)
                item->second.sound = growing;
        }
    };

    ResamplerPtr resampler;
    AVChannelLayout layout{}, stereo = AV_CHANNEL_LAYOUT_STEREO;
    int rate = 0, sampleFormat = -1, channels = 2;
    std::vector<float> out, both;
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
            /* Chosen channels come out as they are, each by itself. */
            channels = wanted.stream < 0 ? 2 : in.nb_channels;
            SwrContext *made = nullptr;
            swr_alloc_set_opts2(&made, wanted.stream < 0 ? &stereo : &in, AV_SAMPLE_FMT_FLT, kSampleRate, &in, AVSampleFormat(frame->format),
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
        out.resize(std::size_t(room) * std::size_t(channels));
        std::uint8_t *to = reinterpret_cast<std::uint8_t *>(out.data());
        const int got = swr_convert(resampler.get(), &to, room,
                                    frame ? const_cast<const std::uint8_t **>(frame->extended_data) : nullptr,
                                    frame ? frame->nb_samples : 0);
        if (got <= 0)
            return;
        const std::int64_t cut = std::min<std::int64_t>(skip, got);
        skip -= cut;
        if (wanted.stream < 0) {
            write(out.data() + cut * 2, got - cut);
            return;
        }
        both.assign(std::size_t(got) * 2, 0.0f);
        for (int c = 0; c < 2; ++c)
            if (const int from = wanted.pair * 2 + c; from < channels)
                for (std::size_t i = 0; i < std::size_t(got); ++i)
                    both[i * 2 + std::size_t(c)] = out[i * std::size_t(channels) + std::size_t(from)];
        write(both.data() + cut * 2, got - cut);
    };

    std::optional<Closed> closed(std::in_place, live);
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
                    closed.reset();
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
                for (auto &[what, progress] : m_making)
                    if (what == key || part_of(what).path == key)
                        progress = std::clamp(percent / 100.0, 0.0, 1.0);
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
    closed.reset();
    {
        /* Whoever is listening waits these few moments, then has the whole. */
        std::lock_guard lock(live.mutex);
        whole = whole && (QFile::exists(name) || file.rename(name));
        if (whole)
            live.whole = open(name);
    }
    QFile::remove(part);
    return whole;
}

} // namespace flux::vision
