#include "subtitle-overlay.h"

#include <climits>
#include <chrono>
#include <windows.h>

#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>

namespace flux::broadcaster::engine {

namespace {

using Microsoft::WRL::ComPtr;

D2D1_COLOR_F d2d_color(std::uint32_t argb)
{
    return D2D1::ColorF(float((argb >> 16) & 0xFF) / 255, float((argb >> 8) & 0xFF) / 255, float(argb & 0xFF) / 255,
                        float((argb >> 24) & 0xFF) / 255);
}

std::wstring wide_of(const std::string &text)
{
    const int length = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
    std::wstring wide(std::size_t(std::max(1, length)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, wide.data(), length);
    wide.resize(wide.size() - 1);
    return wide;
}

/* A span's own colour, given to the layout as the run's drawing effect. */
class ColorEffect final : public IUnknown {
public:
    explicit ColorEffect(std::uint32_t color) : color(color) {}
    const std::uint32_t color;
    ULONG STDMETHODCALLTYPE AddRef() override { return ++m_refs; }
    ULONG STDMETHODCALLTYPE Release() override
    {
        const ULONG left = --m_refs;
        if (!left)
            delete this;
        return left;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void **out) override
    {
        if (id != __uuidof(IUnknown)) {
            *out = nullptr;
            return E_NOINTERFACE;
        }
        *out = this;
        AddRef();
        return S_OK;
    }

private:
    std::atomic<ULONG> m_refs{1};
};

/* Draws the glyphs as shapes, so that they can have an outline. The layout is
 * drawn once for each pass: shadow and outline under all the letters. */
class OutlineRenderer final : public IDWriteTextRenderer {
public:
    enum class Pass { Shadow, Outline, Fill };

    OutlineRenderer(ID2D1Factory *factory, ID2D1RenderTarget *target, ID2D1SolidColorBrush *brush,
                    const SubtitleSettings &settings, float outline)
        : m_factory(factory), m_target(target), m_brush(brush), m_settings(settings), m_outline(outline)
    {
        D2D1_STROKE_STYLE_PROPERTIES round{};
        round.startCap = round.endCap = round.dashCap = D2D1_CAP_STYLE_ROUND;
        round.lineJoin = D2D1_LINE_JOIN_ROUND;
        round.miterLimit = 1;
        factory->CreateStrokeStyle(round, nullptr, 0, &m_round);
    }

    Pass pass = Pass::Fill;
    float shift = 0; /* the shadow's */

    HRESULT STDMETHODCALLTYPE DrawGlyphRun(void *, FLOAT x, FLOAT y, DWRITE_MEASURING_MODE,
                                           const DWRITE_GLYPH_RUN *run, const DWRITE_GLYPH_RUN_DESCRIPTION *,
                                           IUnknown *effect) override
    {
        ComPtr<ID2D1PathGeometry> path;
        ComPtr<ID2D1GeometrySink> sink;
        if (FAILED(m_factory->CreatePathGeometry(&path)) || FAILED(path->Open(&sink)))
            return E_FAIL;
        const HRESULT outlined = run->fontFace->GetGlyphRunOutline(
            run->fontEmSize, run->glyphIndices, run->glyphAdvances, run->glyphOffsets, run->glyphCount,
            run->isSideways, run->bidiLevel & 1, sink.Get());
        if (FAILED(sink->Close()) || FAILED(outlined))
            return E_FAIL;
        paint(path.Get(), D2D1::Matrix3x2F::Translation(x + shift, y + shift), effect);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DrawUnderline(void *, FLOAT x, FLOAT y, const DWRITE_UNDERLINE *line,
                                            IUnknown *effect) override
    {
        ComPtr<ID2D1RectangleGeometry> rect;
        if (FAILED(m_factory->CreateRectangleGeometry(
                D2D1::RectF(0, line->offset, line->width, line->offset + line->thickness), &rect)))
            return E_FAIL;
        paint(rect.Get(), D2D1::Matrix3x2F::Translation(x + shift, y + shift), effect);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DrawStrikethrough(void *, FLOAT, FLOAT, const DWRITE_STRIKETHROUGH *, IUnknown *) override
    {
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DrawInlineObject(void *, FLOAT, FLOAT, IDWriteInlineObject *, BOOL, BOOL,
                                               IUnknown *) override
    {
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE IsPixelSnappingDisabled(void *, BOOL *disabled) override
    {
        *disabled = FALSE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetCurrentTransform(void *, DWRITE_MATRIX *matrix) override
    {
        *matrix = {1, 0, 0, 1, 0, 0};
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetPixelsPerDip(void *, FLOAT *value) override
    {
        *value = 1;
        return S_OK;
    }
    /* Lives on the stack of the drawing. */
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void **out) override
    {
        if (id != __uuidof(IUnknown) && id != __uuidof(IDWritePixelSnapping) && id != __uuidof(IDWriteTextRenderer)) {
            *out = nullptr;
            return E_NOINTERFACE;
        }
        *out = static_cast<IDWriteTextRenderer *>(this);
        return S_OK;
    }

private:
    void paint(ID2D1Geometry *shape, const D2D1_MATRIX_3X2_F &where, IUnknown *effect)
    {
        m_target->SetTransform(where);
        if (pass == Pass::Fill) {
            const auto *own = static_cast<ColorEffect *>(effect);
            m_brush->SetColor(d2d_color(own ? own->color : m_settings.color));
            m_target->FillGeometry(shape, m_brush);
        } else {
            /* The shadow is the outlined letter, see-through black. */
            m_brush->SetColor(pass == Pass::Shadow ? D2D1::ColorF(0, 0, 0, 0.6f) : d2d_color(m_settings.outlineColor));
            if (m_outline > 0)
                m_target->DrawGeometry(shape, m_brush, m_outline * 2, m_round.Get());
            if (pass == Pass::Shadow)
                m_target->FillGeometry(shape, m_brush);
        }
        m_target->SetTransform(D2D1::Matrix3x2F::Identity());
    }

    ID2D1Factory *m_factory;
    ID2D1RenderTarget *m_target;
    ID2D1SolidColorBrush *m_brush;
    const SubtitleSettings &m_settings;
    const float m_outline;
    ComPtr<ID2D1StrokeStyle> m_round;
};

} // namespace

namespace {

/* A picture subtitle on a picture of this size: scaled by the width, centred
 * as the canvas it was made for, and kept inside. */
std::shared_ptr<const SubtitleBitmap> draw_picture(const SubtitlePicture &source, std::uint32_t width,
                                                   std::uint32_t height)
{
    int left = INT_MAX, top = INT_MAX, right = INT_MIN, bottom = INT_MIN;
    for (const SubtitlePicture::Rect &r : source.rects) {
        left = std::min(left, r.x);
        top = std::min(top, r.y);
        right = std::max(right, r.x + r.width);
        bottom = std::max(bottom, r.y + r.height);
    }
    if (left >= right || top >= bottom || right - left > 8192 || bottom - top > 8192 || width < 16 || height < 16)
        return nullptr;
    const int boxWidth = right - left, boxHeight = bottom - top;
    /* Premultiplied, so that scaling leaves no dark edges. */
    std::vector<std::uint8_t> box(std::size_t(boxWidth) * std::size_t(boxHeight) * 4, 0);
    for (const SubtitlePicture::Rect &r : source.rects) {
        std::size_t at = 0, end = std::size_t(r.width) * std::size_t(r.height);
        for (std::size_t i = 0; i + 1 < r.runs.size(); i += 2) {
            const std::uint32_t color = r.palette[r.runs[i + 1]];
            const std::uint32_t a = color >> 24;
            for (int k = 0; k < r.runs[i] && at < end; ++k, ++at) {
                if (!a)
                    continue;
                const std::size_t x = std::size_t(r.x - left) + at % std::size_t(r.width);
                const std::size_t y = std::size_t(r.y - top) + at / std::size_t(r.width);
                std::uint8_t *to = box.data() + (y * std::size_t(boxWidth) + x) * 4;
                to[0] = std::uint8_t((color & 0xFF) * a / 255);
                to[1] = std::uint8_t(((color >> 8) & 0xFF) * a / 255);
                to[2] = std::uint8_t(((color >> 16) & 0xFF) * a / 255);
                to[3] = std::uint8_t(a);
            }
        }
    }
    const int canvasWidth = source.width > 0 ? source.width : std::max(right, 720);
    const int canvasHeight = source.height > 0 ? source.height : std::max(bottom, 576);
    const double scale = double(width) / canvasWidth;
    auto out = std::make_shared<SubtitleBitmap>();
    out->width = std::uint32_t(std::clamp(int(std::lround(boxWidth * scale)), 1, int(width)));
    out->height = std::uint32_t(std::clamp(int(std::lround(boxHeight * scale)), 1, int(height)));
    const double y = (double(height) - canvasHeight * scale) / 2 + top * scale;
    out->x = std::clamp(int(std::lround(left * scale)), 0, int(width - out->width));
    out->y = std::clamp(int(std::lround(y)), 0, int(height - out->height));
    out->pixels.resize(std::size_t(out->width) * out->height * 4);
    for (std::uint32_t row = 0; row < out->height; ++row) {
        const double sy = std::clamp((row + 0.5) * boxHeight / out->height - 0.5, 0.0, double(boxHeight - 1));
        const int y0 = int(sy), y1 = std::min(y0 + 1, boxHeight - 1);
        for (std::uint32_t column = 0; column < out->width; ++column) {
            const double sx = std::clamp((column + 0.5) * boxWidth / out->width - 0.5, 0.0, double(boxWidth - 1));
            const int x0 = int(sx), x1 = std::min(x0 + 1, boxWidth - 1);
            const double fx = sx - x0, fy = sy - y0;
            for (int c = 0; c < 4; ++c) {
                const auto at = [&](int x, int yy) { return double(box[(std::size_t(yy) * boxWidth + x) * 4 + c]); };
                const double value = (at(x0, y0) * (1 - fx) + at(x1, y0) * fx) * (1 - fy) +
                                     (at(x0, y1) * (1 - fx) + at(x1, y1) * fx) * fy;
                out->pixels[(std::size_t(row) * out->width + column) * 4 + c] = std::uint8_t(value + 0.5);
            }
        }
    }
    return out;
}

} // namespace

std::shared_ptr<const SubtitleBitmap> draw_subtitle(const SubtitleCue &cue, const SubtitleSettings &s,
                                                    std::uint32_t width, std::uint32_t height)
{
    if (cue.picture)
        return draw_picture(*cue.picture, width, height);
    ComPtr<ID2D1Factory> d2d;
    ComPtr<IDWriteFactory> write;
    ComPtr<IWICImagingFactory> wic;
    if (width < 16 || height < 16 || cue.text.empty() ||
        FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d.GetAddressOf())) ||
        FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown **>(write.GetAddressOf()))) ||
        FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))))
        return nullptr;

