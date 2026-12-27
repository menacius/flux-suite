#pragma once

/* A WebRTC publisher as a source, by WHIP: another OBS or Broadcaster, a
 * browser or a phone sends its picture and sound straight to this computer
 * (whip-server.h), with a delay of a fraction of a second. H.264 or HEVC and
 * Opus are decoded on a thread of the source.
 *
 * Pictures and sound are placed on the media clock by the sender's clock when
 * it reports it (RTCP), which keeps them in step, and until then each by its
 * own arrival. The earliest arrivals of the last seconds set the delay; the
 * buffer absorbs the rest. */

#include "media-source.h"
#include "whip-server.h"

#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace flux::broadcaster::engine {

struct WhipSettings {
    std::string name;  /* the end of its URL: /whip/<name> */
    std::string token; /* the publisher's bearer token; empty: none asked */
    std::uint16_t port = 8190;
    double bufferSeconds = 0.15;
};

class WhipSource final : public QueuedVideoSource {
public:
    explicit WhipSource(WhipSettings settings);
    ~WhipSource() override;

    SourceKind kind() const override { return SourceKind::WhipInput; }
    std::string status() const override;
    std::shared_ptr<media::AudioInput> audio() const override { return m_audio; }

private:
    /* Sender time -> media clock: the least (arrival - sender time) of the
     * last seconds. */
    class Anchor {
    public:
        double place(double sender, double arrival);
        void reset() { m_windows[0] = m_windows[1] = kNone; m_turn = 0; m_have = false; }

    private:
        static constexpr double kNone = 1e300;
        double m_windows[2] = {kNone, kNone};
        double m_turn = 0;
        double m_offset = 0;
        bool m_have = false;
    };
    struct Decoders;

    void run();
    void decode(Decoders &decoders, const WhipPacket &packet);
    double timeOf(const WhipPacket &packet);

    WhipSettings m_settings;
    std::shared_ptr<WhipServer> m_server;
    std::shared_ptr<MediaAudioInput> m_audio = [] {
        auto audio = std::make_shared<MediaAudioInput>();
        /* Not in the mixer until the sender has sent sound. */
        audio->setHasSound(false);
        return audio;
    }();
    std::thread m_thread;

    mutable std::mutex m_mutex;
    std::condition_variable m_wake;
    std::deque<WhipPacket> m_packets;
    bool m_stop = false;
    bool m_connected = false;
    bool m_restart = false; /* a new publisher: new decoders and clocks */
    std::string m_error;
    std::string m_picture; /* "1920×1080 · H.264" */

    /* The source's thread: one clock for both with RTCP reports, or one each. */
    Anchor m_common, m_videoOwn, m_audioOwn;
    bool m_videoReports = false, m_audioReports = false;
    std::uint32_t m_lastRtp[2] = {};
    std::int64_t m_rtp[2] = {};
    bool m_haveRtp[2] = {};
};

} // namespace flux::broadcaster::engine
