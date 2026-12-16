#include "title-source.h"

#include "../media/media-clock.h"

#include <atomic>
#include <cstdio>
#include <thread>

namespace flux::broadcaster::engine {

TitleSource::TitleSource(D3D12Context &context, std::shared_ptr<MotionLink> link, std::string titleId)
    : m_context(context), m_link(std::move(link)), m_titleId(std::move(titleId))
{
    static std::atomic<std::uint64_t> counter{0};
    m_key = "t" + std::to_string(++counter);
}

TitleSource::~TitleSource()
{
    m_link->detach(m_key);
}

void TitleSource::start()
{
    std::lock_guard lock(m_mutex);
    requestAttach();
}

/* With m_mutex held. Attaching may wait for the server to start, so it runs
 * on its own thread; that thread holds only a weak reference. */
void TitleSource::requestAttach()
{
    if (m_attaching)
        return;
    ID3D12Device *device = m_context.device();
    ComPtr<ID3D12Fence> release;
    HANDLE releaseHandle = nullptr;
    if (FAILED(device->CreateFence(0, D3D12_FENCE_FLAG_SHARED, IID_PPV_ARGS(&release))) ||
        FAILED(device->CreateSharedHandle(release.Get(), nullptr, GENERIC_ALL, nullptr, &releaseHandle))) {
        m_status = "Could not create a shared fence";
        m_retryAt = media::now_seconds() + 5.0;
        return;
    }
    if (m_release)
        m_stale.push_back(m_release);
    m_release = release;
    m_attaching = true;

    std::weak_ptr<TitleSource> weak = weak_from_this();
    std::thread([weak, link = m_link, key = m_key, titleId = m_titleId, releaseHandle] {
        MotionLink::Listener listener;
        listener.attached = [weak](const MotionLink::Attachment &attachment) {
            if (auto self = weak.lock())
                self->onAttached(attachment);
            else {
                for (HANDLE handle : attachment.textures)
                    if (handle)
                        CloseHandle(handle);
                if (attachment.readyFence)
                    CloseHandle(attachment.readyFence);
            }
        };
        listener.failed = [weak](const std::string &message) {
            if (auto self = weak.lock())
                self->onFailed(message);
        };
        listener.cueFrame = [weak](std::uint64_t serial, int state) {
            if (auto self = weak.lock()) {
                std::lock_guard lock(self->m_mutex);
                /* Only the state a command started (on air, outro); the
                 * outro ending on its own is not a command's result. */
                if (state == 0)
                    return;
                self->m_resultSerial = serial;
                self->m_resultState = state;
            }
        };
        listener.status = [weak](const MotionCueStatus &status) {
            if (auto self = weak.lock()) {
                std::lock_guard lock(self->m_mutex);
                self->m_cue = status;
            }
        };
        std::string error;
        const bool sent = link->attach(key, titleId, releaseHandle, std::move(listener), &error);
        CloseHandle(releaseHandle);
        if (!sent)
            if (auto self = weak.lock())
                self->onFailed(error);
    }).detach();
}

void TitleSource::onAttached(const MotionLink::Attachment &attachment)
{
    ID3D12Device *device = m_context.device();
    ComPtr<ID3D12Resource> textures[3];
    ComPtr<ID3D12Fence> ready;
    bool ok = attachment.readyFence && SUCCEEDED(device->OpenSharedHandle(attachment.readyFence, IID_PPV_ARGS(&ready)));
    for (int slot = 0; slot < 3; ++slot) {
        ok = ok && attachment.textures[slot] &&
             SUCCEEDED(device->OpenSharedHandle(attachment.textures[slot], IID_PPV_ARGS(&textures[slot])));
        if (textures[slot])
            textures[slot]->SetName(L"Flux Motion title");
    }
    for (HANDLE handle : attachment.textures)
        if (handle)
            CloseHandle(handle);
    if (attachment.readyFence)
        CloseHandle(attachment.readyFence);
    if (!ok) {
        onFailed("Could not open the title's shared textures");
        return;
    }

    std::lock_guard lock(m_mutex);
    for (auto &texture : m_textures)
        if (texture)
            m_stale.push_back(texture);
    if (m_ready)
        m_stale.push_back(m_ready);
    for (int slot = 0; slot < 3; ++slot)
        m_textures[slot] = textures[slot];
    m_ready = ready;
    m_width = attachment.width;
    m_height = attachment.height;
    m_attached = true;
    m_attaching = false;
    m_status = std::to_string(m_width) + "×" + std::to_string(m_height);
    setSize(m_width, m_height);
}

void TitleSource::onFailed(const std::string &message)
{
    std::lock_guard lock(m_mutex);
    m_attached = false;
    m_attaching = false;
    m_cue = {};
    m_status = message.empty() ? std::string("Flux Motion unavailable") : message;
    /* Try again in a while: the server may be restarting. */
    m_retryAt = media::now_seconds() + 5.0;
}

bool TitleSource::addToGraph(SourceFrameContext &frame, SourcePicture &picture)
{
    const std::uint64_t completed = frame.context.completedFrameValue();
    std::erase_if(m_retired, [&](const auto &entry) { return entry.second <= completed; });

    std::lock_guard lock(m_mutex);
    for (auto &stale : m_stale)
        m_retired.emplace_back(std::move(stale), frame.frameFenceValue);
    m_stale.clear();

    if (!m_attached) {
        if (!m_attaching && frame.timeSeconds >= m_retryAt)
            requestAttach();
        return false;
    }
    /* The newest frame the server finished; 0 before its first. */
    const std::uint64_t serial = m_ready->GetCompletedValue();
    if (serial == 0 || serial == UINT64_MAX)
        return false;
    /* The frame a cue changed reaches the program now: log how long after
     * the command (the phase 4 criterion is the next engine frame). */
    if (m_resultSerial && serial >= m_resultSerial) {
        const double delay = frame.timeSeconds - m_commandTime;
        std::fprintf(stderr, "[motion] %s on program at %.3f s: %.1f ms after the command\n",
                     m_resultState == 1 ? "cue" : "uncue", frame.timeSeconds, delay * 1000.0);
        m_resultSerial = 0;
    }
    ID3D12Resource *texture = m_textures[serial % 3].Get();
    picture.texture = frame.graph.importTexture(texture, {m_width, m_height, DXGI_FORMAT_R8G8B8A8_UNORM},
                                                D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COMMON,
                                                "Flux Motion title");
    picture.layout = PixelLayout::RgbaPremultiplied;
    picture.format = DXGI_FORMAT_R8G8B8A8_UNORM;
    picture.width = m_width;
    picture.height = m_height;
    /* After this frame completes on the GPU, the server may reuse older
     * textures. */
    frame.afterSubmit.emplace_back(m_release, serial);
    return true;
}

std::string TitleSource::status() const
{
    std::lock_guard lock(m_mutex);
    if (!m_attached)
        return m_status;
    std::string state = "Ready";
    if (m_cue.pending)
        state = "Cue pending";
    else if (m_cue.ending)
        state = "Ending";
    else if (m_cue.active) {
        char text[48];
        std::snprintf(text, sizeof(text), "On air · %.1f s", m_cue.remaining);
        state = m_cue.remaining > 0 ? text : "On air";
    }
    return state + " · " + m_status;
}

void TitleSource::cue(int row)
{
    {
        std::lock_guard lock(m_mutex);
        m_commandTime = media::now_seconds();
        m_resultSerial = 0;
    }
    m_link->cue(m_key, row);
}

void TitleSource::uncue()
{
    {
        std::lock_guard lock(m_mutex);
        m_commandTime = media::now_seconds();
        m_resultSerial = 0;
    }
    m_link->uncue(m_key);
}

MotionCueStatus TitleSource::cueStatus() const
{
    std::lock_guard lock(m_mutex);
    return m_cue;
}

} // namespace flux::broadcaster::engine
