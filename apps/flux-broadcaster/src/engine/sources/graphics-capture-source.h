#pragma once

/* Display and window capture with Windows Graphics Capture.
 *
 * Frames arrive as D3D11 textures on a capture thread. Each is copied on the
 * GPU into one of three textures shared with D3D12; a shared fence tells the
 * engine when a copy is complete, and the engine's frame fence tells the
 * capture side when the engine has finished reading a slot.
 *
 * On a display in HDR mode (or a window on one) frames are captured as
 * linear FP16 (scRGB, 1.0 = 80 nits) and scaled so the desktop's SDR white
 * (Windows' "SDR content brightness") becomes the canvas's SDR white: SDR
 * content looks the same as on an SDR display, highlights go above it. */

#include "../d3d12/d3d11-bridge.h"
#include "source.h"

#include <array>
#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>

namespace flux::broadcaster::engine {

/* HDR state of the monitor a capture comes from. */
struct DisplayColor {
    bool hdr = false;
    bool hdrCapable = false;    /* HDR can be switched on in Windows */
    float sdrWhiteNits = 80.0f; /* desktop SDR white in HDR mode */
    float maxNits = 1000.0f;    /* the display's peak luminance (EDID) */
    bool operator==(const DisplayColor &) const = default;
};
DisplayColor display_color(HMONITOR monitor);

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
    /* format: "auto" (FP16 when the display is in HDR mode), "sdr" (always
     * 8-bit) or "fp16" (always linear FP16; on an SDR display 1.0 is SDR
     * white, which makes it testable without HDR). */
    /* audio (windows): the sound of the window's application, by process
     * loopback. */
    GraphicsCaptureSource(D3D11Bridge &bridge, SourceKind kind, const std::string &target, bool cursor,
                          const std::string &format = "auto", bool audio = false);
    /* The picture of an item made elsewhere (a browser page's visual), with
     * its transparency; asked for until there is one, and again when it
     * closes. */
    using ItemMaker = std::function<winrt::Windows::Graphics::Capture::GraphicsCaptureItem()>;
    GraphicsCaptureSource(D3D11Bridge &bridge, ItemMaker item);
    ~GraphicsCaptureSource() override;

    SourceKind kind() const override { return m_kind; }
    bool addToGraph(SourceFrameContext &frame, SourcePicture &picture) override;
    std::string status() const override;
    std::shared_ptr<media::AudioInput> audio() const override { return m_audio; }

private:
    static constexpr int kSlots = 3;
    struct Slot {
        D3D11Bridge::SharedTexture texture;
        std::uint32_t width = 0, height = 0;
        DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
        std::uint64_t writtenValue = 0;  /* capture fence value when the copy completes */
        std::uint64_t readUntil = 0;     /* engine frame fence value of the last read */
        D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON;
    };

    void onFrameArrived(const winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool &pool);
    void ensureSlot(Slot &slot, std::uint32_t width, std::uint32_t height, DXGI_FORMAT format);
    HMONITOR currentMonitor() const;
    /* The display's colour, with the format setting applied. */
    DisplayColor captureColor(HMONITOR monitor) const;
    bool tryStart();
    void stopCapture();

    D3D11Bridge &m_bridge;
    SourceKind m_kind;
    ItemMaker m_makeItem;
    std::string m_target;
    bool m_cursor = true;
    std::string m_format;
    std::atomic<bool> m_capturing{false};
    double m_lastAttempt = -10.0; /* engine thread */
    double m_lastColorCheck = 0.0; /* engine thread */
    HWND m_window = nullptr;
    /* Window audio: the application's process, followed when the window
     * opens again as another one. */
    std::shared_ptr<media::SwitchableInput> m_audio;
    DWORD m_audioProcess = 0;
    /* Colour of the running capture; written by the engine thread while
     * the capture is stopped, read by the capture thread. */
    std::atomic<bool> m_hdr{false};
    bool m_hdrCapable = false;
    std::atomic<float> m_sdrWhiteNits{80.0f};
    std::atomic<float> m_maxNits{1000.0f};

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
