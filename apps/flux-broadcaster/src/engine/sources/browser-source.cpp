#include "browser-source.h"

#include <DispatcherQueue.h>
#include <WebView2.h>
#include <WebView2EnvironmentOptions.h>
#include <wrl.h>

#include <winrt/Windows.Foundation.Numerics.h>
#include <winrt/Windows.System.h>
#include <winrt/Windows.UI.Composition.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <filesystem>
#include <list>
#include <mutex>
#include <thread>
#include <vector>

namespace flux::broadcaster::engine {

namespace wgc = winrt::Windows::Graphics::Capture;
namespace wuc = winrt::Windows::UI::Composition;
using Microsoft::WRL::Callback;

namespace {

std::wstring widen(const std::string &text)
{
    if (text.empty())
        return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), int(text.size()), nullptr, 0);
    std::wstring result(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), int(text.size()), result.data(), size);
    return result;
}

std::string hex(HRESULT hr)
{
    char text[16];
    std::snprintf(text, sizeof text, "0x%08X", unsigned(hr));
    return text;
}

/* A JavaScript string literal. */
std::wstring js_string(const std::wstring &text)
{
    std::wstring out = L"\"";
    for (const wchar_t c : text) {
        if (c == L'"' || c == L'\\' || c == L'<' || c < 0x20 || c == 0x2028 || c == 0x2029) {
            wchar_t escaped[8];
            swprintf_s(escaped, L"\\u%04x", unsigned(c));
            out += escaped;
        } else {
            out += c;
        }
    }
    return out + L"\"";
}

std::mutex g_folderMutex;
std::filesystem::path g_folder;

/* Pages still closing: a browser takes a moment to shut down, which the
 * render thread (where sources are destroyed) must not wait for. */
struct Closing {
    std::mutex mutex;
    std::list<std::pair<std::thread, std::shared_ptr<std::atomic<bool>>>> threads;

    void add(std::thread thread, std::shared_ptr<std::atomic<bool>> done)
    {
        std::lock_guard lock(mutex);
        for (auto it = threads.begin(); it != threads.end();) {
            if (*it->second) {
                it->first.join();
                it = threads.erase(it);
            } else {
                ++it;
            }
        }
        threads.emplace_back(std::move(thread), std::move(done));
    }
    ~Closing()
    {
        for (auto &[thread, done] : threads)
            thread.join();
    }
};
Closing &closing()
{
    static Closing instance;
    return instance;
}

constexpr UINT kMessageRefresh = WM_APP + 1;
constexpr UINT kMessageWindow = WM_APP + 2;
constexpr UINT kMessageReopen = WM_APP + 3;
constexpr UINT kMessageDevtools = WM_APP + 4;
constexpr UINT_PTR kRetryTimer = 1;

} // namespace

void set_browser_data_folder(const std::string &folder)
{
    std::lock_guard lock(g_folderMutex);
    g_folder = std::filesystem::path(widen(folder));
}

std::string browser_runtime_version()
{
    wchar_t *version = nullptr;
    if (FAILED(GetAvailableCoreWebView2BrowserVersionString(nullptr, &version)) || !version)
        return {};
    std::string text;
    for (const wchar_t *c = version; *c; ++c)
        text += char(*c);
    CoTaskMemFree(version);
    return text;
}

/* Everything but the thread's handle lives on the page's own thread; what
 * others read is under the mutex. */
struct BrowserSource::Page : std::enable_shared_from_this<BrowserSource::Page> {
    BrowserSettings settings;
    std::shared_ptr<media::SwitchableInput> audio;
    std::thread thread;
    std::shared_ptr<std::atomic<bool>> done = std::make_shared<std::atomic<bool>>(false);

    std::mutex mutex;
    HWND host = nullptr; /* never shown: the page's parent, and its messages */
    bool quit = false;
    std::string status = "Starting the browser";
    wgc::GraphicsCaptureItem item{nullptr};
    /* Calls waiting for the page's thread: method and parameters. */
    std::vector<std::pair<std::wstring, std::wstring>> calls;

    ComPtr<ICoreWebView2Environment> environment;
    ComPtr<ICoreWebView2CompositionController> composition;
    ComPtr<ICoreWebView2Controller> controller;
    ComPtr<ICoreWebView2> view;
    wuc::Compositor compositor{nullptr};
    wuc::ContainerVisual visual{nullptr};
    UINT32 audioProcess = 0;
    /* The ordinary window, while open. */
    HWND window = nullptr;
    ComPtr<ICoreWebView2Controller> windowController;

