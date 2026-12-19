#pragma once

/* NDI sources on the network (NDI 6). The NDI runtime is loaded when first
 * needed (NDI_RUNTIME_DIR_V6, as NDI's licence asks); without it the
 * source says so. Pictures arrive as BGRA (BGRX when opaque); sound as
 * planar float, made 48 kHz stereo. Both are stamped with the sender's
 * timestamps, anchored to the media clock a buffer's length after arrival,
 * and anchored again when the sender's clock jumps. */

#include "queued-video-source.h"

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace flux::broadcaster::engine {

struct NdiSourceInfo {
    std::string name; /* "MACHINE (Source)" */
    std::string url;
};

/* NDI sources seen on the network so far (discovery keeps running once
 * started). Empty, with a reason, when the runtime is missing. */
std::vector<NdiSourceInfo> list_ndi_sources(std::string *error = nullptr);

class NdiAudioInput;

class NdiSource final : public QueuedVideoSource {
public:
    /* name: the NDI source name; bandwidth "highest" or "lowest" (preview
     * quality); bufferSeconds: how long after arrival a picture shows. */
    NdiSource(std::string name, bool lowBandwidth, double bufferSeconds);
    ~NdiSource() override;

    SourceKind kind() const override { return SourceKind::Ndi; }
    std::string status() const override;
    std::shared_ptr<media::AudioInput> audio() const override;

private:
    void run();
    void setStatus(std::string status);

    std::string m_name;
    bool m_lowBandwidth;
    double m_buffer;
    std::shared_ptr<NdiAudioInput> m_audio;
    std::thread m_thread;
    std::atomic<bool> m_stop{false};
    mutable std::mutex m_mutex;
    std::string m_status = "Connecting";
};

} // namespace flux::broadcaster::engine