    const float scale = float(height) / 1080.0f;
    const float size = std::max(6.0f, float(s.size) * scale);
    const float outline = std::max(0.0f, float(s.outline) * scale);
    const float shadow = s.shadow ? std::max(1.0f, size * 0.07f) : 0.0f;
    ComPtr<IDWriteTextFormat> format;
    const std::wstring family = wide_of(s.font.empty() ? std::string("Arial") : s.font);
    if (FAILED(write->CreateTextFormat(family.c_str(), nullptr,
                                       s.bold ? DWRITE_FONT_WEIGHT_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
                                       s.italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL,
                                       DWRITE_FONT_STRETCH_NORMAL, size, L"", &format)))
        return nullptr;
    format->SetTextAlignment(s.align == "left"    ? DWRITE_TEXT_ALIGNMENT_LEADING
                             : s.align == "right" ? DWRITE_TEXT_ALIGNMENT_TRAILING
                                                  : DWRITE_TEXT_ALIGNMENT_CENTER);
    const float marginX = float(width) * float(std::clamp(s.marginH, 0.0, 45.0)) / 100.0f;
    const float marginY = float(height) * float(std::clamp(s.marginV, 0.0, 45.0)) / 100.0f;
    ComPtr<IDWriteTextLayout> layout;
    const float room = std::max(16.0f, float(width) - 2 * marginX);
    if (FAILED(write->CreateTextLayout(cue.text.c_str(), UINT32(cue.text.size()), format.Get(), room, float(height),
                                       &layout)))
        return nullptr;
    if (s.fileStyles)
        for (const SubtitleSpan &span : cue.spans) {
            const DWRITE_TEXT_RANGE range{span.start, span.length};
            if (span.italic)
                layout->SetFontStyle(DWRITE_FONT_STYLE_ITALIC, range);
            if (span.bold)
                layout->SetFontWeight(DWRITE_FONT_WEIGHT_BOLD, range);
            if (span.underline)
                layout->SetUnderline(TRUE, range);
            if (span.color) {
                ComPtr<IUnknown> effect;
                effect.Attach(new ColorEffect(span.color));
                layout->SetDrawingEffect(effect.Get(), range);
            }
        }
    /* The line spacing asked for, on the font's own. */
    DWRITE_LINE_METRICS lines[64];
    UINT32 count = 0;
    if (FAILED(layout->GetLineMetrics(lines, 64, &count)) || !count)
        return nullptr;
    if (std::abs(s.lineSpacing - 1.0) > 0.01)
        layout->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM,
                               lines[0].height * float(std::clamp(s.lineSpacing, 0.6, 2.5)),
                               lines[0].baseline * float(std::clamp(s.lineSpacing, 0.6, 2.5)));
    DWRITE_TEXT_METRICS metrics{};
    if (FAILED(layout->GetMetrics(&metrics)) || FAILED(layout->GetLineMetrics(lines, 64, &count)))
        return nullptr;

    const float boxX = s.box ? size * 0.3f : 0.0f;
    const float pad = std::ceil(outline + shadow + boxX + size * 0.2f); /* italics lean out */
    const float left = marginX + metrics.left;
    const float top = s.vertical == "top"      ? marginY
                      : s.vertical == "middle" ? (float(height) - metrics.height) / 2
                                               : float(height) - marginY - metrics.height;
    const int x = int(std::floor(left - pad)), y = int(std::floor(top - pad));
    const UINT w = UINT(std::min(float(width) * 2, std::ceil(metrics.width + 2 * pad) + 1));
    const UINT h = UINT(std::min(float(height) * 2, std::ceil(metrics.height + 2 * pad) + 1));

    ComPtr<IWICBitmap> bitmap;
    ComPtr<ID2D1RenderTarget> target;
    ComPtr<ID2D1SolidColorBrush> brush;
    if (FAILED(wic->CreateBitmap(w, h, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bitmap)) ||
        FAILED(d2d->CreateWicBitmapRenderTarget(
            bitmap.Get(),
            D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
                                         D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
                                         96, 96),
            &target)) ||
        FAILED(target->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1), &brush)))
        return nullptr;
    /* The layout's own origin: its text starts metrics.left into it. */
    const D2D1_POINT_2F origin{marginX - float(x), top - float(y)};
    target->BeginDraw();
    target->Clear(D2D1::ColorF(0, 0, 0, 0));
    if (s.box) {
        brush->SetColor(d2d_color(s.boxColor));
        UINT32 at = 0;
        for (UINT32 i = 0; i < count; ++i) {
            const UINT32 letters = lines[i].length - lines[i].newlineLength - lines[i].trailingWhitespaceLength;
            DWRITE_HIT_TEST_METRICS hit[16];
            UINT32 hits = 0;
            if (letters && SUCCEEDED(layout->HitTestTextRange(at, letters, origin.x, origin.y, hit, 16, &hits)) && hits) {
                D2D1_RECT_F r{hit[0].left, hit[0].top, hit[0].left + hit[0].width, hit[0].top + hit[0].height};
                for (UINT32 k = 1; k < hits; ++k) {
                    r.left = std::min(r.left, hit[k].left);
                    r.right = std::max(r.right, hit[k].left + hit[k].width);
                }
                r.left -= boxX;
                r.right += boxX;
                target->FillRectangle(r, brush.Get());
            }
            at += lines[i].length;
        }
    }
    OutlineRenderer renderer(d2d.Get(), target.Get(), brush.Get(), s, outline);
    const auto draw = [&](OutlineRenderer::Pass pass, float shift) {
        renderer.pass = pass;
        renderer.shift = shift;
        layout->Draw(nullptr, &renderer, origin.x, origin.y);
    };
    if (s.shadow)
        draw(OutlineRenderer::Pass::Shadow, shadow);
    if (outline > 0)
        draw(OutlineRenderer::Pass::Outline, 0);
    draw(OutlineRenderer::Pass::Fill, 0);
    if (FAILED(target->EndDraw()))
        return nullptr;

    auto result = std::make_shared<SubtitleBitmap>();
    result->width = w;
    result->height = h;
    result->x = x;
    result->y = y;
    result->pixels.resize(std::size_t(w) * h * 4);
    if (FAILED(bitmap->CopyPixels(nullptr, w * 4, UINT(result->pixels.size()), result->pixels.data())))
        return nullptr;
    return result;
}