    void setStatus(std::string text)
    {
        std::lock_guard lock(mutex);
        status = std::move(text);
    }
    void failed(const char *what, HRESULT hr)
    {
        std::fprintf(stderr, "[browser] %s: %s\n", what, hex(hr).c_str());
        setStatus(std::string(what) + " (" + hex(hr) + ")");
        /* The folder may still belong to a browser that is closing. */
        SetTimer(host, kRetryTimer, 1500, nullptr);
    }
    void post(UINT message)
    {
        std::lock_guard lock(mutex);
        if (host)
            PostMessageW(host, message, 0, 0);
    }

    std::wstring address() const
    {
        const std::string &url = settings.url;
        if (url.find("://") != std::string::npos || url.starts_with("about:") || url.starts_with("data:"))
            return widen(url);
        if (url.size() > 2 && url[1] == ':') {
            /* A file's path: a URL with its special characters escaped. */
            std::string out = "file:///";
            for (const char c : url) {
                const unsigned char u = static_cast<unsigned char>(c);
                if (c == '\\') {
                    out += '/';
                } else if (u >= 0x80 || u <= 0x20 || c == '%' || c == '#' || c == '?') {
                    char escaped[4];
                    std::snprintf(escaped, sizeof escaped, "%%%02X", u);
                    out += escaped;
                } else {
                    out += c;
                }
            }
            return widen(out);
        }
        return url.empty() ? L"about:blank" : L"https://" + widen(url);
    }

    void run();
    void open();
    void close();
    void setUp();
    void navigate() { view->Navigate(address().c_str()); }
    void openWindow();
    static LRESULT CALLBACK hostProcedure(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK windowProcedure(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
};

void BrowserSource::Page::run()
{
    SetThreadDescription(GetCurrentThread(), L"Flux Broadcaster browser source");
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)))
        return setStatus("COM is not available");
    {
        /* Windows.UI.Composition needs a dispatcher queue on the thread. */
        winrt::Windows::System::DispatcherQueueController queue{nullptr};
        const DispatcherQueueOptions options{sizeof(options), DQTYPE_THREAD_CURRENT, DQTAT_COM_NONE};
        CreateDispatcherQueueController(
            options, reinterpret_cast<ABI::Windows::System::IDispatcherQueueController **>(winrt::put_abi(queue)));

        static std::once_flag registered;
        std::call_once(registered, [] {
            WNDCLASSEXW hostClass{sizeof(hostClass)};
            hostClass.lpfnWndProc = hostProcedure;
            hostClass.hInstance = GetModuleHandleW(nullptr);
            hostClass.lpszClassName = L"FluxBroadcasterBrowserHost";
            RegisterClassExW(&hostClass);
            WNDCLASSEXW windowClass{sizeof(windowClass)};
            windowClass.lpfnWndProc = windowProcedure;
            windowClass.hInstance = hostClass.hInstance;
            windowClass.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)) /* IDC_ARROW */;
            windowClass.hbrBackground = HBRUSH(COLOR_WINDOW + 1);
            windowClass.lpszClassName = L"FluxBroadcasterBrowserWindow";
            RegisterClassExW(&windowClass);
        });
        const HWND created = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"FluxBroadcasterBrowserHost", L"",
                                             WS_POPUP, 0, 0, int(settings.width), int(settings.height), nullptr, nullptr,
                                             GetModuleHandleW(nullptr), this);
        bool go;
        {
            std::lock_guard lock(mutex);
            host = created;
            go = host && !quit;
        }
        if (go) {
            open();
            MSG message;
            while (GetMessageW(&message, nullptr, 0, 0) > 0) {
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
        }
        {
            std::lock_guard lock(mutex);
            host = nullptr;
            item = nullptr;
        }
        close();
        visual = nullptr;
        compositor = nullptr;
        if (created)
            DestroyWindow(created);
    }
    CoUninitialize();
}

