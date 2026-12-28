#pragma once

/* A Flux Motion title, rendered by the title server (see motion-link.h).
 *
 * The server writes frame serial s into shared texture s % 3 and signals the
 * shared ready fence with s. Each engine frame shows the newest completed
 * serial and, once the frame is submitted, signals our release fence with
 * it; the server only reuses a texture after that, so frames never tear.
 *
 * The server ticks 0.5 ms after each engine tick (MotionLink::setGrid), and
 * each engine frame that shows the title waits up to about half a tick (8 ms at
 * 60 fps, at most 16) for the server's frame of the previous tick: the program shows the title one
 * tick behind (a cue sent before a tick shows in the next tick's frame), and
 * its sound is delayed as much. The wait comes once the rest of the frame
 * is built (the frame context's beforeExecute), so the server draws while
 * the engine builds. If the server falls behind, the frame shows its newest finished
 * picture instead. A title shown nowhere (setInUse) is not waited for, and
 * the server is told not to draw it. */

#include <atomic>
#include "source.h"
#include "../motion/motion-link.h"
#include "../motion/titles-audio.h"

#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace flux::broadcaster::engine {

class TitleSource final : public Source, public std::enable_shared_from_this<TitleSource> {
public:
    /* portrait: the title's 9:16 design, which follows the cues of a source
     * of its 16:9 one. */
    TitleSource(D3D12Context &context, std::shared_ptr<MotionLink> link, std::string titleId, bool portrait = false);
    ~TitleSource() override;

    /* After make_shared: asks the server for the title. */
    void start();

    SourceKind kind() const override { return SourceKind::Title; }
    bool addToGraph(SourceFrameContext &frame, SourcePicture &picture) override;
    std::string status() const override;
    /* Pictures of the title the program repeated in the last seconds
     * because the server's frame for the tick came too late. */
    SourceHealth health() const override;
    bool loading() const override;
    bool starting() const override;
    void setInUse(bool inUse) override;

    /* Live control, any thread. row -1 takes the current cue row. */
    void cue(int row = -1, bool reload = false);
    void uncue();
    /* Before the first frame: plays along with other, a source of the same
     * title, from where that is. */
    void join(const TitleSource &other, int row);
    MotionCueStatus cueStatus() const;
    /* The title source's settings (see MotionLink::options), any thread. */
    void setOptions(std::string json);
    /* Its sound, while the title server sends it. */
    std::shared_ptr<media::AudioInput> audio() const override { return m_audio; }

private:
    void requestAttach();
    void onAttached(const MotionLink::Attachment &attachment);
    void onFailed(const std::string &message);
    void onDetached(const std::string &message);
    /* Engine thread, in beforeExecute: waits for the tick's frame, then shows
     * it if it came. */
    struct Wait {
        RGHandle texture;
        std::size_t release = 0; /* index in afterSubmit */
        std::uint64_t serial = 0, target = 0, current = 0;
        double limit = 0.008; /* seconds after the tick */
        ComPtr<ID3D12Fence> ready;
        ComPtr<ID3D12Resource> textures[3];
    };
    void finishWait(SourceFrameContext &frame, const Wait &wait);
    /* Which finished frame a tick shows: value (its server value, or the
     * target when it is the frame before the newest), the texture, and the
     * newest serial. */
    struct Pick {
        std::uint64_t value = 0;
        std::uint32_t slot = 0;
        std::uint64_t newest = 0;
        bool previous = false;
    };
    /* With m_mutex held. */
    Pick pickFrame(std::uint64_t serial, std::uint64_t target, std::uint64_t current) const;
    /* With m_mutex held: the frame shown at this tick (cue timing). */
    void noteShown(std::uint64_t serial, double timeSeconds);
    /* With m_mutex held, engine thread: the tick at timeSeconds showed
     * serial for its target. waitedMs: how long after the tick its frame
     * came (or the wait gave up), -1 without a wait. Counts late and
     * repeated pictures; logs each late one to
     * %TEMP%\flux-broadcaster-title-timing.log (QPC seconds, the clock of
     * the title server's log) with a summary every 10 s. */
    void noteTiming(const Pick &pick, std::uint64_t target, double timeSeconds, double waitedMs, bool waited);


    D3D12Context &m_context;
    std::shared_ptr<MotionLink> m_link;
    std::string m_titleId;
    const bool m_portrait;
    std::string m_key;
    std::string m_join; /* the key it joins when it attaches */
    std::string m_options;
    int m_pendingCue = -2; /* a cue asked for before the title was attached; -2: none */

    mutable std::mutex m_mutex;
    ComPtr<ID3D12Fence> m_release; /* new for every attach */
    ComPtr<ID3D12Resource> m_textures[3];
    ComPtr<ID3D12Fence> m_ready;
    std::uint32_t m_width = 0, m_height = 0;
    bool m_attached = false;
    bool m_attaching = false;
    double m_retryAt = 0;
    std::string m_status = "Starting Graphics";
    std::string m_rayTracing; /* why its set is not ray traced; empty: it is, or has none */
    MotionCueStatus m_cue;
    double m_onAirSince = 0; /* engine clock seconds, 0 while not on air */
    /* Cue timing: when the last command was sent, and the serial of the
     * first frame showing its result (0 until the server reports it). */
    double m_commandTime = 0;
    std::uint64_t m_resultSerial = 0;
    int m_resultState = 0;
    /* Engine thread: how many frames in a row the server's frame for the
     * tick did not come in time, and when to wait for it again after three. */
    std::shared_ptr<TitleAudioBuffer> m_audio = std::make_shared<TitleAudioBuffer>();
    int m_lateFrames = 0;
    /* Engine thread: the previous tick's time and the tick period, from
     * consecutive ticks (0 until known: then the tick's own frame). */
    double m_lastTickTime = 0;
    double m_tickPeriod = 0;
    double m_waitAgainAt = 0.0;
    /* The frames shown lately: server value, tick time. */
    std::pair<std::uint64_t, double> m_shown[16] = {};
    std::size_t m_shownCount = 0;
    /* Timing diagnostics (noteTiming): engine clock times of the late and
     * the repeated pictures of the last few seconds, and totals since the
     * last summary. */
    std::deque<double> m_lateTimes, m_repeatTimes;
    std::uint64_t m_lastShownSerial = 0;
    double m_lastShownTime = 0;
    std::uint64_t m_ticks = 0, m_lateTotal = 0, m_repeatTotal = 0;
    double m_maxWaitMs = 0;
    double m_summaryAt = 0;
    HANDLE m_readyEvent = nullptr;
    /* Engine thread: shown anywhere (setInUse), and whether the server has
     * been told; an attach makes the server's view unknown again. */
    bool m_inUse = true;
    std::atomic<bool> m_useUnsent{true};
    /* Replaced resources the GPU may still read; engine thread retires them. */
    std::vector<ComPtr<ID3D12Pageable>> m_stale;
    std::vector<std::pair<ComPtr<ID3D12Pageable>, std::uint64_t>> m_retired;
};

} // namespace flux::broadcaster::engine
