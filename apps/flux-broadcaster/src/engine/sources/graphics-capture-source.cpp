#include "graphics-capture-source.h"

#include <dwmapi.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>

#include <algorithm>
#include <cstdio>
#include <stdexcept>

namespace flux::broadcaster::engine {

namespace wgc = winrt::Windows::Graphics::Capture;
namespace wdx = winrt::Windows::Graphics::DirectX;

namespace {

std::string narrow(const std::wstring &text)
{
    if (text.empty())
        return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), int(text.size()), nullptr, 0, nullptr, nullptr);
    std::string result(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), int(text.size()), result.data(), size, nullptr, nullptr);
    return result;
}

std::wstring widen(const std::string &text)
{
    if (text.empty())
        return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), int(text.size()), nullptr, 0);
    std::wstring result(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), int(text.size()), result.data(), size);
    return result;
}

struct MonitorEntry {
    HMONITOR monitor;
    std::wstring device;
    RECT rect;
    bool primary;
};

std::vector<MonitorEntry> enumerate_monitors()
{
    std::vector<MonitorEntry> monitors;
    EnumDisplayMonitors(
        nullptr, nullptr,
        [](HMONITOR monitor, HDC, LPRECT, LPARAM data) -> BOOL {
            MONITORINFOEXW info{};
            info.cbSize = sizeof(info);
            if (GetMonitorInfoW(monitor, &info)) {
                reinterpret_cast<std::vector<MonitorEntry> *>(data)->push_back(
                    {monitor, info.szDevice, info.rcMonitor, (info.dwFlags & MONITORINFOF_PRIMARY) != 0});
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&monitors));
    return monitors;
}

bool capturable_window(HWND hwnd)
{
    if (!IsWindowVisible(hwnd) || GetAncestor(hwnd, GA_ROOT) != hwnd)
        return false;
    const LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if (exStyle & WS_EX_TOOLWINDOW)
        return false;
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked)
        return false;
    wchar_t first[2] = {};
    return InternalGetWindowText(hwnd, first, 2) > 0;
}

/* InternalGetWindowText reads the stored title without sending WM_GETTEXT,
 * so it never waits for the window's thread (the render thread looking up
 * our own window while the UI thread waits for the render thread would
 * otherwise block both). */
std::wstring window_title(HWND hwnd)
{
    std::wstring title(512, L'\0');
    title.resize(static_cast<std::size_t>(InternalGetWindowText(hwnd, title.data(), int(title.size()))));
    return title;
}

HWND find_window(const std::wstring &title)
{
    struct Search {
        const std::wstring *title;
        HWND found = nullptr;
    } search{&title};
    EnumWindows(
        [](HWND hwnd, LPARAM data) -> BOOL {
            auto *s = reinterpret_cast<Search *>(data);
            if (capturable_window(hwnd) && window_title(hwnd) == *s->title) {
                s->found = hwnd;
                return FALSE;
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&search));
    return search.found;
}

template <typename T>
ComPtr<T> dxgi_interface(const winrt::Windows::Foundation::IInspectable &object)
{
    auto access = object.as<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
    ComPtr<T> result;
    winrt::check_hresult(access->GetInterface(IID_PPV_ARGS(&result)));
    return result;
}

} // namespace

std::vector<CaptureTarget> list_capture_displays()
{
    std::vector<CaptureTarget> targets;
    int index = 1;
    for (const MonitorEntry &monitor : enumerate_monitors()) {
        const int width = monitor.rect.right - monitor.rect.left;
        const int height = monitor.rect.bottom - monitor.rect.top;
        std::string label = "Display " + std::to_string(index++) + " · " + std::to_string(width) + "×" +
                            std::to_string(height);
        if (monitor.primary)
            label += " · primary";
        targets.push_back({narrow(monitor.device), label});
    }
    return targets;
}