void BrowserSource::Page::open()
{
    if (browser_runtime_version().empty())
        return setStatus("The Microsoft Edge WebView2 runtime is not installed");
    std::filesystem::path folder;
    {
        std::lock_guard lock(g_folderMutex);
        folder = g_folder;
    }
    if (folder.empty())
        folder = std::filesystem::temp_directory_path() / L"flux-broadcaster-browser";
    folder /= settings.profile.empty() ? std::wstring(L"default") : widen(settings.profile);
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);

    auto options = Microsoft::WRL::Make<CoreWebView2EnvironmentOptions>();
    /* The host window is never shown, and the page must run all the same;
     * overlays play their sounds without a click. */
    options->put_AdditionalBrowserArguments(
        L"--autoplay-policy=no-user-gesture-required --disable-features=CalculateNativeWinOcclusion "
        L"--disable-background-timer-throttling --disable-backgrounding-occluded-windows "
        L"--disable-renderer-backgrounding");
    const std::weak_ptr<Page> weak = weak_from_this();
    const HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(
        nullptr, folder.c_str(), options.Get(),
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
            [weak](HRESULT result, ICoreWebView2Environment *created) -> HRESULT {
                const auto self = weak.lock();
                if (!self || !self->host)
                    return S_OK;
                ComPtr<ICoreWebView2Environment3> environment3;
                if (FAILED(result) || FAILED(created->QueryInterface(IID_PPV_ARGS(&environment3)))) {
                    self->failed("The browser did not start", FAILED(result) ? result : E_NOINTERFACE);
                    return S_OK;
                }
                self->environment = created;
                const HRESULT asked = environment3->CreateCoreWebView2CompositionController(
                    self->host, Callback<ICoreWebView2CreateCoreWebView2CompositionControllerCompletedHandler>(
                                    [weak](HRESULT opened, ICoreWebView2CompositionController *c) -> HRESULT {
                                        const auto page = weak.lock();
                                        if (!page || !page->host)
                                            return S_OK;
                                        if (FAILED(opened) || !c) {
                                            page->failed("The page could not open", opened);
                                            return S_OK;
                                        }
                                        page->composition = c;
                                        page->composition.As(&page->controller);
                                        page->controller->get_CoreWebView2(&page->view);
                                        page->setUp();
                                        return S_OK;
                                    })
                                    .Get());
                if (FAILED(asked))
                    self->failed("The page could not open", asked);
                return S_OK;
            })
            .Get());
    if (FAILED(hr))
        failed("The browser did not start", hr);
}

