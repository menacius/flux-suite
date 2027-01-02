#include "web-dock-item.h"

#include "engine/safe-mode.h"
#include "ui/workspace.h"

#include <QCoreApplication>
#include <QDir>
#include <QEvent>
#include <QQuickWindow>
#include <QUrl>

#include <windows.h>

#include <objbase.h>

#include <WebView2.h>
#include <wrl.h>

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

struct WebDockItem::View {
    HWND window = nullptr;
    ComPtr<ICoreWebView2Controller> controller;
    ComPtr<ICoreWebView2> page;
    std::wstring themeScript; /* its id */
    RECT placed{};
    POINT screen{};
    bool shown = false;
    bool creating = false;
    bool gone = false;

    ~View() { close(); }
    void close()
    {
        if (controller)
            controller->Close();
        controller.Reset();
        page.Reset();
        themeScript.clear();
        if (window && IsWindow(window))
            DestroyWindow(window);
        window = nullptr;
        shown = false;
        placed = {};
    }
};

namespace {

HWND handle_of(QQuickWindow *window)
{
    return window ? reinterpret_cast<HWND>(window->winId()) : nullptr;
}

HWND create_host(HWND parent)
{
    static const ATOM registered = [] {
        WNDCLASSEXW description{sizeof(description)};
        description.lpfnWndProc = DefWindowProcW;
        description.hInstance = GetModuleHandleW(nullptr);
        description.lpszClassName = L"FluxBroadcasterWebDock";
        description.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
        return RegisterClassExW(&description);
    }();
    (void)registered;
    return CreateWindowExW(0, L"FluxBroadcasterWebDock", L"", WS_CHILD | WS_CLIPSIBLINGS | WS_CLIPCHILDREN, 0, 0, 1, 1,
                           parent, nullptr, GetModuleHandleW(nullptr), nullptr);
}

} // namespace

WebDockItem::WebDockItem(QQuickItem *parent)
    : QQuickItem(parent), m_view(std::make_shared<View>())
{
    m_timer.setInterval(50);
    connect(&m_timer, &QTimer::timeout, this, &WebDockItem::follow);
    m_timer.start();
    qApp->installEventFilter(this);
}

WebDockItem::~WebDockItem()
{
    m_view->gone = true;
    m_view->close();
}

void WebDockItem::setUrl(const QString &url)
{
    if (url == m_url)
        return;
    m_url = url;
    emit urlChanged();
    navigate();
}

void WebDockItem::setProfile(const QString &profile)
{
    /* It names a folder. */
    QString safe;
    for (const QChar c : profile)
        if ((c.unicode() < 128 && c.isLetterOrNumber()) || c == QLatin1Char('-'))
            safe += c;
    if (safe == m_profile)
        return;
    m_profile = safe;
    m_view->close(); /* opens again, in that folder */
    emit urlChanged();
}

void WebDockItem::setColorScheme(const QString &scheme)
{
    if (scheme == m_scheme)
        return;
    m_scheme = scheme;
    emit urlChanged();
    if (m_view->page)
        applyScheme();
}

/* Pages that follow the system's choice are told it; Twitch keeps its own in
 * the page's storage, which is set before its scripts run. */