std::vector<CaptureTarget> list_capture_windows()
{
    std::vector<CaptureTarget> targets;
    EnumWindows(
        [](HWND hwnd, LPARAM data) -> BOOL {
            if (capturable_window(hwnd)) {
                const std::string title = narrow(window_title(hwnd));
                reinterpret_cast<std::vector<CaptureTarget> *>(data)->push_back({title, title});
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&targets));
    return targets;
}

GraphicsCaptureSource::GraphicsCaptureSource(D3D11Bridge &bridge, SourceKind kind, const std::string &target,
                                             bool cursor)
    : m_bridge(bridge), m_kind(kind), m_target(target), m_cursor(cursor)
{
    if (!wgc::GraphicsCaptureSession::IsSupported())
        throw std::runtime_error("Windows Graphics Capture is not supported on this system");
    m_fence = m_bridge.createSharedFence();
    /* A window that is not open yet (or a display that is off) is not an
     * error: addToGraph() retries until it appears. */
    tryStart();
}

GraphicsCaptureSource::~GraphicsCaptureSource()
{
    stopCapture();
    /* The engine destroys a source only after the GPU finished the frames
     * that used it, so the shared textures can go. */
}

bool GraphicsCaptureSource::tryStart()
{
    try {
        auto interop = winrt::get_activation_factory<wgc::GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
        wgc::GraphicsCaptureItem item{nullptr};
        if (m_kind == SourceKind::Display) {
            HMONITOR monitor = nullptr;
            for (const MonitorEntry &entry : enumerate_monitors()) {
                if (narrow(entry.device) == m_target || (m_target.empty() && entry.primary))
                    monitor = entry.monitor;
            }
            if (!monitor)
                return false;
            winrt::check_hresult(interop->CreateForMonitor(monitor, winrt::guid_of<wgc::GraphicsCaptureItem>(),
                                                           winrt::put_abi(item)));
        } else {
            HWND window = find_window(widen(m_target));
            if (!window)
                return false;
            winrt::check_hresult(interop->CreateForWindow(window, winrt::guid_of<wgc::GraphicsCaptureItem>(),
                                                          winrt::put_abi(item)));
        }

        m_item = item;
        m_poolSize = m_item.Size();
        m_pool = wgc::Direct3D11CaptureFramePool::CreateFreeThreaded(
            m_bridge.winrtDevice(), wdx::DirectXPixelFormat::B8G8R8A8UIntNormalized, 2, m_poolSize);
        m_frameToken = m_pool.FrameArrived([this](const wgc::Direct3D11CaptureFramePool &pool, const auto &) {
            onFrameArrived(pool);
        });
        m_closedToken = m_item.Closed([this](const auto &, const auto &) {
            std::lock_guard lock(m_mutex);
            m_closed = true;
        });
        m_session = m_pool.CreateCaptureSession(m_item);
        m_session.IsCursorCaptureEnabled(m_cursor);
        /* The yellow border is optional from Windows 11; older systems
         * reject the call, which is harmless. */
        try {
            m_session.IsBorderRequired(false);
        } catch (...) {
        }
        {
            std::lock_guard lock(m_mutex);
            m_closed = false;
        }
        m_session.StartCapture();
        m_capturing = true;
        return true;
    } catch (...) {
        stopCapture();
        return false;
    }
}

void GraphicsCaptureSource::stopCapture()
{
    try {
        if (m_pool && m_frameToken)
            m_pool.FrameArrived(m_frameToken);
        if (m_item && m_closedToken)
            m_item.Closed(m_closedToken);
        if (m_session)
            m_session.Close();
        if (m_pool)
            m_pool.Close();
    } catch (...) {
    }
    m_capturing = false;
    m_frameToken = {};
    m_closedToken = {};
    m_session = nullptr;
    m_pool = nullptr;
    m_item = nullptr;
}

void GraphicsCaptureSource::ensureSlot(Slot &slot, std::uint32_t width, std::uint32_t height)
{
    if (slot.texture.d3d12 && slot.width == width && slot.height == height)
        return;
    if (slot.texture.d3d12)
        m_retired.emplace_back(slot.texture, slot.readUntil);
    slot.texture = m_bridge.createSharedTexture(width, height, DXGI_FORMAT_B8G8R8A8_UNORM,
                                                L"Flux Broadcaster capture slot");
    slot.width = width;
    slot.height = height;
    slot.writtenValue = 0;
    slot.readUntil = 0;
    slot.state = D3D12_RESOURCE_STATE_COMMON;
}

void GraphicsCaptureSource::onFrameArrived(const wgc::Direct3D11CaptureFramePool &pool)
{
    wgc::Direct3D11CaptureFrame frame = pool.TryGetNextFrame();
    if (!frame)
        return;

    const winrt::Windows::Graphics::SizeInt32 size = frame.ContentSize();
    if (size.Width <= 0 || size.Height <= 0)
        return;

    try {
        ComPtr<ID3D11Texture2D> surface = dxgi_interface<ID3D11Texture2D>(frame.Surface());
        D3D11_TEXTURE2D_DESC surfaceDesc{};
        surface->GetDesc(&surfaceDesc);
        const std::uint32_t width = std::min<std::uint32_t>(std::uint32_t(size.Width), surfaceDesc.Width);
        const std::uint32_t height = std::min<std::uint32_t>(std::uint32_t(size.Height), surfaceDesc.Height);

        std::unique_lock lock(m_mutex);
        /* Write into a slot the engine is not about to read. */
        int target = (m_latest + 1) % kSlots;
        if (target == m_reading)
            target = (target + 1) % kSlots;
        Slot &slot = m_slots[target];
        ensureSlot(slot, width, height);

        ID3D11DeviceContext4 *context = m_bridge.context();
        /* GPU-side wait until the engine's last read of this slot is done. */
        if (slot.readUntil)
            context->Wait(m_bridge.engineFrameFence(), slot.readUntil);
        D3D11_BOX box{0, 0, 0, width, height, 1};
        context->CopySubresourceRegion(slot.texture.d3d11.Get(), 0, 0, 0, 0, surface.Get(), 0, &box);
        slot.writtenValue = ++m_fenceValue;
        context->Signal(m_fence.d3d11.Get(), slot.writtenValue);
        context->Flush();

        m_latest = target;
        ++m_frames;
        lock.unlock();
        setSize(width, height);
    } catch (const std::exception &e) {
        /* A frame lost to a device hiccup; the next one retries. */
        if (m_errorsLogged < 3) {
            ++m_errorsLogged;
            std::fprintf(stderr, "Flux Broadcaster: capture frame failed: %s\n", e.what());
        }
    } catch (const winrt::hresult_error &e) {
        if (m_errorsLogged < 3) {
            ++m_errorsLogged;
            std::fprintf(stderr, "Flux Broadcaster: capture frame failed: 0x%08X %s\n", unsigned(e.code()),
                         winrt::to_string(e.message()).c_str());
        }
    }

    /* Content resized (window resized, display mode changed): recreate the
     * pool so frames are not cropped. */
    if (size.Width != m_poolSize.Width || size.Height != m_poolSize.Height) {
        m_poolSize = size;
        pool.Recreate(m_bridge.winrtDevice(), wdx::DirectXPixelFormat::B8G8R8A8UIntNormalized, 2, size);
    }
}

bool GraphicsCaptureSource::addToGraph(SourceFrameContext &frame, SourcePicture &picture)
{
    /* Not capturing (target missing or closed): retry once a second. */
    bool closed;
    {
        std::lock_guard lock(m_mutex);
        closed = m_closed;
    }
    if ((!m_session || closed) && frame.timeSeconds - m_lastAttempt >= 1.0) {
        m_lastAttempt = frame.timeSeconds;
        stopCapture();
        if (tryStart()) {
            std::lock_guard lock(m_mutex);
            m_latest = -1; /* old frames belong to the previous target */
        }
    }

    std::lock_guard lock(m_mutex);
    std::erase_if(m_retired, [&](const auto &entry) { return entry.second <= frame.context.completedFrameValue(); });
    if (m_latest < 0)
        return false;

    m_reading = m_latest;
    Slot &slot = m_slots[m_latest];
    /* The engine's queue waits (on the GPU) for the D3D11 copy. */
    frame.context.queue()->Wait(m_fence.d3d12.Get(), slot.writtenValue);
    slot.readUntil = frame.frameFenceValue;

    /* Shared textures decay to COMMON between uses on different devices. */
    picture.texture = frame.graph.importTexture(slot.texture.d3d12.Get(),
                                                {slot.width, slot.height, DXGI_FORMAT_B8G8R8A8_UNORM},
                                                D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COMMON,
                                                m_kind == SourceKind::Display ? "Display capture" : "Window capture");
    picture.layout = PixelLayout::Rgbx;
    picture.format = DXGI_FORMAT_B8G8R8A8_UNORM;
    picture.width = slot.width;
    picture.height = slot.height;
    return true;
}

std::string GraphicsCaptureSource::status() const
{
    std::lock_guard lock(m_mutex);
    if (m_closed || !m_capturing)
        return m_kind == SourceKind::Window ? "Waiting for the window" : "Waiting for the display";
    if (m_latest < 0)
        return "Waiting for the first frame";
    return std::to_string(width()) + "×" + std::to_string(height());
}

} // namespace flux::broadcaster::engine
