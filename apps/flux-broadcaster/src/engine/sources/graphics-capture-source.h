#pragma once

/* Display and window capture with Windows Graphics Capture.
 *
 * Frames arrive as D3D11 textures on a capture thread. Each is copied on the
 * GPU into one of three textures shared with D3D12; a shared fence tells the
 * engine when a copy is complete, and the engine's frame fence tells the
 * capture side when the engine has finished reading a slot. */

#include "../d3d12/d3d11-bridge.h"
#include "source.h"

#include <array>
#include <atomic>
#include <mutex>
#include <string>
#include <vector>

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>

namespace flux::broadcaster::engine {

struct CaptureTarget {
    std::string id;    /* display: device name (\\.\DISPLAY1); window: title */
    std::string label; /* for menus */
};

/* Monitors and top-level windows that can be captured now. */
std::vector<CaptureTarget> list_capture_displays();
std::vector<CaptureTarget> list_capture_windows();

class GraphicsCaptureSource final : public Source {
public:
    /* kind is Display or Window; target as listed above. A target that does
     * not exist yet is retried every second. */
    GraphicsCaptureSource(D3D11Bridge &bridge, SourceKind kind, const std::string &target, bool cursor);
    ~GraphicsCaptureSource() override;

    SourceKind kind() const override { return m_kind; }
    bool addToGraph(SourceFrameContext &frame, SourcePicture &picture) override;
    std::string status() const override;

private:
    static constexpr int kSlots = 3;
    struct Slot {
        D3D11Bridge::SharedTexture texture;
        std::uint32_t width = 0, height = 0;
        std::uint64_t writtenValue = 0;  /* capture fence value when the copy completes */
        std::uint64_t readUntil = 0;     /* engine frame fence value of the last read */
        D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON;
    };

    void onFrameArrived(const winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool &pool);
    void ensureSlot(Slot &slot, std::uint32_t width, std::uint32_t height);
    bool tryStart();
    void stopCapture();

    D3D11Bridge &m_bridge;
    SourceKind m_kind;
    std::string m_target;
    bool m_cursor = true;
    std::atomic<bool> m_capturing{false};
    double m_lastAttempt = -10.0; /* engine thread */

    winrt::Windows::Graphics::Capture::GraphicsCaptureItem m_item{nullptr};
    winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool m_pool{nullptr};
    winrt::Windows::Graphics::Capture::GraphicsCaptureSession m_session{nullptr};
    winrt::event_token m_frameToken{};
    winrt::event_token m_closedToken{};
    winrt::Windows::Graphics::SizeInt32 m_poolSize{};

    mutable std::mutex m_mutex;
    std::array<Slot, kSlots> m_slots;
    /* Textures replaced on resize, kept until the engine stops reading them. */
    std::vector<std::pair<D3D11Bridge::SharedTexture, std::uint64_t>> m_retired;
    int m_latest = -1;
    int m_reading = -1;
    D3D11Bridge::SharedFence m_fence;
    std::uint64_t m_fenceValue = 0;
    bool m_closed = false;
    std::uint64_t m_frames = 0;
    int m_errorsLogged = 0;
};

} // namespace flux::broadcaster::engine