SubtitleOverlay::~SubtitleOverlay()
{
    {
        std::lock_guard lock(m_mutex);
        m_stop = true;
        m_abort = true;
    }
    m_wake.notify_all();
    if (m_thread.joinable())
        m_thread.join();
}

void SubtitleOverlay::wakeLocked()
{
    if (!m_thread.joinable())
        m_thread = std::thread([this] { run(); });
    m_wake.notify_all();
}

void SubtitleOverlay::setSettings(const SubtitleSettings &settings)
{
    std::lock_guard lock(m_mutex);
    if (settings == m_settings)
        return;
    const bool reload = settings.show != m_settings.show || settings.autoLoad != m_settings.autoLoad ||
                        settings.file != m_settings.file || settings.encoding != m_settings.encoding ||
                        settings.embedded != m_settings.embedded || settings.track != m_settings.track;
    SubtitleSettings before = m_settings;
    before.delay = settings.delay; /* the delay alone draws nothing again */
    m_settings = settings;
    if (before != settings) {
        ++m_style;
        m_drawn.clear();
    }
    if (reload && !m_media.empty()) {
        m_reload = true;
        m_abort = true;
        wakeLocked();
    }
}

void SubtitleOverlay::setMedia(const std::string &path, bool chosen, double fps)
{
    std::lock_guard lock(m_mutex);
    if (path == m_media && chosen == m_chosen && std::abs(fps - m_fps) < 0.001)
        return;
    m_media = path;
    m_chosen = chosen;
    m_fps = fps;
    m_track.reset();
    m_info = {};
    ++m_style;
    m_drawn.clear();
    m_reload = !path.empty();
    m_abort = true;
    if (m_reload)
        wakeLocked();
}

