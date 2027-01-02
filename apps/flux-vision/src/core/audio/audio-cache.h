#pragma once

/* The sound of every media file as 48 kHz stereo floats, on disk and mapped
 * into memory: any place of it can be read at once, and any speed. Made once
 * for each file, in the background, with the peaks the timeline draws.
 *
 * The files are named after what they were made of (path, size, time of last
 * change), so a file that changed is read anew. */

#include <QString>
#include <QStringList>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

class QFile;

namespace flux::vision {

inline constexpr int kSampleRate = 48000;
inline constexpr int kPeakFrames = 256; /* samples in a peak */

class Sound {
public:
    ~Sound();
    std::int64_t frames() const { return m_frames; }
    /* Interleaved; what is outside the sound is silence. */
    void read(std::int64_t from, std::int64_t count, float *out) const;
    const float *data() const { return m_samples; }
    /* min and max of the left, then of the right channel, in 1/32767. */
    struct Peak {
        std::int16_t low[2], high[2];
    };
    const Peak *peaks() const { return m_peaks; }
    std::int64_t peakCount() const { return m_peakCount; }
    /* The lowest and highest of both channels among the peaks from there to
     * there, looking at every so many; false past the end of what there is. */
    bool range(std::int64_t from, std::int64_t to, std::int64_t step, int low[2], int high[2]) const;
    /* Still being read: what is there so far can be heard and drawn, the rest
     * is silence. frames, data and peaks are for a whole one only. */
    bool growing() const { return m_live != nullptr; }

private:
    friend class AudioCache;
    struct Live;
    Sound();
    std::unique_ptr<Live> m_live;
    std::unique_ptr<QFile> m_file;
    const float *m_samples = nullptr;
    const Peak *m_peaks = nullptr;
    std::int64_t m_frames = 0, m_peakCount = 0;
};
using SoundPtr = std::shared_ptr<const Sound>;

class AudioCache {
public:
    /* A file's sound has a path. Two channels of one of its sound streams, as
     * they are recorded (2n and 2n+1), have this in its place. */
    static QString pairOf(const QString &path, int stream, int channel)
    {
        return QStringLiteral("%1|%2.%3").arg(path).arg(stream).arg(channel / 2);
    }

    explicit AudioCache(const QString &folder);
    ~AudioCache();

    /* Any thread. Asks for it when it is not there: null at first, then what
     * has been read of it so far (growing), then all of it. Null for a file
     * without sound. soon: before the others, as it is being listened to. */
    SoundPtr get(const QString &path, bool soon = false);
    /* Told now and then how far the one waited for is, 0 to 1. False: waits
     * no longer, for what there is by then or null. */
    using Waiting = std::function<bool(const QString &path, double progress)>;
    /* Until it is there; null when it cannot be. */
    SoundPtr wait(const QString &path, QString *error = nullptr, const Waiting &waiting = {});
    /* A file that changed under the same name is looked at again. */
    void forget(const QString &path);

    /* Called on the worker's thread when one is there, or failed. */
    void setReady(std::function<void(const QString &path)> ready);
    /* What is being read: how many files are left, how far those now read are
     * together (0 to 1 for each), and the name of one. */
    struct Reading {
        int left = 0;
        double progress = 0;
        QString name;
        std::vector<std::pair<QString, double>> files; /* those now read */
        std::vector<QString> next;                     /* the first of those that wait */
    };
    Reading reading() const;
    /* Deletes files not used for so many days, and what a crash left half made. */
    void clean(int days);
    /* The most the folder may hold, in bytes (0: no limit). From now on, what
     * was used longest ago goes when there is more. What is in use stays, so
     * one big project may need more than the limit. titles: also the sounds of
     * graphics, which only may go before any is used. */
    void setLimit(qint64 bytes, bool titles = false);
    /* Everything not in use goes. */
    void clear();
    /* No longer keeps the sounds asked for up to now in use: another project. */
    void release();
    qint64 size() const { return sizeOf(folder()); }
    /* Where those made from now on go; what is open stays where it is. */
    void setFolder(const QString &folder);
    QString folder() const;

    static qint64 sizeOf(const QString &folder);
    /* A small picture of a video kept in the same folder, under the same
     * limit: "thumb-<40 hex digits>.jpg". */
    static QString pictureFile(const QString &folder, const QByteArray &of);
    /* A folder no longer used: deletes the cache's own files in it, only. */
    static void empty(const QString &folder);

private:
    struct Item {
        SoundPtr sound; /* while it is made: what there is of it */
        bool done = false;
        QString error;
    };
    void run();
    void trim(qint64 limit, bool titles) const;
    SoundPtr open(const QString &file) const;
    bool make(const QString &key, const QString &file, const QString &asked, QString &error);
    QString fileOf(const QString &key) const;

    QString m_folder;
    mutable std::mutex m_mutex;
    std::condition_variable m_wake, m_done;
    std::map<QString, Item> m_items;
    std::vector<QString> m_queue;
    std::map<QString, double> m_making; /* how far each is */
    std::function<void(const QString &)> m_ready;
    bool m_quit = false;
    int m_waiting = 0;
    std::atomic<qint64> m_limit = 0;
    std::vector<std::thread> m_threads;
};

} // namespace flux::vision
