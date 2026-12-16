#pragma once

/* A Flux Motion title, rendered by the title server (see motion-link.h).
 *
 * The server writes frame serial s into shared texture s % 3 and signals the
 * shared ready fence with s. Each engine frame shows the newest completed
 * serial and, once the frame is submitted, signals our release fence with
 * it; the server only reuses a texture after that, so frames never tear. */

#include "source.h"
#include "../motion/motion-link.h"

#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace flux::broadcaster::engine {

class TitleSource final : public Source, public std::enable_shared_from_this<TitleSource> {
public:
    TitleSource(D3D12Context &context, std::shared_ptr<MotionLink> link, std::string titleId);
    ~TitleSource() override;

    /* After make_shared: asks the server for the title. */
    void start();

    SourceKind kind() const override { return SourceKind::Title; }
    bool addToGraph(SourceFrameContext &frame, SourcePicture &picture) override;
    std::string status() const override;

    /* Live control, any thread. row -1 takes the current cue row. */
    void cue(int row = -1);
    void uncue();
    MotionCueStatus cueStatus() const;

private:
    void requestAttach();
    void onAttached(const MotionLink::Attachment &attachment);
    void onFailed(const std::string &message);

    D3D12Context &m_context;
    std::shared_ptr<MotionLink> m_link;
    std::string m_titleId;
    std::string m_key;

    mutable std::mutex m_mutex;
    ComPtr<ID3D12Fence> m_release; /* new for every attach */
    ComPtr<ID3D12Resource> m_textures[3];
    ComPtr<ID3D12Fence> m_ready;
    std::uint32_t m_width = 0, m_height = 0;
    bool m_attached = false;
    bool m_attaching = false;
    double m_retryAt = 0;
    std::string m_status = "Starting Flux Motion";
    MotionCueStatus m_cue;
    /* Cue timing: when the last command was sent, and the serial of the
     * first frame showing its result (0 until the server reports it). */
    double m_commandTime = 0;
    std::uint64_t m_resultSerial = 0;
    int m_resultState = 0;
    /* Replaced resources the GPU may still read; engine thread retires them. */
    std::vector<ComPtr<ID3D12Pageable>> m_stale;
    std::vector<std::pair<ComPtr<ID3D12Pageable>, std::uint64_t>> m_retired;
};

} // namespace flux::broadcaster::engine
