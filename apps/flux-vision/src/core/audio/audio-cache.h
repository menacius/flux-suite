#pragma once

/* The sound of every media file as 48 kHz stereo floats, on disk and mapped
 * into memory: any place of it can be read at once, and any speed. Made once
 * for each file, in the background, with the peaks the timeline draws.
 *
 * The files are named after what they were made of (path, size, time of last
 * change), so a file that changed is read anew. */

#include <QString>
#include <QStringList>

#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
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

private:
    friend class AudioCache;
    std::unique_ptr<QFile> m_file;
    const float *m_samples = nullptr;
    const Peak *m_peaks = nullptr;
    std::int64_t m_frames = 0, m_peakCount = 0;
};
using SoundPtr = std::shared_ptr<const Sound>;

class AudioCache {
public:
    explicit AudioCache(const QString &folder);
    ~AudioCache();

    /* Any thread. Null while it is made (it is asked for by this), and for a
     * file without sound. */
    SoundPtr get(const QString &path);
    /* Until it is there; null when it cannot be. */
    SoundPtr wait(const QString &path, QString *error = nullptr);
    /* A file that changed under the same name is looked at again. */
    void forget(const QString &path);

    /* Called on the worker's thread when one is there, or failed. */
    void setReady(std::function<void(const QString &path)> ready);
    /* What is being made: 0 to 1, or below 0 when nothing is. */
    double progress(QString *name = nullptr) const;
    /* Deletes files not used for so many days. */
    void clean(int days);

private:
    struct Item {
        SoundPtr sound;
        bool done = false;
        QString error;
    };
    void run();
    SoundPtr open(const QString &file) const;
    bool make(const QString &path, const QString &file, QString &error);
    QString fileOf(const QString &path) const;

    const QString m_folder;
    mutable std::mutex m_mutex;
    std::condition_variable m_wake, m_done;
    std::map<QString, Item> m_items;
    std::vector<QString> m_queue;
    std::set<QString> m_making;
    std::function<void(const QString &)> m_ready;
    double m_progress = -1;
    QString m_name;
    bool m_quit = false;
    std::vector<std::thread> m_threads;
};

} // namespace flux::vision
