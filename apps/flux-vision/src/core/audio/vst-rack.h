#pragma once

/* The VST3 effects of the project at work. Plugins want to be made, shown and
 * let go on the interface's thread, while the mixers run on others: a mixer
 * that needs one asks here, lets the sound go by until it is there, and takes
 * it up then. In a program without an interface (the export's renderer) none
 * of this is in the way: each is made where it is asked for.
 *
 * An instance belongs to one effect of one place ("clip 12", "track 3",
 * "master <sequence>", with the path of nested sequences before the number);
 * what its settings are is in the project, in the effect's "state". */

#include "../model/project.h"

#include "engine/media/vst3-host.h"

#include <QObject>

#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace flux::vision {

class VstRack {
public:
    static VstRack &instance();

    /* The interface's thread: from now on they are made on it. */
    void open();
    /* Closes their windows and lets them all go. No mixer may be running. */
    void shut();
    /* No more are made, so that no mixer waits for one: before shut(). */
    void halt() { m_open = false; }
    bool opened() const { return m_open.load(); }

    /* ---- the mixers ---- */
    /* Whether it is still to be made. */
    bool coming(const std::string &owner, std::uint64_t effect) const;
    /* Changes when one has been made. */
    std::uint64_t arrivals() const { return m_arrivals.load(); }
    /* Lets go of those of a mixer that ends: all whose place starts so. */
    void release(const std::string &start);

    /* ---- the interface's thread ---- */
    /* Its own window; false when it has none or did not start. */
    bool show(const std::string &owner, const Effect &effect, void *parent, const QString &title);
    /* Made before it is needed. */
    void want(const std::string &owner, const Effect &effect);
    /* As the project is now: settings undone go back into the plugins, and
     * those of effects that are gone are let go. */
    void follow(const Project &project);
    /* What was changed in their windows since the last time. */
    struct Change {
        std::string place; /* without the path: "clip 12" */
        qint64 effect = 0;
        QString state;
    };
    std::vector<Change> changes();
    /* Lets go of those not asked for in the last so many calls of this. */
    void tidy(int calls);

private:
    using Key = std::pair<std::string, std::uint64_t>;
    struct Held {
        std::shared_ptr<broadcaster::media::Vst3Plugin> plugin; /* null: coming, or it did not start */
        std::string path, kind;
        std::string given;          /* the project's settings it has */
        std::string state, initial; /* as it gives them itself: now, and at first without any */
        bool coming = true;
        int idle = 0;
    };
    std::shared_ptr<broadcaster::media::Vst3Plugin> find(const std::string &owner, std::uint64_t effect, const std::string &path,
                                                         const std::string &kind, const std::string &state);
    void make(const Key &key);
    void collect();

    QObject m_home;
    mutable std::mutex m_mutex;
    std::map<Key, Held> m_held;
    std::atomic<std::uint64_t> m_arrivals{0};
    std::atomic<bool> m_open{false};
    bool m_set = false;
};

} // namespace flux::vision
