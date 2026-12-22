#include "slideshow-source.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <random>
#include <sstream>

namespace flux::broadcaster::engine {

namespace {

bool is_image_file(const std::filesystem::path &path)
{
    std::string ext = path.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    for (const char *known : {".png", ".jpg", ".jpeg", ".jpe", ".bmp", ".gif", ".tif", ".tiff", ".webp", ".jxr", ".ico", ".exr"})
        if (ext == known)
            return true;
    return false;
}

} // namespace

SlideshowSettings slideshow_settings(const SourceSettings &settings)
{
    const auto get = [&](const char *key, const char *fallback) {
        const auto found = settings.find(key);
        return found == settings.end() ? std::string(fallback) : found->second;
    };
    SlideshowSettings result;
    std::istringstream list(get("files", ""));
    for (std::string line; std::getline(list, line);) {
        while (!line.empty() && (line.back() == '\\r' || line.back() == ' '))
            line.pop_back();
        if (!line.empty())
            result.files.push_back(line);
    }
    if (const std::string folder = get("folder", ""); !folder.empty()) {
        std::error_code error;
        std::vector<std::string> found;
        const std::filesystem::path root{std::u8string(folder.begin(), folder.end())};
        for (const auto &entry : std::filesystem::directory_iterator(root, error))
            if (entry.is_regular_file(error) && is_image_file(entry.path())) {
                const std::u8string utf8 = entry.path().u8string();
                found.emplace_back(utf8.begin(), utf8.end());
            }
        std::sort(found.begin(), found.end());
        result.files.insert(result.files.end(), found.begin(), found.end());
    }
    result.intervalSeconds = std::clamp(std::atof(get("interval", "5").c_str()), 0.5, 3600.0);
    result.loop = get("loop", "1") == "1";
    result.shuffle = get("shuffle", "0") == "1";
    return result;
}

SlideshowSource::SlideshowSource(SlideshowSettings settings) : m_settings(std::move(settings))
{
    if (m_settings.files.empty()) {
        setStatus("No images");
        return;
    }
    reorder(0);
    request(0);
    setStatus(std::to_string(m_settings.files.size()) + (m_settings.files.size() == 1 ? " image" : " images"));
}

SlideshowSource::~SlideshowSource()
{
    /* A decode still running owns nothing of ours but its result. */
    if (m_pending.valid())
        m_pending.wait();
}

/* The order of one pass; a shuffled one starts with `first`'s image. */
void SlideshowSource::reorder(std::size_t first)
{
    m_order.resize(m_settings.files.size());
    for (std::size_t i = 0; i < m_order.size(); ++i)
        m_order[i] = i;
    if (m_settings.shuffle && m_order.size() > 1) {
        static std::mt19937 random{std::random_device{}()};
        std::shuffle(m_order.begin(), m_order.end(), random);
        (void)first;
    }
}

void SlideshowSource::request(std::size_t position)
{
    if (m_order.empty() || m_pending.valid())
        return;
    m_requested = true;
    m_requestedPosition = position;
    const std::string path = m_settings.files[m_order[position % m_order.size()]];
    m_pending = std::async(std::launch::async, [path, position] {
        Decoded result;
        result.position = position;
        decode_image_file(path, result.pixels, result.width, result.height, result.error);
        return result;
    });
}

bool SlideshowSource::addToGraph(SourceFrameContext &frame, SourcePicture &picture)
{
    if (m_order.empty())
        return false;
    const double now = frame.timeSeconds;

    const bool due = !m_hasPicture || now - m_shownAt >= m_settings.intervalSeconds;
    const bool last = m_position + 1 >= m_order.size();
    const bool stays = m_hasPicture && last && !m_settings.loop;

    if (m_pending.valid() && m_pending.wait_for(std::chrono::seconds(0)) == std::future_status::ready &&
        (due || !m_hasPicture) && !stays) {
        Decoded next = m_pending.get();
        if (next.pixels.empty()) {
            /* Unreadable: on to the next, and give up when all of them fail. */
            setStatus(next.error);
            if (++m_failures >= int(m_order.size())) {
                m_failures = 0;
                setStatus("None of the images can be read");
            } else {
                m_position = m_hasPicture ? m_position : next.position;
                request(next.position + 1 >= m_order.size() ? 0 : next.position + 1);
            }
        } else {
            m_failures = 0;
            if (m_texture) {
                m_retired.push_back(std::move(m_texture));
                while (m_retired.size() > 4)
                    m_retired.pop_front();
            }
            m_texture = upload_bgra_image(frame, next.pixels.data(), next.width, next.height);
            m_fresh = true;
            setSize(next.width, next.height);
            m_position = next.position;
            m_shownAt = now;
            m_hasPicture = true;
            setStatus(std::to_string(m_position + 1) + " / " + std::to_string(m_order.size()) + " · " +
                      std::to_string(next.width) + "×" + std::to_string(next.height));
            /* The one after it, in the background (a new pass reshuffles). */
            std::size_t following = m_position + 1;
            if (following >= m_order.size()) {
                if (!m_settings.loop)
                    following = m_position;
                else {
                    following = 0;
                    reorder(0);
                }
            }
            if (m_order.size() > 1 || m_settings.loop)
                request(following);
        }
    }

    if (!m_hasPicture || !m_texture)
        return false;
    const std::uint32_t w = width(), h = height();
    picture.texture = frame.graph.importTexture(
        m_texture.Get(), {w, h, DXGI_FORMAT_B8G8R8A8_UNORM},
        m_fresh ? D3D12_RESOURCE_STATE_COPY_DEST : D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, "Slideshow");
    m_fresh = false;
    picture.layout = PixelLayout::Rgba;
    picture.format = DXGI_FORMAT_B8G8R8A8_UNORM;
    picture.width = w;
    picture.height = h;
    return true;
}

std::string SlideshowSource::status() const
{
    std::lock_guard lock(m_statusMutex);
    return m_status;
}

void SlideshowSource::setStatus(std::string text)
{
    std::lock_guard lock(m_statusMutex);
    m_status = std::move(text);
}

} // namespace flux::broadcaster::engine