void WebDockItem::applyScheme()
{
    const bool dark = m_scheme == QLatin1String("dark");
    ComPtr<ICoreWebView2_13> page13;
    ComPtr<ICoreWebView2Profile> profile;
    if (SUCCEEDED(m_view->page.As(&page13)) && SUCCEEDED(page13->get_Profile(&profile)))
        profile->put_PreferredColorScheme(m_scheme.isEmpty() ? COREWEBVIEW2_PREFERRED_COLOR_SCHEME_AUTO
                                          : dark            ? COREWEBVIEW2_PREFERRED_COLOR_SCHEME_DARK
                                                            : COREWEBVIEW2_PREFERRED_COLOR_SCHEME_LIGHT);
    if (!m_view->themeScript.empty()) {
        m_view->page->RemoveScriptToExecuteOnDocumentCreated(m_view->themeScript.c_str());
        m_view->themeScript.clear();
    }
    if (m_scheme.isEmpty())
        return navigate();
    const std::wstring script = std::wstring(L"try { if (/(^|\\.)twitch\\.tv$/.test(location.hostname)) "
                                             L"localStorage.setItem('twilight.theme', '") +
                                (dark ? L"1" : L"0") + L"') } catch (e) {}";
    const std::shared_ptr<View> view = m_view;
    m_view->page->AddScriptToExecuteOnDocumentCreated(
        script.c_str(), Callback<ICoreWebView2AddScriptToExecuteOnDocumentCreatedCompletedHandler>(
                            [this, view](HRESULT result, LPCWSTR id) -> HRESULT {
                                /* The item is there unless its view says it is gone. */
                                if (view->gone || !view->page)
                                    return S_OK;
                                if (SUCCEEDED(result) && id)
                                    view->themeScript = id;
                                /* The page (again), now that the script runs before it: a
                                 * reload would stop a load that is still on its way. */
                                navigate();
                                return S_OK;
                            })
                            .Get());
}

void WebDockItem::setCovered(bool covered)
{
    if (covered == m_covered)
        return;
    m_covered = covered;
    emit coveredChanged();
    follow();
}

void WebDockItem::setStopAt(const QString &address)
{
    if (address == m_stopAt)
        return;
    m_stopAt = address;
    emit urlChanged();
}

void WebDockItem::setProblem(const QString &problem)
{
    if (problem == m_problem)
        return;
    m_problem = problem;
    emit problemChanged();
}

void WebDockItem::reload()
{
    if (m_view->page)
        m_view->page->Reload();
    else
        m_view->close(); /* and opens again */
}

void WebDockItem::navigate()
{
    if (!m_view->page || m_url.isEmpty())
        return;
    const QString address = QUrl::fromUserInput(m_url).toString(QUrl::FullyEncoded);
    m_view->page->Navigate(reinterpret_cast<const wchar_t *>(address.utf16()));
}

/* Redirects too are told here, each with its whole address. */
void WebDockItem::watchAddress()
{
    const std::shared_ptr<View> view = m_view;
    EventRegistrationToken token{};
    view->page->add_NavigationStarting(
        Callback<ICoreWebView2NavigationStartingEventHandler>(
            [this, view](ICoreWebView2 *, ICoreWebView2NavigationStartingEventArgs *args) -> HRESULT {
                if (view->gone || m_stopAt.isEmpty())
                    return S_OK;
                LPWSTR text = nullptr;
                if (FAILED(args->get_Uri(&text)) || !text)
                    return S_OK;
                const QString address = QString::fromWCharArray(text);
                CoTaskMemFree(text);
                if (QUrl(address).adjusted(QUrl::RemoveQuery | QUrl::RemoveFragment) != QUrl(m_stopAt))
                    return S_OK;
                args->put_Cancel(TRUE);
                /* Not from within the browser's call: the answer closes it. */
                QMetaObject::invokeMethod(this, [this, address] { emit arrived(address); }, Qt::QueuedConnection);
                return S_OK;
            })
            .Get(),
        &token);
}

/* Another window (a dock window): the page goes with the item, at once, as the
 * old one may be about to close with its children. */
void WebDockItem::itemChange(ItemChange change, const ItemChangeData &value)
{
    if (change == ItemSceneChange && m_view->window && IsWindow(m_view->window)) {
        ShowWindow(m_view->window, SW_HIDE);
        m_view->shown = false;
        m_view->placed = {};
        const HWND parent = handle_of(value.window);
        SetParent(m_view->window, parent ? parent : HWND_MESSAGE);
        if (parent && m_view->controller)
            m_view->controller->put_ParentWindow(m_view->window);
    }
    QQuickItem::itemChange(change, value);
}

/* A click into the interface takes the keyboard back from the page. */
bool WebDockItem::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::MouseButtonPress && window() && watched == window() && m_view->window) {
        const HWND focus = GetFocus();
        if (focus && (focus == m_view->window || IsChild(m_view->window, focus)))
            SetFocus(handle_of(window()));
    }
    return false;
}

