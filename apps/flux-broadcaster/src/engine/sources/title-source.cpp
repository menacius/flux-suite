#include "title-source.h"
#include "frame-health.h"

#include "../motion/titles-audio.h"

#include "../late-frame-log.h"
#include "../media/media-clock.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <thread>
#include <utility>

namespace flux::broadcaster::engine {

TitleSource::TitleSource(D3D12Context &context, std::shared_ptr<MotionLink> link, std::string titleId,
                         bool portrait)
    : m_context(context), m_link(std::move(link)), m_titleId(std::move(titleId)), m_portrait(portrait)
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
    std::thread([weak, link = m_link, key = m_key, titleId = m_titleId, join = m_join, portrait = m_portrait, releaseHandle] {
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
        listener.rayTracing = [weak](int reason, const std::string &layer) {
            if (auto self = weak.lock()) {
                std::lock_guard lock(self->m_mutex);
                self->m_rayTracing = ray_tracing_problem(reason, layer);
                std::fprintf(stderr, "[health] title %s: %s\n", self->m_titleId.c_str(),
                             self->m_rayTracing.empty() ? "ray traced again" : self->m_rayTracing.c_str());
            }
        };
        listener.status = [weak](const MotionCueStatus &status) {
            if (auto self = weak.lock()) {
                std::lock_guard lock(self->m_mutex);
                /* On air since: the moment the cue went on air. */
                if (status.active && (!self->m_cue.active || self->m_onAirSince <= 0))
                    self->m_onAirSince = media::now_seconds();
                else if (!status.active)
                    self->m_onAirSince = 0;
                self->m_cue = status;
            }
        };
        std::string error;
        const bool sent = link->attach(key, titleId, releaseHandle, join, std::move(listener), &error, portrait);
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
    /* The 9:16 design is not heard: the 16:9 one's source is. */
    if (!attachment.audio || m_portrait || !TitlesAudioHub::instance().add(m_key, attachment.audio, m_audio))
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
    m_join.clear();
    /* A new attachment is drawn until the server hears otherwise. */
    m_useUnsent = true;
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
    m_onAirSince = 0;
    m_rayTracing.clear();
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
    m_onAirSince = 0;
    m_rayTracing.clear();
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
     * in microseconds + texture index). The tick on the QPC clock (the
     * server's), in microseconds, with 50 us of slack: both sides round it.
     *
     * The program shows the server's frame of the previous tick, one tick
     * behind: the server starts drawing a tick's frame some milliseconds
     * after the tick and the GPU finishes it later still, so the frame of
     * the tick itself would come in time only some of the time, and
     * switching between the two repeats a picture. The title's sound is
     * delayed as much. */
    if (m_lastTickTime > 0) {
        const double period = frame.timeSeconds - m_lastTickTime;
        if (period > 0.002 && period < 0.25)
            m_tickPeriod = period;
    }
    m_lastTickTime = frame.timeSeconds;
    m_audio->setDelay(m_tickPeriod);
    const auto targetFor = [](double timeSeconds) {
        const long double tickUs = static_cast<long double>(media::qpc_from_seconds(timeSeconds)) * 1e6L /
                                   static_cast<long double>(media::qpc_frequency());
        return std::uint64_t(std::llroundl(tickUs) - 50) * 4;
    };
    const std::uint64_t current = targetFor(frame.timeSeconds);
    const std::uint64_t target = m_tickPeriod > 0 ? targetFor(frame.timeSeconds - m_tickPeriod) : current;
    const std::uint64_t serial = m_ready->GetCompletedValue();
    /* The newest frame the server finished; 0 before its first. */
    if (serial == 0 || serial == UINT64_MAX)
        return false;
    /* Wait for the target's frame only where the title is shown, and not
     * while the server is behind: after three late frames in a row, stop
     * waiting for a second, then try again. */
    bool wait = false;
    if (serial >= target)
        m_lateFrames = 0;
    else if (m_inUse && m_lateFrames < 3)
        wait = true;
    else if (m_lateFrames >= 3 && frame.timeSeconds >= m_waitAgainAt)
        m_lateFrames = 0;

    const Pick pick = pickFrame(serial, target, current);
    picture.texture = frame.graph.importTexture(m_textures[pick.slot].Get(),
                                                {m_width, m_height, DXGI_FORMAT_R8G8B8A8_UNORM},
                                                D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COMMON,
                                                "Flux Motion title");
    picture.layout = PixelLayout::RgbaPremultiplied;
    picture.format = DXGI_FORMAT_R8G8B8A8_UNORM;
    picture.width = m_width;
    picture.height = m_height;
    /* After this frame completes on the GPU, the server may reuse the
     * textures of frames older than the newest: later frames never show
     * one of those. */
    frame.afterSubmit.emplace_back(m_release, serial);
    if (!wait) {
        noteShown(pick.value, frame.timeSeconds);
        if (m_inUse)
            noteTiming(pick, target, frame.timeSeconds, -1.0, false);
        return true;
    }
    /* The frame is shown with the newest picture so far; once the rest of
     * the frame is built, the target's own replaces it if it comes in time.
     * The source outlives the frame (the engine holds it), and the fence and
     * textures are held here: an attach meanwhile does not change them. */
    Wait pending;
    pending.texture = picture.texture;
    pending.release = frame.afterSubmit.size() - 1;
    pending.serial = serial;
    pending.target = target;
    pending.current = current;
    pending.ready = m_ready;
    /* About half the tick: 8 ms at 60 fps. */
    pending.limit = std::clamp(m_tickPeriod * 0.48, 0.004, 0.0195);
    for (int slot = 0; slot < 3; ++slot)
        pending.textures[slot] = m_textures[slot];
    frame.beforeExecute.emplace_back([this, &frame, pending] { finishWait(frame, pending); });
    return true;
}

/* The newest finished frame is serial. Shown is the newest frame not after
 * the target: serial itself, or, when serial already belongs to the current
 * tick, the frame the server drew before it (the previous texture). Before
 * anything was shown since the attach, serial. */
TitleSource::Pick TitleSource::pickFrame(std::uint64_t serial, std::uint64_t target, std::uint64_t current) const
{
    const std::uint32_t slot = std::uint32_t(serial % 4);
    if (target < current && serial >= current && m_shownCount > 0)
        return {target, (slot + 2) % 3, serial, true};
    return {serial, slot, serial, false};
}

void TitleSource::finishWait(SourceFrameContext &frame, const Wait &wait)
{
    std::uint64_t serial = wait.ready->GetCompletedValue();
    if (!m_readyEvent)
        m_readyEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    /* A registration left from an earlier tick that timed out can set the
     * event later: reset it first, and recheck after every wake. */
    while (m_readyEvent && serial < wait.target) {
        const double remaining = frame.timeSeconds + wait.limit - media::now_seconds();
        if (remaining <= 0)
            break;
        ResetEvent(m_readyEvent);
        if (FAILED(wait.ready->SetEventOnCompletion(wait.target, m_readyEvent)))
            break;
        WaitForSingleObject(m_readyEvent, DWORD(remaining * 1000.0) + 1);
        serial = wait.ready->GetCompletedValue();
    }
    if (serial == UINT64_MAX)
        serial = wait.serial;
    const double waitedMs = (media::now_seconds() - frame.timeSeconds) * 1000.0;
    std::lock_guard lock(m_mutex);
    const Pick first = pickFrame(wait.serial, wait.target, wait.current);
    const Pick pick = pickFrame(serial, wait.target, wait.current);
    if (pick.slot != first.slot)
        frame.graph.rebindImport(wait.texture, wait.textures[pick.slot].Get());
    frame.afterSubmit[wait.release].second = serial;
    m_lateFrames = pick.value < wait.target ? m_lateFrames + 1 : 0;
    if (m_lateFrames == 3)
        m_waitAgainAt = frame.timeSeconds + 1.0;
    noteShown(pick.value, frame.timeSeconds);
    noteTiming(pick, wait.target, frame.timeSeconds, waitedMs, true);
}

namespace {

/* One file for every title source; lines are short and rare. Written on a
 * thread of its own: this is called while a frame is built. */
void timingLog(const char *format, ...)
{
    static BackgroundLog log(BackgroundLog::inTemp("flux-broadcaster-title-timing.log"));
    char line[512];
    va_list args;
    va_start(args, format);
    std::vsnprintf(line, sizeof line, format, args);
    va_end(args);
    log.add(line);
}

double qpcSeconds()
{
    return double(media::qpc_now()) / double(media::qpc_frequency());
}

} // namespace

void TitleSource::noteTiming(const Pick &pick, std::uint64_t target, double timeSeconds, double waitedMs,
                             bool waited)
{
    /* A frame is known by the newest serial and the texture shown. */
    const std::uint64_t serial = pick.newest * 4 + pick.slot;
    constexpr double kWindow = 5.0;
    /* Consecutive ticks only: after a pause in use the same serial is no
     * repeat. */
    const bool repeated = serial == m_lastShownSerial && timeSeconds - m_lastShownTime < 0.1;
    const bool late = pick.value < target;
    m_lastShownSerial = serial;
    m_lastShownTime = timeSeconds;
    ++m_ticks;
    if (waited)
        m_maxWaitMs = std::max(m_maxWaitMs, waitedMs);
    if (late) {
        ++m_lateTotal;
        m_lateTimes.push_back(timeSeconds);
    }
    if (repeated) {
        ++m_repeatTotal;
        m_repeatTimes.push_back(timeSeconds);
    }
    while (!m_lateTimes.empty() && timeSeconds - m_lateTimes.front() > kWindow)
        m_lateTimes.pop_front();
    while (!m_repeatTimes.empty() && timeSeconds - m_repeatTimes.front() > kWindow)
        m_repeatTimes.pop_front();

    if (late || repeated) {
        /* Values are 4 x microseconds + texture: how far behind the tick
         * the picture shown is. */
        const double behindMs = double(target / 4) / 1000.0 - double(pick.value / 4) / 1000.0;
        timingLog("%.6f\t%s\t%s\ttick=%.3f\tbehind=%.1fms\t%s\tlateRun=%d\n", qpcSeconds(), m_key.c_str(),
                  repeated ? "repeat" : "late", timeSeconds, late ? behindMs : 0.0,
                  waited ? ("waited=" + std::to_string(int(std::lround(waitedMs))) + "ms").c_str()
                         : "not waited (server behind)",
                  m_lateFrames);
    }
    if (m_summaryAt == 0)
        m_summaryAt = timeSeconds + 10.0;
    else if (timeSeconds >= m_summaryAt) {
        timingLog("%.6f\t%s\tsummary\tticks=%llu\tlate=%llu\trepeated=%llu\tmaxWait=%.1fms\ttitle=%s\n",
                  qpcSeconds(), m_key.c_str(), static_cast<unsigned long long>(m_ticks),
                  static_cast<unsigned long long>(m_lateTotal), static_cast<unsigned long long>(m_repeatTotal),
                  m_maxWaitMs, m_titleId.c_str());
        m_ticks = m_lateTotal = m_repeatTotal = 0;
        m_maxWaitMs = 0;
        m_summaryAt = timeSeconds + 10.0;
    }
}

bool TitleSource::loading() const
{
    std::lock_guard lock(m_mutex);
    if (!m_attached)
        return m_attaching;
    return m_ready && m_ready->GetCompletedValue() == 0;
}

bool TitleSource::starting() const
{
    std::lock_guard lock(m_mutex);
    if (m_attaching)
        return true;
    /* One shown nowhere is not drawn: nothing to wait for. */
    if (!m_attached || !m_inUse)
        return false;
    /* The first picture, then a second of pictures in time. */
    return (m_ready && m_ready->GetCompletedValue() == 0) ||
           (!m_lateTimes.empty() && media::now_seconds() - m_lateTimes.back() < 1.0);
}

SourceHealth TitleSource::health() const
{
    std::lock_guard lock(m_mutex);
    /* The cause before what comes of it. */
    if (m_attached && !m_rayTracing.empty())
        return {HealthLevel::Warn, m_rayTracing};
    const double now = media::now_seconds();
    const auto recent = [&](const std::deque<double> &times) {
        return std::count_if(times.begin(), times.end(), [&](double time) { return now - time <= 5.0; });
    };
    const auto repeats = recent(m_repeatTimes);
    const auto lates = recent(m_lateTimes);
    if (repeats == 0 && lates == 0)
        return {};
    std::string text = "Graphics late: ";
    if (repeats > 0)
        text += std::to_string(repeats) + " repeated picture" + (repeats == 1 ? "" : "s");
    else
        text += std::to_string(lates) + " late picture" + (lates == 1 ? "" : "s");
    text += " in 5 s";
    return {repeats > 5 ? HealthLevel::Bad : HealthLevel::Warn, text};
}

/* When the first frame a cue changed reached the program, log how long after
 * the command (the phase 4 criterion is the next engine frame). The server
 * reports that frame after drawing it, possibly after this engine already
 * showed it: look it up in the frames shown lately. */
void TitleSource::noteShown(std::uint64_t serial, double timeSeconds)
{
    m_shown[m_shownCount++ % std::size(m_shown)] = {serial, timeSeconds};
    if (!m_resultSerial)
        return;
    double shownAt = 0.0;
    for (const auto &[value, time] : m_shown)
        if (value >= m_resultSerial && (shownAt == 0.0 || time < shownAt))
            shownAt = time;
    if (shownAt != 0.0 && m_commandTime <= 0.0) {
        m_resultSerial = 0; /* joined, not cued */
    } else if (shownAt != 0.0) {
        std::fprintf(stderr, "[motion] %s on program at %.3f s: %.1f ms after the command\n",
                     m_resultState == 1 ? "cue" : "uncue", shownAt, (shownAt - m_commandTime) * 1000.0);
        m_resultSerial = 0;
    }
}

void TitleSource::setInUse(bool inUse)
{
    const bool changed = inUse != m_inUse;
    m_inUse = inUse;
    if (!changed && !m_useUnsent.load())
        return;
    {
        std::lock_guard lock(m_mutex);
        /* The server learns it once the title is attached there. */
        if (!m_attached) {
            m_useUnsent = true;
            return;
        }
    }
    m_useUnsent = false;
    m_link->use(m_key, inUse);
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
        /* How long it has been on air, and what is left of it. */
        const int elapsed = m_onAirSince > 0 ? int(std::max(0.0, media::now_seconds() - m_onAirSince)) : 0;
        char text[64];
        std::snprintf(text, sizeof(text), "On air · %d:%02d", elapsed / 60, elapsed % 60);
        state = text;
        if (m_cue.remaining > 0) {
            std::snprintf(text, sizeof(text), " · %.1f s left", m_cue.remaining);
            state += text;
        }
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
            /* What it joins is cued already. */
            if (m_join.empty())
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

void TitleSource::join(const TitleSource &other, int row)
{
    /* An older server can only cue it, which cues the title everywhere. */
    if (const int protocol = m_link->protocol(); protocol && protocol < 8) {
        if (other.cueStatus().active)
            cue(row);
        return;
    }
    std::lock_guard lock(m_mutex);
    m_join = other.m_key;
}

MotionCueStatus TitleSource::cueStatus() const
{
    std::lock_guard lock(m_mutex);
    return m_cue;
}

} // namespace flux::broadcaster::engine
