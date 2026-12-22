#pragma once

/* An image slideshow: the images of a list (and of a folder) one after the
 * other, each for a time, in order or shuffled. The next image is decoded
 * in the background while the current one shows. */

#include "image-source.h"
#include "source.h"

#include <deque>
#include <future>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace flux::broadcaster::engine {

struct SlideshowSettings {
    std::vector<std::string> files; /* as listed, then those of the folder */
    double intervalSeconds = 5.0;
    bool loop = true;
    bool shuffle = false;
};

/* From the saved settings: "files" (one path a line), "folder", "interval"
 * (seconds), "loop", "shuffle". */
SlideshowSettings slideshow_settings(const SourceSettings &settings);

class SlideshowSource final : public Source {
public:
    explicit SlideshowSource(SlideshowSettings settings);
    ~SlideshowSource() override;

    SourceKind kind() const override { return SourceKind::Slideshow; }
    bool addToGraph(SourceFrameContext &frame, SourcePicture &picture) override;
    std::string status() const override;

    /* Controls, from any thread; the next frame acts on them. */
    struct State {
        int index = 0; /* of the image showing, or going to, as listed */
        int count = 0;
        bool paused = false;
        bool ended = false; /* on the last one, without looping */
    };
    State state() const;
    void play();
    void pause();
    void restart(); /* the first one, running */
    void next();
    void previous();
    void select(int index); /* as listed */

private:
    struct Decoded {
        std::size_t position = 0; /* in m_order */
        std::size_t file = 0;
        std::vector<std::uint8_t> pixels;
        std::uint32_t width = 0, height = 0;
        std::string error;
    };
    void reorder(std::size_t first);
    void request(std::size_t position);
    void setStatus(std::string text);
    void step(int by);

    SlideshowSettings m_settings;
    mutable std::mutex m_mutex; /* of what the controls and the frames share */
    std::optional<std::size_t> m_jump; /* the position asked for */
    bool m_paused = false;
    double m_frameAt = 0;
    std::size_t m_shownFile = 0;
    std::vector<std::size_t> m_order; /* indexes into the files, the order they show in */
    std::future<Decoded> m_pending;
    bool m_requested = false;
    std::size_t m_requestedPosition = 0;
    int m_failures = 0; /* in a row */

    std::size_t m_position = 0; /* of the one showing */
    double m_shownAt = 0;
    bool m_hasPicture = false;
    ComPtr<ID3D12Resource> m_texture;
    bool m_fresh = false; /* uploaded this frame: still a copy destination */
    std::deque<ComPtr<ID3D12Resource>> m_retired; /* the GPU may still read them */
    mutable std::mutex m_statusMutex;
    std::string m_status;
};

} // namespace flux::broadcaster::engine
