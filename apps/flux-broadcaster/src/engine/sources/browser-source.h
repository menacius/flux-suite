#pragma once

/* A web page as a source (alerts, overlays, chat), drawn by the Edge WebView2
 * runtime that is part of Windows 11.
 *
 * The page draws into a composition visual that is on no window, and
 * Windows Graphics Capture takes that visual as a texture: no pixels go
 * through system memory, and what the page leaves transparent stays so.
 * Each source has a browser of its own (a profile folder with its cookies and
 * storage), so its sound can be taken alone, by process loopback. */

#include "graphics-capture-source.h"

#include <memory>
#include <string>

namespace flux::broadcaster::engine {

struct BrowserSettings {
    std::string url;     /* http(s), file, or a path to an HTML file */
    std::uint32_t width = 1920, height = 1080;
    std::string css;     /* added to every page */
    /* "mixer": a channel of the mixer (heard on the computer too), "desktop":
     * only played on the computer, "off": muted. */
    std::string audio = "mixer";
    bool refreshOnAir = false; /* load again when it comes into the program */
    std::string profile; /* names its folder of cookies and storage */
};

/* Where browser sources keep their profiles; before the first one opens. */
void set_browser_data_folder(const std::string &folder);
/* The installed WebView2 runtime's version; empty without one. */
std::string browser_runtime_version();

class BrowserSource final : public Source {
public:
    BrowserSource(D3D11Bridge &bridge, BrowserSettings settings);
    ~BrowserSource() override;

    SourceKind kind() const override { return SourceKind::Browser; }
    bool addToGraph(SourceFrameContext &frame, SourcePicture &picture) override;
    std::string status() const override;
    std::shared_ptr<media::AudioInput> audio() const override;
    void setOnAir(OnAir state, double timeSeconds) override;

    /* Any thread. */
    void refresh();
    /* Opens the page in an ordinary window with the same cookies, to sign in
     * or set it up; the source loads again when the window closes. */
    void openWindow();
    /* A DevTools protocol call on the page (input, from the Interact window),
     * its parameters as JSON. */
    void devtools(const std::string &method, const std::string &parameters);

private:
    struct Page;
    std::shared_ptr<Page> m_page; /* its own thread, which ends after the source */
    std::unique_ptr<GraphicsCaptureSource> m_capture;
    bool m_refreshOnAir;
    bool m_wasOnAir = false;
};

} // namespace flux::broadcaster::engine
