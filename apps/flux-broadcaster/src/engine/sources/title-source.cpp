#include "title-source.h"

#include "../motion/titles-audio.h"

#include "../media/media-clock.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <thread>
#include <utility>

namespace flux::broadcaster::engine {

TitleSource::TitleSource(D3D12Context &context, std::shared_ptr<MotionLink> link, std::string titleId)
    : m_context(context), m_link(std::move(link)), m_titleId(std::move(titleId))
{
    static std::atomic<std::uint64_t> counter{0};
    m_key = "t" + std::to_string(++counter);
}

TitleSource::~TitleSource()
{
    TitlesAudioHub::instance().remove(m_key);
    m_link->detach(m_key);
    if (m_readyEvent)
        CloseHandle(m_readyEvent);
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
                if (attachment.audio)
                    CloseHandle(attachment.audio);
            }
        };
        listener.failed = [weak](const std::string &message) {
            if (auto self = weak.lock())
                self->onFailed(message);
        };
        listener.detached = [weak](const std::string &message) {
            if (auto self = weak.lock())
                self->onDetached(message);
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
        if (sent)
            if (auto self = weak.lock()) {
                std::string options;
                {
                    std::lock_guard lock(self->m_mutex);
                    options = self->m_options;
                }
                if (!options.empty())
                    link->options(key, options);
            }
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
        if (attachment.audio)
            CloseHandle(attachment.audio);
        onFailed("Could not open the title's shared textures");
        return;
    }
    /* Its sound goes to its own mixer channel. */
    if (!attachment.audio || !TitlesAudioHub::instance().add(m_key, attachment.audio, m_audio))
        TitlesAudioHub::instance().remove(m_key);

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
    m_lateFrames = 0;
    m_shownCount = 0;
    std::fill(std::begin(m_shown), std::end(m_shown), std::pair<std::uint64_t, double>{});
    m_attached = true;
    m_attaching = false;
    m_status = std::to_string(m_width) + "×" + std::to_string(m_height);
    setSize(m_width, m_height);
    if (const int row = std::exchange(m_pendingCue, -2); row != -2)
        m_link->cue(m_key, row);
}

void TitleSource::onFailed(const std::string &message)
{
    TitlesAudioHub::instance().remove(m_key);
    std::lock_guard lock(m_mutex);
    m_attached = false;
    m_attaching = false;
    m_cue = {};
    m_status = message.empty() ? std::string("Graphics unavailable") : message;
    /* Try again in a while: the server may be restarting. */
    m_retryAt = media::now_seconds() + 5.0;
}

void TitleSource::onDetached(const std::string &message)
{
    TitlesAudioHub::instance().remove(m_key);
    std::lock_guard lock(m_mutex);
    m_attached = false;
    m_attaching = false;
    m_cue = {};
    m_status = message;
    m_retryAt = 0.0; /* attach again on the next frame */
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
    /* The server's frames carry the tick they belong to (value = 4 x tick
     * in microseconds + texture index). Wait for this tick's, which the
     * server renders 0.5 ms after the tick; give up 8 ms after the tick.
     * After three late frames in a row, stop waiting for a second, then
     * try again. */
    /* The tick on the QPC clock (the server's), in microseconds, with 50 us
     * of slack: both sides round it. */
    const long double tickUs = static_cast<long double>(media::qpc_from_seconds(frame.timeSeconds)) * 1e6L /
                               static_cast<long double>(media::qpc_frequency());
    const std::uint64_t target = std::uint64_t(std::llroundl(tickUs) - 50) * 4;
    std::uint64_t serial = m_ready->GetCompletedValue();
    if (serial < target && m_lateFrames < 3) {
        if (!m_readyEvent)
            m_readyEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        /* A registration left from an earlier tick that timed out can set
         * the event later: reset it first, and recheck after every wake. */
        while (m_readyEvent && serial < target) {
            const double remaining = frame.timeSeconds + 0.008 - media::now_seconds();
            if (remaining <= 0)
                break;
            ResetEvent(m_readyEvent);
            if (FAILED(m_ready->SetEventOnCompletion(target, m_readyEvent)))
                break;
            WaitForSingleObject(m_readyEvent, DWORD(remaining * 1000.0) + 1);
            serial = m_ready->GetCompletedValue();
        }
        m_lateFrames = serial < target ? m_lateFrames + 1 : 0;
        if (m_lateFrames == 3)
            m_waitAgainAt = frame.timeSeconds + 1.0;
    } else if (serial >= target) {
        m_lateFrames = 0;
    } else if (frame.timeSeconds >= m_waitAgainAt) {
        m_lateFrames = 0;
    }
    /* The newest frame the server finished; 0 before its first. */
    if (serial == 0 || serial == UINT64_MAX)
        return false;
    /* When the first frame a cue changed reached the program, log how long
     * after the command (the phase 4 criterion is the next engine frame).
     * The server reports that frame after drawing it, possibly after this
     * engine already showed it: look it up in the frames shown lately. */
    m_shown[m_shownCount++ % std::size(m_shown)] = {serial, frame.timeSeconds};
    if (m_resultSerial) {
        double shownAt = 0.0;
        for (const auto &[value, time] : m_shown)
            if (value >= m_resultSerial && (shownAt == 0.0 || time < shownAt))
                shownAt = time;
        if (shownAt != 0.0) {
            std::fprintf(stderr, "[motion] %s on program at %.3f s: %.1f ms after the command\n",
                         m_resultState == 1 ? "cue" : "uncue", shownAt, (shownAt - m_commandTime) * 1000.0);
            m_resultSerial = 0;
        }
    }
    ID3D12Resource *texture = m_textures[serial % 4].Get();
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

void TitleSource::cue(int row, bool reload)
{
    {
        std::lock_guard lock(m_mutex);
        m_commandTime = media::now_seconds();
        m_resultSerial = 0;
        if (!m_attached) {
            m_pendingCue = row;
            return;
        }
    }
    m_link->cue(m_key, row, reload);
}

void TitleSource::setOptions(std::string json)
{
    {
        std::lock_guard lock(m_mutex);
        if (json == m_options)
            return;
        m_options = json;
    }
    m_link->options(m_key, json);
}

void TitleSource::uncue()
{
    {
        std::lock_guard lock(m_mutex);
        m_commandTime = media::now_seconds();
        m_resultSerial = 0;
        m_pendingCue = -2;
    }
    m_link->uncue(m_key);
}

MotionCueStatus TitleSource::cueStatus() const
{
    std::lock_guard lock(m_mutex);
    return m_cue;
}

} // namespace flux::broadcaster::engine