void BrowserSource::Page::setUp()
{
    const std::weak_ptr<Page> weak = weak_from_this();
    try {
        if (!compositor)
            compositor = wuc::Compositor();
        visual = compositor.CreateContainerVisual();
        visual.Size({float(settings.width), float(settings.height)});
        winrt::check_hresult(composition->put_RootVisualTarget(reinterpret_cast<IUnknown *>(winrt::get_abi(visual))));
    } catch (const winrt::hresult_error &e) {
        return failed("The page cannot be drawn", e.code());
    }

    /* The page's pixels are the source's, whatever the display's scale. */
    ComPtr<ICoreWebView2Controller3> controller3;
    if (SUCCEEDED(controller.As(&controller3))) {
        controller3->put_ShouldDetectMonitorScaleChanges(FALSE);
        controller3->put_BoundsMode(COREWEBVIEW2_BOUNDS_MODE_USE_RAW_PIXELS);
        controller3->put_RasterizationScale(1.0);
    }
    ComPtr<ICoreWebView2Controller2> controller2;
    if (SUCCEEDED(controller.As(&controller2)))
        controller2->put_DefaultBackgroundColor(COREWEBVIEW2_COLOR{0, 0, 0, 0});
    controller->put_Bounds(RECT{0, 0, LONG(settings.width), LONG(settings.height)});
    controller->put_IsVisible(TRUE);

    /* Nobody is there to answer: no dialogs, menus, windows or downloads. */
    ComPtr<ICoreWebView2Settings> options;
    if (SUCCEEDED(view->get_Settings(&options))) {
        options->put_AreDefaultScriptDialogsEnabled(FALSE);
        options->put_AreDefaultContextMenusEnabled(FALSE);
        options->put_IsStatusBarEnabled(FALSE);
        options->put_IsZoomControlEnabled(FALSE);
    }
    EventRegistrationToken token;
    view->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>(
                                     [](ICoreWebView2 *, ICoreWebView2NewWindowRequestedEventArgs *args) -> HRESULT {
                                         return args->put_Handled(TRUE);
                                     })
                                     .Get(),
                                 &token);
    view->add_PermissionRequested(
        Callback<ICoreWebView2PermissionRequestedEventHandler>(
            [](ICoreWebView2 *, ICoreWebView2PermissionRequestedEventArgs *args) -> HRESULT {
                return args->put_State(COREWEBVIEW2_PERMISSION_STATE_DENY);
            })
            .Get(),
        &token);
    ComPtr<ICoreWebView2_4> view4;
    if (SUCCEEDED(view.As(&view4)))
        view4->add_DownloadStarting(
            Callback<ICoreWebView2DownloadStartingEventHandler>(
                [](ICoreWebView2 *, ICoreWebView2DownloadStartingEventArgs *args) -> HRESULT {
                    return args->put_Cancel(TRUE);
                })
                .Get(),
            &token);
    view->add_NavigationCompleted(
        Callback<ICoreWebView2NavigationCompletedEventHandler>(
            [weak](ICoreWebView2 *, ICoreWebView2NavigationCompletedEventArgs *args) -> HRESULT {
                const auto self = weak.lock();
                if (!self)
                    return S_OK;
                BOOL ok = FALSE;
                args->get_IsSuccess(&ok);
                COREWEBVIEW2_WEB_ERROR_STATUS error = COREWEBVIEW2_WEB_ERROR_STATUS_UNKNOWN;
                args->get_WebErrorStatus(&error);
                if (ok) {
                    self->setStatus({});
                } else if (error != COREWEBVIEW2_WEB_ERROR_STATUS_OPERATION_CANCELED) {
                    self->setStatus("The page did not load (error " + std::to_string(int(error)) + ")");
                    if (self->host) /* a network that is not up yet */
                        SetTimer(self->host, kRetryTimer, 5000, nullptr);
                }
                return S_OK;
            })
            .Get(),
        &token);
    view->add_ProcessFailed(Callback<ICoreWebView2ProcessFailedEventHandler>(
                                [weak](ICoreWebView2 *, ICoreWebView2ProcessFailedEventArgs *args) -> HRESULT {
                                    const auto self = weak.lock();
                                    COREWEBVIEW2_PROCESS_FAILED_KIND kind{};
                                    args->get_ProcessFailedKind(&kind);
                                    if (!self || !self->host)
                                        return S_OK;
                                    if (kind == COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED)
                                        PostMessageW(self->host, kMessageReopen, 0, 0);
                                    else if (kind == COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_EXITED ||
                                             kind == COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_UNRESPONSIVE)
                                        PostMessageW(self->host, kMessageRefresh, 0, 0);
                                    return S_OK;
                                })
                                .Get(),
                            &token);

    if (!settings.css.empty()) {
        const std::wstring script =
            L"(()=>{if(window!==window.top)return;const add=()=>{const s=document.createElement('style');"
            L"s.textContent=" +
            js_string(widen(settings.css)) +
            L";(document.head||document.documentElement).appendChild(s)};"
            L"if(document.head)add();else document.addEventListener('DOMContentLoaded',add)})()";
        view->AddScriptToExecuteOnDocumentCreated(script.c_str(), nullptr);
    }

    ComPtr<ICoreWebView2_8> view8;
    if (settings.audio == "off" && SUCCEEDED(view.As(&view8)))
        view8->put_IsMuted(TRUE);
    if (audio) {
        UINT32 process = 0;
        view->get_BrowserProcessId(&process);
        if (process && process != audioProcess) {
            audioProcess = process;
            audio->set(std::make_shared<media::ProcessLoopbackInput>(process));
        }
    }
    setStatus("Loading");
    navigate();
    try {
        const auto captured = wgc::GraphicsCaptureItem::CreateFromVisual(visual);
        std::lock_guard lock(mutex);
        item = captured;
    } catch (const winrt::hresult_error &e) {
        failed("The page cannot be captured", e.code());
    }
}

void BrowserSource::Page::close()
{
    if (window)
        DestroyWindow(window);
    if (controller)
        controller->Close();
    view.Reset();
    controller.Reset();
    composition.Reset();
    environment.Reset();
}

void BrowserSource::Page::openWindow()
{
    if (window) {
        SetForegroundWindow(window);
        return;
    }
    if (!environment)
        return;
    const UINT dpi = GetDpiForSystem();
    window = CreateWindowExW(0, L"FluxBroadcasterBrowserWindow", L"Flux Broadcaster: browser source", WS_OVERLAPPEDWINDOW,
                             CW_USEDEFAULT, CW_USEDEFAULT, MulDiv(1100, int(dpi), 96), MulDiv(760, int(dpi), 96), nullptr,
                             nullptr, GetModuleHandleW(nullptr), this);
    if (!window)
        return;
    ShowWindow(window, SW_SHOWNORMAL);
    SetForegroundWindow(window);
    const std::weak_ptr<Page> weak = weak_from_this();
    environment->CreateCoreWebView2Controller(
        window, Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                    [weak](HRESULT result, ICoreWebView2Controller *created) -> HRESULT {
                        const auto self = weak.lock();
                        if (!self || FAILED(result) || !created)
                            return S_OK;
                        if (!self->window) { /* closed in the meantime */
                            created->Close();
                            return S_OK;
                        }
                        self->windowController = created;
                        RECT bounds;
                        GetClientRect(self->window, &bounds);
                        created->put_Bounds(bounds);
                        ComPtr<ICoreWebView2> opened;
                        created->get_CoreWebView2(&opened);
                        /* Its sound is not the source's. */
                        ComPtr<ICoreWebView2_8> opened8;
                        if (SUCCEEDED(opened.As(&opened8)))
                            opened8->put_IsMuted(TRUE);
                        return opened->Navigate(self->address().c_str());
                    })
                    .Get());
}