std::shared_ptr<const SubtitleBitmap> SubtitleOverlay::at(double seconds, std::uint32_t width, std::uint32_t height)
{
    std::lock_guard lock(m_mutex);
    if (!m_track || !m_settings.show)
        return nullptr;
    if (width != m_width || height != m_height) {
        m_width = width;
        m_height = height;
        ++m_style;
        m_drawn.clear();
    }
    int next = 0;
    const int now = m_track->at(seconds - m_settings.delay, &next);
    /* The one shown and the one that comes; while there is none, the two
     * that come. */
    const int count = int(m_track->segments.size());
    const int first = now >= 0 ? now : next;
    const int want[2] = {first < count ? first : -1, first + 1 < count ? first + 1 : -1};
    bool missing = false;
    for (const int segment : want)
        missing = missing || (segment >= 0 && !m_drawn.count(segment));
    m_want[0] = want[0];
    m_want[1] = want[1];
    if (missing)
        wakeLocked();
    const auto found = m_drawn.find(now);
    return found == m_drawn.end() ? nullptr : found->second;
}

SubtitleOverlay::Info SubtitleOverlay::info() const
{
    std::lock_guard lock(m_mutex);
    return m_info;
}

/* A longer reading of the same track: the lines drawn stay, but for the
 * last ones, which may have changed. */