void WebDockItem::follow()
{
    if (m_view->window && !IsWindow(m_view->window)) {
        m_view->window = nullptr;
        m_view->close();
    }
    const bool wanted = window() && window()->isVisible() && isVisible() && !m_covered && width() >= 2 && height() >= 2;
    if (wanted && !m_view->window)
        open();
    if (!m_view->window)
        return;
    if (wanted) {
        const qreal ratio = window()->effectiveDevicePixelRatio();
        const QRectF scene = mapRectToScene(boundingRect());
        const RECT rect{LONG(std::lround(scene.left() * ratio)), LONG(std::lround(scene.top() * ratio)),
                        LONG(std::lround(scene.right() * ratio)), LONG(std::lround(scene.bottom() * ratio))};
        if (!EqualRect(&rect, &m_view->placed) || !m_view->shown) {
            SetWindowPos(m_view->window, HWND_TOP, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top,
                         SWP_NOACTIVATE | SWP_SHOWWINDOW);
            m_view->placed = rect;
            if (m_view->controller) {
                m_view->controller->put_Bounds(RECT{0, 0, rect.right - rect.left, rect.bottom - rect.top});
                m_view->controller->put_IsVisible(TRUE);
            }
            m_view->shown = true;
        }
        /* The page's own lists and menus open where the window now is. */
        POINT screen{};
        ClientToScreen(m_view->window, &screen);
        if (m_view->controller && (screen.x != m_view->screen.x || screen.y != m_view->screen.y)) {
            m_view->screen = screen;
            m_view->controller->NotifyParentWindowPositionChanged();
        }
    } else if (m_view->shown) {
        ShowWindow(m_view->window, SW_HIDE);
        if (m_view->controller)
            m_view->controller->put_IsVisible(FALSE);
        m_view->shown = false;
    }
}

void WebDockItem::open()
{
    if (flux::broadcaster::safe_mode())
        return setProblem(tr("Safe mode: browser docks are not opened."));
    if (m_view->creating)
        return;
    m_view->window = create_host(handle_of(window()));
    if (!m_view->window)
        return;
    m_view->creating = true;
    setProblem({});
    const QString folder = QDir::toNativeSeparators(
        Workspace::instance()->dataRoot() +
        (m_profile.isEmpty() ? QStringLiteral("/browser/docks") : QStringLiteral("/browser/accounts/") + m_profile));
    QDir().mkpath(folder);
    const std::shared_ptr<View> view = m_view;
    /* The item may be gone by the time the browser answers. */
    const auto failed = [this, view](HRESULT result) {
        view->creating = true; /* no new attempt until Reload */
        if (!view->gone)
            setProblem(tr("The page could not open (0x%1).").arg(quint32(result), 8, 16, QLatin1Char('0')));
    };
    const HRESULT asked = CreateCoreWebView2EnvironmentWithOptions(
        nullptr, reinterpret_cast<const wchar_t *>(folder.utf16()), nullptr,
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
            [this, view, failed](HRESULT result, ICoreWebView2Environment *environment) -> HRESULT {
                if (view->gone || !view->window)
                    return view->creating = false, S_OK;
                if (FAILED(result) || !environment)
                    return failed(result), S_OK;
                const HRESULT opening = environment->CreateCoreWebView2Controller(
                    view->window, Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                                      [this, view, failed](HRESULT opened, ICoreWebView2Controller *controller) -> HRESULT {
                                          if (view->gone || !view->window) {
                                              if (controller)
                                                  controller->Close();
                                              return view->creating = false, S_OK;
                                          }
                                          if (FAILED(opened) || !controller)
                                              return failed(opened), S_OK;
                                          view->creating = false;
                                          view->controller = controller;
                                          controller->get_CoreWebView2(&view->page);
                                          watchAddress();
                                          view->placed = {};
                                          view->shown = false;
                                          applyScheme(); /* and the page */
                                          follow();
                                          return S_OK;
                                      })
                                      .Get());
                if (FAILED(opening))
                    failed(opening);
                return S_OK;
            })
            .Get());
    if (FAILED(asked))
        failed(asked);
}
