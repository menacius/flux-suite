#pragma once

/* VST3 effects as audio filters of the mixer channels. A plugin's instance
 * belongs to one filter of one channel (owner and the filter's number), so
 * it keeps its state while the chain around it is made again. Instances are
 * made, released and shown on the UI thread; they process on the audio
 * thread. Built without the VST3 SDK, nothing is found and filters pass
 * the sound through. */

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace flux::broadcaster::media {

struct Vst3Class {
    std::string id; /* the class's 32 hex digits */
    std::string name;
    std::string vendor;
    std::string version;
};

/* Whether the SDK was there when this was built. */
bool vst3_available();

/* The audio effects (not instruments) in a .vst3 file or folder. Loads it:
 * run for unknown files in a process of their own (they may crash). */
std::vector<Vst3Class> vst3_probe(const std::string &path);

class Vst3Plugin {
public:
    virtual ~Vst3Plugin() = default;
    /* Stereo interleaved, at most kAudioBlock frames. key: the sidechain's
     * sound, or null. */
    virtual void process(float *samples, std::uint32_t frames, const float *key) = 0;
    /* Whether the sidechain input is in use (UI thread). */
    virtual void useSidechain(bool on) = 0;
};

/* The instance of a filter, made when there is none yet; null when the
 * plugin cannot be loaded. state: as vst3_take_changes() gave it, or empty. */
std::shared_ptr<Vst3Plugin> vst3_acquire(const std::string &owner, std::uint64_t uid, const std::string &path,
                                         const std::string &classId, const std::string &state);
/* Where a filter finds its instance: vst3_acquire(), or what was set here (a
 * program whose mixer is not on the UI thread). */
using Vst3Finder = std::function<std::shared_ptr<Vst3Plugin>(const std::string &owner, std::uint64_t uid, const std::string &path,
                                                             const std::string &classId, const std::string &state)>;
void vst3_set_finder(Vst3Finder finder);
std::shared_ptr<Vst3Plugin> vst3_find(const std::string &owner, std::uint64_t uid, const std::string &path,
                                      const std::string &classId, const std::string &state);
/* Once per mixed block: an instance asked twice in one block (the chain it
 * fades from and the new one) processes once. */
void vst3_next_block();

/* UI thread from here on. Releases the instances no chain holds. */
void vst3_collect();
/* The plugin's own window, over `parent` (an HWND); false: it has none or
 * the plugin is not loaded. */
bool vst3_open_editor(const std::string &owner, std::uint64_t uid, void *parent, const std::string &title);
bool vst3_editor_open(const std::string &owner, std::uint64_t uid);
/* The settings of an instance; empty: there is none. */
std::string vst3_state(const std::string &owner, std::uint64_t uid);
void vst3_set_state(const std::string &owner, std::uint64_t uid, const std::string &state);
/* The states of the plugins changed in their windows since the last call. */
struct Vst3Change {
    std::string owner;
    std::uint64_t uid = 0;
    std::string state;
};
std::vector<Vst3Change> vst3_take_changes();
/* Gives a plugin's state to the instances of the same filter under
 * `owner`/... (the master's, one for each mix that needs its own). */
void vst3_share_state(const std::string &owner, std::uint64_t uid, const std::string &state);
/* Closes every window and releases every instance (before quitting). */
void vst3_shutdown();

} // namespace flux::broadcaster::media