void SubtitleOverlay::publishLocked(std::shared_ptr<SubtitleTrack> track)
{
    const int settled = m_track ? std::max(0, int(m_track->segments.size()) - 2) : 0;
    std::erase_if(m_drawn, [settled](const auto &entry) { return entry.first >= settled; });
    m_info.lines = int(track->segments.size());
    m_track = std::move(track);
}

void SubtitleOverlay::run()
{
    SetThreadDescription(GetCurrentThread(), L"Flux Broadcaster subtitles");
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const auto missing = [this] {
        for (const int segment : m_want)
            if (m_track && segment >= 0 && segment < int(m_track->segments.size()) && !m_drawn.count(segment))
                return segment;
        return -1;
    };
    /* The video's own track, while it is read through. */
    EmbeddedSubtitles embedded;
    bool reading = false;
    auto published = std::chrono::steady_clock::now();
    std::unique_lock lock(m_mutex);
    while (!m_stop) {
        if (m_reload) {
            m_reload = false;
            m_abort = false;
            const SubtitleSettings settings = m_settings;
            const std::string media = m_media;
            const bool chosen = m_chosen;
            const double fps = m_fps;
            lock.unlock();
            Info info;
            std::shared_ptr<SubtitleTrack> track;
            reading = false;
            embedded.close();
            if (settings.show) {
                if (embedded.open(media, &m_abort))
                    info.tracks = embedded.tracks();
                /* A chosen track, else a chosen file, a file beside the
                 * video, and the video's own. */
                const auto use = [&](int number) {
                    if (number <= 0 || !embedded.choose(number))
                        return false;
                    info.track = number;
                    info.reading = reading = true;
                    for (const EmbeddedSubtitle &t : info.tracks)
                        if (t.number == number)
                            info.format = t.format;
                    return true;
                };
                if (!use(settings.track)) {
                    if (chosen && !settings.file.empty())
                        info.file = settings.file;
                    else if (settings.autoLoad)
                        info.file = find_subtitle_file(media);
                    if (!info.file.empty()) {
                        track = load_subtitles(info.file, settings.encoding, fps, info.error);
                        if (track) {
                            info.format = track->format;
                            info.encoding = track->encoding;
                            info.lines = int(track->segments.size());
                        } else {
                            std::fprintf(stderr, "Flux Broadcaster: subtitles %s: %s\n", info.file.c_str(),
                                         info.error.c_str());
                        }
                    } else if (settings.embedded) {
                        use(embedded.automatic());
                    }
                }
            }
            if (!reading)
                embedded.close();
            published = {};
            lock.lock();
            /* Another file or setting meanwhile: read again. */
            if (m_reload || media != m_media)
                continue;
            m_track = std::move(track);
            m_info = std::move(info);
            m_want[0] = m_want[1] = -1;
            ++m_style;
            m_drawn.clear();
            continue;
        }
        if (const int segment = missing(); segment >= 0) {
            const SubtitleCue cue = m_track->segments[std::size_t(segment)];
            const SubtitleSettings settings = m_settings;
            const std::uint32_t width = m_width, height = m_height;
            const std::uint64_t style = m_style;
            lock.unlock();
            auto drawn = draw_subtitle(cue, settings, width, height);
            lock.lock();
            if (style == m_style) {
                /* Only those near the place are kept. */
                if (m_drawn.size() > 8)
                    m_drawn.clear();
                m_drawn[segment] = std::move(drawn);
            }
            continue;
        }
        if (reading) {
            lock.unlock();
            const bool more = embedded.read(64);
            /* What is there is shown while the rest is read. */
            std::shared_ptr<SubtitleTrack> track;
            const auto now = std::chrono::steady_clock::now();
            if (!more || now - published > std::chrono::milliseconds(500)) {
                published = now;
                track = embedded.track();
            }
            if (!more)
                embedded.close();
            lock.lock();
            reading = more;
            if (!m_reload && track)
                publishLocked(std::move(track));
            if (!m_reload)
                m_info.reading = more;
            continue;
        }
        m_wake.wait(lock);
    }
    lock.unlock();
    if (SUCCEEDED(com))
        CoUninitialize();
}

} // namespace flux::broadcaster::engine