LRESULT CALLBACK BrowserSource::Page::hostProcedure(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
    if (message == WM_NCCREATE)
        SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                          reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW *>(lParam)->lpCreateParams));
    auto *page = reinterpret_cast<Page *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (page) {
        switch (message) {
        case WM_CLOSE:
            PostQuitMessage(0);
            return 0;
        case WM_TIMER:
            KillTimer(hwnd, kRetryTimer);
            if (page->view)
                page->navigate();
            else
                page->open();
            return 0;
        case kMessageRefresh:
            if (page->view)
                page->view->Reload();
            return 0;
        case kMessageReopen:
            page->close();
            page->open();
            return 0;
        case kMessageDevtools: {
            std::vector<std::pair<std::wstring, std::wstring>> calls;
            {
                std::lock_guard lock(page->mutex);
                calls.swap(page->calls);
            }
            if (page->view)
                for (const auto &[method, parameters] : calls)
                    page->view->CallDevToolsProtocolMethod(method.c_str(), parameters.c_str(), nullptr);
            return 0;
        }
        case kMessageWindow:
            page->openWindow();
            return 0;
        default:
            break;
        }
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

LRESULT CALLBACK BrowserSource::Page::windowProcedure(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
    if (message == WM_NCCREATE)
        SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                          reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW *>(lParam)->lpCreateParams));
    auto *page = reinterpret_cast<Page *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (page && message == WM_SIZE && page->windowController) {
        RECT bounds;
        GetClientRect(hwnd, &bounds);
        page->windowController->put_Bounds(bounds);
    } else if (page && message == WM_DESTROY) {
        if (page->windowController)
            page->windowController->Close();
        page->windowController.Reset();
        page->window = nullptr;
        page->post(kMessageRefresh);
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

/* ---- the source ---- */

BrowserSource::BrowserSource(D3D11Bridge &bridge, BrowserSettings settings)
    : m_page(std::make_shared<Page>()), m_refreshOnAir(settings.refreshOnAir)
{
    settings.width = std::clamp<std::uint32_t>(settings.width, 16, 7680);
    settings.height = std::clamp<std::uint32_t>(settings.height, 16, 4320);
    m_page->settings = std::move(settings);
    if (m_page->settings.audio == "mixer")
        m_page->audio = std::make_shared<media::SwitchableInput>();
    setSize(m_page->settings.width, m_page->settings.height);
    m_capture = std::make_unique<GraphicsCaptureSource>(bridge, [page = m_page] {
        std::lock_guard lock(page->mutex);
        return page->item;
    });
    closing(); /* outlives the threads */
    m_page->thread = std::thread([page = m_page] {
        page->run();
        *page->done = true;
    });
}

BrowserSource::~BrowserSource()
{
    m_capture.reset();
    {
        std::lock_guard lock(m_page->mutex);
        m_page->quit = true;
        if (m_page->host)
            PostMessageW(m_page->host, WM_CLOSE, 0, 0);
    }
    closing().add(std::move(m_page->thread), m_page->done);
}

bool BrowserSource::addToGraph(SourceFrameContext &frame, SourcePicture &picture)
{
    return m_capture->addToGraph(frame, picture);
}

std::string BrowserSource::status() const
{
    std::lock_guard lock(m_page->mutex);
    if (!m_page->status.empty())
        return m_page->status;
    return std::to_string(m_page->settings.width) + "×" + std::to_string(m_page->settings.height);
}

std::shared_ptr<media::AudioInput> BrowserSource::audio() const
{
    return m_page->audio;
}

void BrowserSource::setOnAir(OnAir state, double)
{
    const bool onAir = state != OnAir::Off;
    if (onAir && !m_wasOnAir && m_refreshOnAir)
        refresh();
    m_wasOnAir = onAir;
}

void BrowserSource::refresh()
{
    m_page->post(kMessageRefresh);
}

void BrowserSource::devtools(const std::string &method, const std::string &parameters)
{
    {
        std::lock_guard lock(m_page->mutex);
        m_page->calls.emplace_back(widen(method), widen(parameters));
    }
    m_page->post(kMessageDevtools);
}

void BrowserSource::openWindow()
{
    m_page->post(kMessageWindow);
}

} // namespace flux::broadcaster::engine
